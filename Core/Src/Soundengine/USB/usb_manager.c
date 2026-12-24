/*
 * usb_manager.c
 *
 * Copyright (C) 2012-2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 *
 *  Created on: 26.10.2012
 *      Author: Julian Schmidt
 */
#include "Soundengine/USB/usb_manager.h"
#include <string.h>
#include "usbd_cdc_if.h"
#include "Soundengine/USB/usb_audio.h"
#include "Soundengine/MIDI/MidiParser.h"
#include "Soundengine/MIDI/Uart.h"

extern USBD_HandleTypeDef hUsbDeviceFS;




enum {
	USB_NOT_DETECTED,
	USB_DETECTED,
};
//USBD_HandleTypeDef           USB_OTG_dev;
//-------------------------------------------------------------------------------
#if 0
void usb_init()
{
#if HAL_USB
	  if (USBD_Init(&hUsbDeviceFS, &FS_Desc, DEVICE_FS) != USBD_OK)
	  {
	    Error_Handler();
	  }
	  if (USBD_RegisterClass(&hUsbDeviceFS, &USBD_CDC) != USBD_OK)
	  {
	    Error_Handler();
	  }
	  if (USBD_CDC_RegisterInterface(&hUsbDeviceFS, &USBD_Interface_fops_FS) != USBD_OK)
	  {
	    Error_Handler();
	  }
	  if (USBD_Start(&hUsbDeviceFS) != USBD_OK)
	  {
	    Error_Handler();
	  }
#else

	  usb_start();
#endif
}
//-------------------------------------------------------------------------------
void usb_stop()
{
	//stop usb port
	USBD_DeInit(&USB_OTG_dev);
}
#endif
//-------------------------------------------------------------------------------
#if 0
void usb_start()
{
	//zero init the usb receive buffer
	memset(usb_MidiMessages,0, sizeof(MidiMsg)*USB_MIDI_INPUT_BUFFER_SIZE);

	//start usb port
	 USBD_Init(&USB_OTG_dev,
	            &USR_desc,
				DEVICE_FS);

	 if (USBD_RegisterClass(&USB_OTG_dev, &MIDI_cb) != USBD_OK)

	 // if (USBD_CDC_RegisterInterface(&USB_OTG_dev, &USBD_Interface_fops_FS) != USBD_OK)
	  {
		//Error_Handler();
	  }
	  if (USBD_Start(&USB_OTG_dev) != USBD_OK)
	  {
		//Error_Handler();
	  }
}
#endif
//-------------------------------------------------------------------------------
/* usb_MidiInBuff is a ring of 4 byte packets. usb_sendMidi writes them (main loop and interrupts),
 * usb_flushMidi sends them (never interrupted by itself, see usb_process). The packets being sent
 * stay in the ring until the transfer is through. */
#define USB_TX_SIZE		(TOTAL_MIDI_BUF_SIZE * NUM_SUB_BUFFERS)
#define USB_TX_TIMEOUT	250		//ms

static uint8_t* usb_sending = NULL;		//end of the packets being sent, NULL: none
static uint32_t usb_lastSent = 0;

//leave out what is waiting: nobody would want it later
static void usb_dropMidi(void)
{
	const uint32_t primask = __get_PRIMASK();
	__disable_irq();
	usb_MidiInWrPtr = usb_sending ? usb_sending : usb_MidiInRdPtr;
	__set_PRIMASK(primask);
}
//------------------------------------------------------------------------------
/*
 * send the next packets stored in the usb_MidiInBuff
 * called periodically by usb_tick()
 */
