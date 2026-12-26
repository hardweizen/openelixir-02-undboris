/*
 * The computer's side of the SD card as a USB drive, see ../card.sh
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "Soundengine/USB/usb_card.h"
#include "Soundengine/USB/usb_audio.h"
#include "fatfs.h"
#include "diskio.h"
#include "tusb.h"
#include "device/dcd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NUM_SECTORS	4096u
static uint8_t image[NUM_SECTORS * 512], expected[NUM_SECTORS * 512];
static uint8_t ring[8192] __attribute__((aligned(32)));
static int failures = 0, badSector = -1, present = 1;

#define CHECK(x, ...) do { if(!(x)) { failures++; printf("FAILED line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while(0)

//----------------------------------------------------------------------- card
uint8_t BSP_SD_IsDetected(void)	{ return present ? SD_PRESENT : SD_NOT_PRESENT; }
static int inRange(const DWORD sector, const UINT num)
{
	CHECK(num && sector + num <= NUM_SECTORS, "card access %u + %u", (unsigned)sector, num);
	return present && !(badSector >= (int)sector && badSector < (int)(sector + num));
}
DRESULT disk_read(BYTE drive, BYTE* data, DWORD sector, UINT num)
{
	if(!inRange(sector, num))
		return RES_ERROR;
	memcpy(data, &image[sector * 512], num * 512);
	return RES_OK;
}
DRESULT disk_write(BYTE drive, const BYTE* data, DWORD sector, UINT num)
{
	if(!inRange(sector, num))
		return RES_ERROR;
	memcpy(&image[sector * 512], data, num * 512);
	return RES_OK;
}
DRESULT disk_ioctl(BYTE drive, BYTE command, void* data)
{
	*(DWORD*)data = NUM_SECTORS;
	return RES_OK;
}
uint8_t usbAudio_isCard(void)	{ return 1; }
uint8_t usbAudio_isStereo(void)	{ return 0; }
uint32_t tusb_time_millis_api(void)	{ static uint32_t t; return t++; }

//----------------------------------------------------------------------- USB peripheral
static struct { uint8_t* data; int size, done, armed, stalled, open; } ep[4][2];
bool dcd_init(uint8_t p, const tusb_rhport_init_t* i)	{ return true; }
bool dcd_deinit(uint8_t p)	{ return true; }
void dcd_int_enable(uint8_t p)	{}
void dcd_int_disable(uint8_t p)	{}
void dcd_int_handler(uint8_t p)	{}
void dcd_connect(uint8_t p)	{}
void dcd_disconnect(uint8_t p)	{}
void dcd_remote_wakeup(uint8_t p)	{}
void dcd_sof_enable(uint8_t p, bool on)	{}
void dcd_edpt_close_all(uint8_t p)	{ memset(&ep[1], 0, sizeof(ep) - sizeof(ep[0])); }
bool dcd_edpt_iso_alloc(uint8_t p, uint8_t a, uint16_t s)	{ return false; }
bool dcd_edpt_iso_activate(uint8_t p, const tusb_desc_endpoint_t* d)	{ return false; }
bool dcd_edpt_xfer(uint8_t p, uint8_t a, uint8_t* data, uint16_t size, bool isr)
{
	const int n = a & 15, in = a >> 7;
	CHECK(!ep[n][in].armed, "endpoint %02x is armed twice", a);
	ep[n][in].data = data; ep[n][in].size = size; ep[n][in].done = 0; ep[n][in].armed = 1;
	return true;
}
bool dcd_edpt_xfer_fifo(uint8_t p, uint8_t a, tu_fifo_t* f, uint16_t s, bool isr)	{ return false; }
void dcd_set_address(uint8_t p, uint8_t address)	{ dcd_edpt_xfer(p, 0x80, NULL, 0, false); }
bool dcd_edpt_open(uint8_t p, const tusb_desc_endpoint_t* d)	{ ep[d->bEndpointAddress & 15][d->bEndpointAddress >> 7].open = 1; return true; }
void dcd_edpt_stall(uint8_t p, uint8_t a)	{ ep[a & 15][a >> 7].stalled = 1; ep[a & 15][a >> 7].armed = 0; }
void dcd_edpt_clear_stall(uint8_t p, uint8_t a)	{ ep[a & 15][a >> 7].stalled = 0; }

//----------------------------------------------------------------------- computer
enum { STALL = -1, NAK = -2 };
static int hostOut(const int n, const uint8_t* data, int size)
{
	int sent = 0;
	do
	{
		tud_task();
		if(ep[n][0].stalled) return STALL;
		if(!ep[n][0].armed) return NAK;
		const int packet = size - sent < 64 ? size - sent : 64;
		CHECK(packet <= ep[n][0].size - ep[n][0].done, "packet of %d into the last %d bytes", packet, ep[n][0].size - ep[n][0].done);
		if(packet) memcpy(ep[n][0].data + ep[n][0].done, data + sent, packet);
		sent += packet;
		ep[n][0].done += packet;
		if(packet < 64 || ep[n][0].done == ep[n][0].size)
		{
			ep[n][0].armed = 0;
			dcd_event_xfer_complete(0, n, ep[n][0].done, XFER_RESULT_SUCCESS, true);
		}
	} while(sent < size);
	tud_task();
	return sent;
}
static int hostIn(const int n, uint8_t* data, const int size)
{
	int got = 0;
	for(;;)
	{
		tud_task();
		if(ep[n][1].stalled) return got ? got : STALL;
		if(!ep[n][1].armed) return got ? got : NAK;
		int packet = ep[n][1].size - ep[n][1].done;
		if(packet > 64) packet = 64;
		CHECK(packet <= size - got, "%d bytes more than expected", packet - (size - got));
		if(packet > size - got) packet = size - got;
		if(packet) memcpy(data + got, ep[n][1].data + ep[n][1].done, packet);
		got += packet;
		ep[n][1].done += packet;
		if(ep[n][1].done == ep[n][1].size)
		{
			ep[n][1].armed = 0;
			dcd_event_xfer_complete(0, n | 0x80, ep[n][1].size, XFER_RESULT_SUCCESS, true);
			tud_task();
		}
		if(packet < 64 || got == size) return got;
	}
}
static int control(const uint8_t type, const uint8_t request, const uint16_t value, const uint16_t index, uint8_t* data, const uint16_t size)
{
	const uint8_t setup[8] = { type, request, (uint8_t)value, value >> 8, (uint8_t)index, index >> 8, (uint8_t)size, size >> 8 };
	memset(ep[0], 0, sizeof(ep[0]));
	dcd_event_setup_received(0, setup, true);
	tud_task();
	if(ep[0][1].stalled) return STALL;
	if(!size)
		return hostIn(0, NULL, 0);
	const int got = hostIn(0, data, size);
	if(got >= 0)
		hostOut(0, NULL, 0);
	return got;
}
static void clearHalt(const uint8_t endpoint)	{ CHECK(control(0x02, 1, 0, endpoint, NULL, 0) == 0, "clear halt %02x", endpoint); }
static void enumerate(void)
{
	uint8_t d[256];
	memset(ep, 0, sizeof(ep));	//(as the interrupt handler of the peripheral does)
	dcd_event_bus_reset(0, TUSB_SPEED_FULL, true);
	tud_task();
	CHECK(control(0x80, 6, 0x0100, 0, d, 18) == 18 && d[10] == 0xd7 && d[11] == 0xa0 && d[4] == 0, "device descriptor");
	CHECK(control(0x00, 5, 7, 0, NULL, 0) == 0, "address");
	CHECK(control(0x80, 6, 0x0200, 0, d, 9) == 9 && d[2] == 32, "configuration descriptor");
	CHECK(control(0x80, 6, 0x0200, 0, d, 32) == 32 && d[14] == 8 && d[15] == 6 && d[16] == 0x50, "mass storage interface");
	CHECK(control(0x80, 6, 0x0302, 0x0409, d, 255) == 2 + 2 * 7 && d[2] == 'O', "name");
	CHECK(control(0x00, 9, 1, 0, NULL, 0) == 0, "set configuration");
	CHECK(tud_mounted() && ep[1][0].open && ep[1][1].open, "mounted");
	CHECK(control(0xa1, 0xfe, 0, 0, d, 1) == 1 && d[0] == 0, "max lun");
}
//returns the status or -1 for a broken protocol. moved: bytes in the data phase, residue as reported
static uint32_t residue;
static int moved;
static int command(const uint8_t* c, const int length, const int toHost, uint8_t* data, const int size)
{
	static uint32_t tag = 100;
	uint8_t w[31] = { 'U', 'S', 'B', 'C' }, s[13];
	tag++;
	memcpy(&w[4], &tag, 4);
	memcpy(&w[8], &size, 4);
	w[12] = toHost ? 0x80 : 0;
	w[14] = length;
	memcpy(&w[15], c, length);
	if(hostOut(1, w, 31) != 31) { CHECK(0, "command %02x not taken", c[0]); return -1; }
	moved = 0;
	if(size)
	{
		moved = toHost ? hostIn(1, data, size) : hostOut(1, data, size);
		CHECK(moved != NAK, "command %02x: no data phase", c[0]);
		if(ep[1][toHost].stalled) clearHalt(toHost ? 0x81 : 0x01);
		if(moved < 0) moved = 0;
	}
	const int got = hostIn(1, s, 13);
	if(got != 13 || memcmp(s, "USBS", 4) || memcmp(&s[4], &tag, 4)) { CHECK(0, "command %02x: status %d", c[0], got); return -1; }
	memcpy(&residue, &s[8], 4);
	return s[12];
}
static int simple(const uint8_t code, const uint8_t b4, uint8_t* data, const int size)
{
	const uint8_t c[6] = { code, 0, 0, 0, b4, 0 };
	return command(c, 6, 1, data, size);
}
static int sense(void)
{
	uint8_t d[18];
	CHECK(simple(0x03, 18, d, 18) == 0 && moved == 18 && residue == 0, "request sense");
	return d[2] << 8 | d[12];
}
static int sectors(const int write, const uint32_t first, const int num, uint8_t* data, const int size)
{
	const uint8_t c[10] = { write ? 0x2a : 0x28, 0, first >> 24, first >> 16, first >> 8, first, 0, num >> 8, num, 0 };
	return command(c, 10, !write, data, size);
}
static void readWrite(const int rounds)
{
	static uint8_t data[256 * 512];
	for(int i=0;i<rounds;i++)
	{
		const int num = 1 + rand() % (i % 3 ? 16 : 256), first = rand() % (NUM_SECTORS - num + 1), write = rand() & 1;
		if(write)
		{
			for(int j=0;j<num*512;j++) data[j] = rand();
			memcpy(&expected[first * 512], data, num * 512);
		}
		CHECK(sectors(write, first, num, data, num * 512) == 0 && moved == num * 512 && residue == 0, "%s %d + %d", write ? "write" : "read", first, num);
		CHECK(!memcmp(data, &expected[first * 512], num * 512), "data of %d + %d", first, num);
	}
	CHECK(!memcmp(image, expected, sizeof(image)), "card differs");
}
int main(void)
{
	static uint8_t data[64 * 512];
	uint8_t c[16] = { 0 };
	for(unsigned i=0;i<sizeof(image);i++) image[i] = expected[i] = rand();
	usbCard_start(ring, sizeof(ring));
	const tusb_rhport_init_t init = { .role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL };
	tusb_rhport_init(0, &init);
	enumerate();

	//what a computer asks first
	CHECK(simple(0x12, 36, data, 36) == 0 && moved == 36 && data[1] == 0x80 && !memcmp(&data[8], "OLXR2   SD card         1.0 ", 28), "inquiry");
	CHECK(simple(0x12, 255, data, 255) == 0 && moved == 36 && residue == 219, "long inquiry");
	c[0] = 0x12; c[1] = 1; c[2] = 0x80; c[4] = 255;
	CHECK(command(c, 6, 1, data, 255) == 1 && moved == 0 && residue == 255 && sense() == 0x0524, "product data page");
	CHECK(simple(0x00, 0, NULL, 0) == 0, "ready");
	memset(c, 0, 16); c[0] = 0x25;
	CHECK(command(c, 10, 1, data, 8) == 0 && data[2] == (NUM_SECTORS - 1) >> 8 && data[3] == 255 && data[6] == 2, "capacity");
	c[0] = 0x23; c[8] = 252;
	CHECK(command(c, 10, 1, data, 252) == 0 && moved == 12 && data[3] == 8 && data[8] == 2 && data[10] == 2, "format capacities");
	CHECK(simple(0x1a, 192, data, 192) == 0 && moved == 4 && data[2] == 0, "mode sense 6");
	c[0] = 0x5a;
	CHECK(command(c, 10, 1, data, 252) == 0 && moved == 8, "mode sense 10");
	CHECK(simple(0x1e, 1, NULL, 0) == 0, "prevent removal");
	c[0] = 0x35;
	CHECK(command(c, 10, 0, NULL, 0) == 0, "sync");
	CHECK(!usbCard_wasActive(), "active without an access");

	readWrite(400);
	CHECK(usbCard_wasActive() && !usbCard_wasActive(), "active");

	//errors
	CHECK(sectors(0, NUM_SECTORS - 1, 2, data, 1024) == 1 && moved == 0 && residue == 1024 && sense() == 0x0521, "read behind the end");
	CHECK(sectors(1, 0xffffffffu, 2, data, 1024) == 1 && residue == 1024 && sense() == 0x0521, "write behind the end");
	CHECK(sectors(0, 0, 0, NULL, 0) == 0, "read nothing");
	CHECK(sectors(0, 0, 2, data, 512) == 1, "sizes that differ");
	CHECK(sectors(0, 0, 1, NULL, 0) == 1, "read without a data phase");
	c[0] = 0xc7;
	CHECK(command(c, 10, 1, data, 100) == 1 && residue == 100 && sense() == 0x0520 && sense() == 0, "unknown, to the computer");
	CHECK(command(c, 10, 0, data, 10000) == 1 && moved == 10000 && residue == 10000 && sense() == 0x0520, "unknown, from the computer");
	CHECK(command(c, 10, 0, NULL, 0) == 1, "unknown without data");
	for(int bad=0;bad<40;bad++)
	{
		badSector = 100 + bad;
		CHECK(sectors(0, 100, 40, data, 40 * 512) == 1 && moved == bad / 8 * 4096 && residue == 40 * 512 - moved && sense() == 0x0311, "bad sector %d", bad);
		CHECK(!memcmp(data, &expected[100 * 512], bad / 8 * 4096), "data before the bad sector %d", bad);
		memcpy(data, &expected[100 * 512], sizeof(data) < 40 * 512 ? sizeof(data) : 40 * 512);
		CHECK(sectors(1, 100, 40, data, 40 * 512) == 1 && moved == 40 * 512 && residue == 40 * 512 - bad / 8 * 4096 && sense() == 0x030c, "bad sector %d, write", bad);
	}
	badSector = -1;
	readWrite(20);

	//no command: only a reset helps
	CHECK(hostOut(1, data, 20) == 20 && ep[1][0].stalled && ep[1][1].stalled, "nonsense");
	clearHalt(0x81); clearHalt(0x01);
	CHECK(ep[1][0].stalled && ep[1][1].stalled, "stalled until the reset");
	for(int i=0;i<2;i++)	//(the 2nd one comes while it waits for a command)
	{
		CHECK(control(0x21, 0xff, 0, 0, NULL, 0) == 0, "reset");
		clearHalt(0x81); clearHalt(0x01);
		readWrite(5);
	}
	//plugged out and in while it sends
	c[0] = 0x28;
	uint8_t w[31] = { 'U', 'S', 'B', 'C', 1, 0, 0, 0, 0, 0x40, 0, 0, 0x80, 0, 10, 0x28 };
	w[23] = 32;
	hostOut(1, w, 31);
	hostIn(1, data, 5000 / 64 * 64);
	enumerate();
	readWrite(20);

	//the way back
	CHECK(simple(0x1b, 0, NULL, 0) == 0 && !usbCard_isEjected(), "stop");
	CHECK(simple(0x1b, 2, NULL, 0) == 0 && usbCard_isEjected(), "eject");
	CHECK(simple(0x00, 0, NULL, 0) == 1 && sense() == 0x023a, "ejected");
	CHECK(sectors(1, 0, 8, data, 4096) == 1 && moved == 4096 && sense() == 0x023a, "write after the eject");
	CHECK(!memcmp(image, expected, sizeof(image)), "card differs after the eject");
	CHECK(!usbCard_wasRemoved(), "removed");

	usbCard_start(ring, sizeof(ring));
	enumerate();
	readWrite(5);
	present = 0;
	CHECK(simple(0x00, 0, NULL, 0) == 1 && sense() == 0x023a && sectors(0, 0, 8, data, 4096) == 1 && sense() == 0x023a, "card pulled out");
	present = 1;
	CHECK(simple(0x00, 0, NULL, 0) == 1 && usbCard_wasRemoved(), "another card");
	printf(failures ? "%d failures\n" : "card: ok\n", failures);
	return failures != 0;
}
