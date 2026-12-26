/*
 * usb_card.c - see usb_card.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * Everything here runs in tud_task(). The buffer has two halves: while one is on the USB, the other one is read from or
 * written to the card.
 */
#include "Soundengine/USB/usb_card.h"
#include "fatfs.h"
#include "diskio.h"
#include "tusb.h"
#include "device/usbd_pvt.h"
#include <string.h>

#define SECTOR			512u
#define PACKET			64u
#define CBW_SIGNATURE	0x43425355u
#define CSW_SIGNATURE	0x53425355u
#define CBW_SIZE		31u
#define CSW_SIZE		13u
#define REQUEST_RESET	0xff
#define REQUEST_MAX_LUN	0xfe

enum { SCSI_TEST_UNIT_READY = 0x00, SCSI_REQUEST_SENSE = 0x03, SCSI_INQUIRY = 0x12, SCSI_MODE_SENSE_6 = 0x1a, SCSI_START_STOP = 0x1b,
	SCSI_PREVENT_REMOVAL = 0x1e, SCSI_FORMAT_CAPACITIES = 0x23, SCSI_CAPACITY = 0x25, SCSI_READ = 0x28, SCSI_WRITE = 0x2a, SCSI_VERIFY = 0x2f,
	SCSI_SYNC_CACHE = 0x35, SCSI_MODE_SENSE_10 = 0x5a };

//sense key << 8 | additional sense code
#define SENSE_NONE			0x0000
#define SENSE_NO_CARD		0x023a
#define SENSE_READ_ERROR	0x0311
#define SENSE_WRITE_ERROR	0x030c
#define SENSE_COMMAND		0x0520
#define SENSE_ADDRESS		0x0521
#define SENSE_FIELD			0x0524

enum CardState
{
	CARD_COMMAND,		//waits for a command
	CARD_REPLY,			//sends a short answer
	CARD_READ,			//sends sectors
	CARD_WRITE,			//receives sectors
	CARD_STALLED,		//the answer ended early: the status follows once the host has cleared the endpoint
	CARD_STATUS,		//sends the status
	CARD_BROKEN			//not a valid command: only a reset by the host helps
};

static struct
{
	uint8_t* buffer;
	uint32_t half;				//bytes
	uint8_t in, out;			//endpoints
	uint8_t state;				//enum CardState
	uint8_t failed;				//status of the command
	uint8_t ejected;
	uint8_t removed;			//pulled out: another one isn't initialised
	uint8_t active;
	uint16_t sense;
	uint32_t tag;
	uint32_t residue;			//bytes that the host expects and doesn't get, or sends for nothing
	uint32_t sector;			//next one on the card
	uint32_t left;				//bytes still to be read from the card or to be received
	uint32_t ready;				//bytes in the other half
	uint8_t side;				//half on the USB
	uint8_t discard;			//received bytes aren't written
	uint32_t command[PACKET/4];
} card;