void usb_flushMidi()
{
	uint8_t* const end = usb_MidiInBuff + USB_TX_SIZE;
	const uint32_t now = HAL_GetTick();

	if(usbAudio_isSwitching())
	{
		usb_sending = NULL;
		usb_dropMidi();
		return;
	}

	if(usbAudio_isActive())
	{
		usb_sending = NULL;
		while(usb_MidiInRdPtr != usb_MidiInWrPtr)
		{
			if(!usbAudio_sendMidiPacket(usb_MidiInRdPtr))
			{
				if(now - usb_lastSent > USB_TX_TIMEOUT)
					usb_dropMidi();
				return;
			}
			usb_MidiInRdPtr = usb_MidiInRdPtr + 4 >= end ? usb_MidiInBuff : usb_MidiInRdPtr + 4;
			usb_lastSent = now;
		}
		usb_lastSent = now;
		return;
	}

	const uint8_t state = CDC_TxState_FS();
	if(state == USBD_FAIL)
	{
		//not connected
		usb_sending = NULL;
		usb_dropMidi();
		return;
	}
	if(state == USBD_BUSY)
	{
		//no program on the computer reads our MIDI
		if(now - usb_lastSent > USB_TX_TIMEOUT)
			usb_dropMidi();
		return;
	}
	if(usb_sending)
	{
		usb_MidiInRdPtr = usb_sending;
		usb_sending = NULL;
	}
	usb_lastSent = now;

	uint8_t* const write = usb_MidiInWrPtr;
	if(write == usb_MidiInRdPtr)
		return;
	//up to the write pointer, or up to the buffer end if it wrapped (the rest is sent next time)
	uint8_t* stop = write > usb_MidiInRdPtr ? write : end;
	//one USB packet at a time: if no program reads, only this much is kept and arrives late
	if(stop - usb_MidiInRdPtr > TOTAL_MIDI_BUF_SIZE)
		stop = usb_MidiInRdPtr + TOTAL_MIDI_BUF_SIZE;
	if(CDC_Transmit_FS(usb_MidiInRdPtr, (uint16_t)(stop - usb_MidiInRdPtr)) == USBD_OK)
		usb_sending = stop >= end ? usb_MidiInBuff : stop;
}
//------------------------------------------------------------------------------
void usb_sendMidi(MidiMsg msg)
{
	const uint32_t primask = __get_PRIMASK();
	__disable_irq();

	//the whole message or nothing. One packet stays free: a full ring would look empty
	const uint32_t used = (uint32_t)(usb_MidiInWrPtr - usb_MidiInRdPtr) & (USB_TX_SIZE-1);
	if(USB_TX_SIZE - used >= 8u + midi_outputReserve(&msg))
	{
		//MIDI byte[0] = 4 bits cable number + 4 bits event type code
		//USB MIDI msg has to be ALWAYS 4 bytes long
		//even if it is just a single clock byte
		uint8_t* const packet = usb_MidiInWrPtr;
		packet[0] = msg.status>>4;
		packet[1] = msg.status;
		packet[2] = msg.data1;
		packet[3] = msg.data2;
		usb_MidiInWrPtr = packet + 4 >= usb_MidiInBuff + USB_TX_SIZE ? usb_MidiInBuff : packet + 4;
	}
	__set_PRIMASK(primask);
}
//-------------------------------------------------------------------------------
uint8_t usb_getMidi(MidiMsg* msg)
{
	if(usb_MidiMessagesRead != usb_MidiMessagesWrite)
	{
		//we have unprocessed messages in the queue
		*msg = usb_MidiMessages[usb_MidiMessagesRead];

		usb_MidiMessagesRead++;
		usb_MidiMessagesRead &= USB_MIDI_INPUT_BUFFER_MASK;

		return 1; //return OK
	}
return 0; //no messages
}

//-------------------------------------------------------------------------------
uint8_t usb_receiveSpace(void)
{
	return (usb_MidiMessagesRead - usb_MidiMessagesWrite - 1) & USB_MIDI_INPUT_BUFFER_MASK;
}
//-------------------------------------------------------------------------------
/* The computer may only send the next 16 messages when there is room for them: it waits, nothing
 * gets lost. */
#define USB_PACKET_MESSAGES	16
static volatile uint8_t usb_receivePaused = 0;