//------------------------------------------------------------------------------------
static uint32_t card_get32(const uint8_t* p)	{ return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void card_put32(uint8_t* p, const uint32_t x)
{
	p[0] = (uint8_t)(x >> 24);
	p[1] = (uint8_t)(x >> 16);
	p[2] = (uint8_t)(x >> 8);
	p[3] = (uint8_t)x;
}
static uint8_t* card_halfAt(const uint8_t side)	{ return &card.buffer[side ? card.half : 0]; }
static uint32_t card_numSectors(void)
{
	DWORD num = 0;
	return disk_ioctl(0, GET_SECTOR_COUNT, &num) == RES_OK ? num : 0;
}
static uint8_t card_isReady(void)
{
	if(BSP_SD_IsDetected() != SD_PRESENT)
		card.removed = 1;
	return !card.ejected && !card.removed;
}
//------------------------------------------------------------------------------------
static bool card_receiveCommand(void)
{
	card.state = CARD_COMMAND;
	return usbd_edpt_xfer(0, card.out, (uint8_t*)card.command, PACKET, false);
}
static bool card_sendStatus(void)
{
	uint8_t* const s = (uint8_t*)card.command;
	const uint32_t signature = CSW_SIGNATURE;
	card.state = CARD_STATUS;
	memcpy(&s[0], &signature, 4);
	memcpy(&s[4], &card.tag, 4);
	memcpy(&s[8], &card.residue, 4);
	s[12] = card.failed;
	return usbd_edpt_xfer(0, card.in, s, CSW_SIZE, false);
}
static void card_fail(const uint16_t sense)
{
	card.failed = 1;
	card.sense = sense;
}
//the host still expects data
static bool card_stallThenStatus(void)
{
	card.state = CARD_STALLED;
	usbd_edpt_stall(0, card.in);
	return true;
}
//------------------------------------------------------------------------------------
//the next sectors into the half that isn't on the USB
static void card_prefetch(void)
{
	const uint32_t size = card.left < card.half ? card.left : card.half;
	card.ready = 0;
	if(size == 0)
		return;
	if(!card_isReady() || disk_read(0, card_halfAt(!card.side), card.sector, size / SECTOR) != RES_OK)
	{
		card_fail(card_isReady() ? SENSE_READ_ERROR : SENSE_NO_CARD);
		card.left = 0;
		return;
	}
	card.ready = size;
	card.left -= size;
	card.sector += size / SECTOR;
}
static bool card_sendSectors(void)
{
	const uint32_t size = card.ready;
	if(size == 0)
		return card.residue ? card_stallThenStatus() : card_sendStatus();
	card.side = !card.side;
	if(!usbd_edpt_xfer(0, card.in, card_halfAt(card.side), (uint16_t)size, false))
		return false;
	card_prefetch();
	return true;
}
static bool card_receiveSectors(void)
{
	const uint32_t size = card.left < card.half ? card.left : card.half;
	return usbd_edpt_xfer(0, card.out, card_halfAt(card.side), (uint16_t)size, false);
}
static bool card_sectorsReceived(const uint32_t size)
{
	const uint8_t* const data = card_halfAt(card.side);
	const uint32_t expected = card.left < card.half ? card.left : card.half;
	card.left = size == expected ? card.left - size : 0;	//(the host gave up)
	card.side = !card.side;
	if(card.left && !card_receiveSectors())
		return false;
	if(!card.discard)
	{
		if(size % SECTOR || !card_isReady() || disk_write(0, data, card.sector, size / SECTOR) != RES_OK)
		{
			card_fail(card_isReady() ? SENSE_WRITE_ERROR : SENSE_NO_CARD);
			card.discard = 1;
		}
		else
		{
			card.sector += size / SECTOR;
			card.residue -= size;
		}
	}
	return card.left ? true : card_sendStatus();
}
//------------------------------------------------------------------------------------
//the short answers, into the buffer. returns their size
static uint32_t card_answer(const uint8_t* c)
{
	uint8_t* const a = card.buffer;
	memset(a, 0, PACKET);
	if(c[0] != SCSI_REQUEST_SENSE)
		card.sense = SENSE_NONE;
	switch(c[0])
	{
	case SCSI_REQUEST_SENSE:
		a[0] = 0x70;
		a[2] = (uint8_t)(card.sense >> 8);
		a[7] = 10;
		a[12] = (uint8_t)card.sense;
		card.sense = SENSE_NONE;
		return c[4] < 18 ? c[4] : 18;

	case SCSI_INQUIRY:
		if(c[1] & 1)
			break;				//no product data pages
		a[1] = 0x80;			//removable
		a[2] = 4;				//SPC-2
		a[3] = 2;
		a[4] = 31;
		memcpy(&a[8], "OLXR2   SD card         1.0 ", 28);
		return tu_min32((uint32_t)c[3] << 8 | c[4], 36);

	case SCSI_MODE_SENSE_6:
		a[0] = 3;
		return c[4] < 4 ? c[4] : 4;

	case SCSI_MODE_SENSE_10:
		a[1] = 6;
		return tu_min32((uint32_t)c[7] << 8 | c[8], 8);

	case SCSI_FORMAT_CAPACITIES:
	case SCSI_CAPACITY:
	{
		const uint32_t num = card_isReady() ? card_numSectors() : 0;
		if(num == 0)
		{
			card_fail(SENSE_NO_CARD);
			return 0;
		}
		if(c[0] == SCSI_CAPACITY)
		{
			card_put32(&a[0], num - 1);
			card_put32(&a[4], SECTOR);
			return 8;
		}
		a[3] = 8;
		card_put32(&a[4], num);
		card_put32(&a[8], SECTOR);
		a[8] = 2;				//formatted
		return tu_min32((uint32_t)c[7] << 8 | c[8], 12);
	}

	case SCSI_START_STOP:
		if((c[4] & 3) == 2)		//eject
			card.ejected = 1;
		return 0;

	case SCSI_TEST_UNIT_READY:
		if(!card_isReady())
			card_fail(SENSE_NO_CARD);
		return 0;

	case SCSI_PREVENT_REMOVAL:
	case SCSI_VERIFY:
	case SCSI_SYNC_CACHE:		//(nothing is held back)
		return 0;

	default:
		card_fail(SENSE_COMMAND);
		return 0;
	}
	card_fail(SENSE_FIELD);
	return 0;
}
//------------------------------------------------------------------------------------
static bool card_execute(const uint32_t received)
{
	const uint8_t* const w = (const uint8_t*)card.command;
	uint8_t c[16];
	if(received != CBW_SIZE || card.command[0] != CBW_SIGNATURE || w[13] != 0 || w[14] == 0 || w[14] > 16)
	{
		card.state = CARD_BROKEN;
		usbd_edpt_stall(0, card.in);
		usbd_edpt_stall(0, card.out);
		return true;
	}
	card.tag = card.command[1];
	const uint32_t total = card.command[2];
	const uint8_t toHost = w[12] >> 7;
	memcpy(c, &w[15], sizeof(c));
	card.residue = total;
	card.failed = 0;
	card.left = 0;

	if(c[0] == SCSI_READ || c[0] == SCSI_WRITE)
	{
		const uint32_t num = (uint32_t)c[7] << 8 | c[8];
		const uint32_t first = card_get32(&c[2]);
		const uint32_t numSectors = card_isReady() ? card_numSectors() : 0;
		card.active = 1;
		if(numSectors == 0)
			card_fail(SENSE_NO_CARD);
		else if(first > numSectors || num > numSectors - first)
			card_fail(SENSE_ADDRESS);
		else if(total != num * SECTOR || (total && toHost != (c[0] == SCSI_READ)))
			card_fail(SENSE_FIELD);
		else if(total && toHost)
		{
			card.state = CARD_READ;
			card.sector = first;
			card.left = total;
			card.side = 0;
			card_prefetch();
			return card_sendSectors();
		}
		card.sector = first;
	}
	else
	{
		const uint32_t size = tu_min32(card_answer(c), total);
		if(size && toHost)
		{
			card.residue = total - size;
			card.state = CARD_REPLY;
			return usbd_edpt_xfer(0, card.in, card.buffer, (uint16_t)size, false);
		}
	}

	if(total == 0)
		return card_sendStatus();
	if(toHost)
		return card_stallThenStatus();
	//what the host sends has to be taken, wanted or not
	card.state = CARD_WRITE;
	card.discard = card.failed || c[0] != SCSI_WRITE;
	card.left = total;
	card.side = 0;
	return card_receiveSectors();
}
//------------------------------------------------------------------------------------
static void cardDriver_init(void)	{}
static bool cardDriver_deinit(void)	{ return true; }
static void cardDriver_reset(uint8_t rhport)
{
	(void)rhport;
	card.state = CARD_COMMAND;
	card.in = card.out = 0;
}
static uint16_t cardDriver_open(uint8_t rhport, tusb_desc_interface_t const* itf, uint16_t maxLen)
{
	const uint16_t len = TUD_MSC_DESC_LEN;
	if(itf->bInterfaceClass != TUSB_CLASS_MSC || maxLen < len || !card.buffer)
		return 0;
	const uint8_t* const desc = (const uint8_t*)itf;
	if(!usbd_open_edpt_pair(rhport, tu_desc_next(desc), desc + maxLen, 2, TUSB_XFER_BULK, &card.out, &card.in))
		return 0;
	return card_receiveCommand() ? len : 0;
}
static bool cardDriver_control(uint8_t rhport, uint8_t stage, tusb_control_request_t const* request)
{
	if(stage != CONTROL_STAGE_SETUP)
		return true;
	if(request->bmRequestType_bit.type == TUSB_REQ_TYPE_STANDARD)
	{
		//the host has cleared an endpoint
		if(request->bRequest != TUSB_REQ_CLEAR_FEATURE || request->bmRequestType_bit.recipient != TUSB_REQ_RCPT_ENDPOINT)
			return false;
		const uint8_t endpoint = (uint8_t)request->wIndex;
		if(card.state == CARD_BROKEN)
			usbd_edpt_stall(rhport, endpoint);		//until the reset
		else if(card.state == CARD_STALLED && endpoint == card.in)
			card_sendStatus();
		else if(card.state == CARD_COMMAND && endpoint == card.out && !usbd_edpt_busy(rhport, card.out))
			card_receiveCommand();
		return true;
	}
	if(request->bmRequestType_bit.type != TUSB_REQ_TYPE_CLASS)
		return false;
	if(request->bRequest == REQUEST_MAX_LUN)
	{
		static uint8_t maxLun = 0;
		return tud_control_xfer(rhport, request, &maxLun, 1);
	}
	if(request->bRequest == REQUEST_RESET)
	{
		//the host clears both endpoints after this
		usbd_edpt_stall(rhport, card.in);
		usbd_edpt_stall(rhport, card.out);
		card.state = CARD_COMMAND;
		return tud_control_status(rhport, request);
	}
	return false;
}
static bool cardDriver_xfer(uint8_t rhport, uint8_t endpoint, xfer_result_t result, uint32_t size)
{
	(void)rhport;
	if(result != XFER_RESULT_SUCCESS)
		return true;
	if(endpoint == card.out)
	{
		if(card.state == CARD_COMMAND)
			return card_execute(size);
		return card.state == CARD_WRITE ? card_sectorsReceived(size) : true;
	}
	switch(card.state)
	{
	case CARD_REPLY:	return card_sendStatus();
	case CARD_READ:		card.residue -= size;	return card_sendSectors();
	case CARD_STATUS:	return card_receiveCommand();
	default:			return true;
	}
}
usbd_class_driver_t const* usbd_app_driver_get_cb(uint8_t* count)
{
	static const usbd_class_driver_t driver =
	{
		.name = "card", .init = cardDriver_init, .deinit = cardDriver_deinit, .reset = cardDriver_reset, .open = cardDriver_open,
		.control_xfer_cb = cardDriver_control, .xfer_cb = cardDriver_xfer,
	};
	*count = 1;
	return &driver;
}
//------------------------------------------------------------------------------------
void usbCard_start(uint8_t* buffer, const uint32_t size)
{
	memset(&card, 0, sizeof(card));
	card.buffer = buffer;
	card.half = size / 2;
}
uint8_t usbCard_isEjected(void)	{ return card.ejected; }
uint8_t usbCard_wasRemoved(void)
{
	card_isReady();
	return card.removed;
}
uint8_t usbCard_wasActive(void)
{
	const uint8_t active = card.active;
	card.active = 0;
	return active;
}