void usb_receiveStart(void)
{
	usb_receivePaused = 0;
}
//from the USB interrupt: a packet is in the queue
void usb_receiveNext(void)
{
	if(usb_receiveSpace() >= USB_PACKET_MESSAGES)
		USBD_CDC_ReceivePacket(&hUsbDeviceFS);
	else
		usb_receivePaused = 1;
}
//-------------------------------------------------------------------------------
void usb_process(void)
{
	//a message can load a kit, which calls this again; and the audio interrupt can come in between
	static volatile uint8_t busy = 0;
	if(busy)
		return;
	busy = 1;

	usbAudio_poll();

	//stop after 0.1 ms, the audio is calculated in this loop
	MidiMsg msg;
	const uint32_t start = DWT->CYCCNT;
	while(usb_getMidi(&msg))
	{
		midiParser_parseMidiMessage(msg);
		if(DWT->CYCCNT - start >= SystemCoreClock / 10000)
			break;
	}

	if(usb_receivePaused && usb_receiveSpace() >= USB_PACKET_MESSAGES)
	{
		const uint32_t primask = __get_PRIMASK();
		__disable_irq();
		if(usb_receivePaused && !usbAudio_isActive() && !usbAudio_isSwitching())
			USBD_CDC_ReceivePacket(&hUsbDeviceFS);
		usb_receivePaused = 0;
		__set_PRIMASK(primask);
	}

	usb_flushMidi();
	busy = 0;
}
//-------------------------------------------------------------------------------
void usb_receiveMidiPacket(const uint8_t* packet)
{
	MidiDataUsb usbData;
	usbData.cin		= packet[0];
	usbData.status	= packet[1];
	usbData.data1	= packet[2];
	usbData.data2	= packet[3];

	uint8_t length=0;

	//TODO MIDI parsing can be improved
	// we only have cable 0
	if ((usbData.cin&0xf0) == 0)
	{
		// get length and type of message
		switch(usbData.cin&0x0f) {
			case CIN_TWO_BYTE_MESSAGE:
			case CIN_PROG_CHANGE:
			case CIN_CHAN_PRESS:
				length = 2;
				break;

			case CIN_THREE_BYTE_MESSAGE:
			case CIN_NOTE_OFF:
			case CIN_NOTE_ON:
			case CIN_POLY_KEY_PRESS:
			case CIN_CC:
			case CIN_PITCH_BEND:
				length = 3;
				break;

			case CIN_SYSEX_START:
				// SYSEX
				length = 3;
				break;

			case CIN_SYSEX_END_1:
				// SYSEX end
				length = 1;
				break;

			case CIN_SYSEX_END_2:
				// SYSEX end
				length = 2;
				break;

			case CIN_SYSEX_END_3:
				// SYSEX end
				length = 3;
				break;

			case CIN_SINGLE_BYTE:
				length = 1;
				break;

			default:
				break;
		}
	}
	else
	{
		//not our cable
		//todo: are all messages in this chunk the same cable?
		//then we could return; here

		//JS: I think it's not guaranteed
		//But I suppose there are no messages on other cables to be expected
	}

	//queue full: drop this one (one more made the whole queue look empty)
	const uint32_t next = (usb_MidiMessagesWrite + 1) & USB_MIDI_INPUT_BUFFER_MASK;
	if(length != 0 && next != usb_MidiMessagesRead)
	{
		usb_MidiMessages[usb_MidiMessagesWrite].status	= usbData.status;
		usb_MidiMessages[usb_MidiMessagesWrite].data1 	= usbData.data1;
		usb_MidiMessages[usb_MidiMessagesWrite].data2 	= usbData.data2;
		usb_MidiMessages[usb_MidiMessagesWrite].bits.length = length-1; // we don't count the status byte in our length
		// --AS todo keep track of sysex mode
		// if we are in sysex mode, this will be set, and status will contain the current sysex message byte
		// is it possible for there to be more than one sysex message byte received?
		usb_MidiMessages[usb_MidiMessagesWrite].bits.sysxbyte = 0;
		usb_MidiMessages[usb_MidiMessagesWrite].bits.source = midiSourceUSB;

		//increment and wrap write pointer
		usb_MidiMessagesWrite = next;
	}
}
