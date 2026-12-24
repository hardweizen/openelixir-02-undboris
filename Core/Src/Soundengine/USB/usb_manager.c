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
void usb_tick()
{
	usb_flushMidi();
}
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
/*
 * writes a byte to the Usb Tx buffer
 * Will be send out by the usb_flushMidi() call
 */
void usb_sendByte(uint8_t byte)
{

	*usb_MidiInWrPtr++ = byte;
	if(usb_MidiInWrPtr >= (usb_MidiInBuff+(TOTAL_MIDI_BUF_SIZE * NUM_SUB_BUFFERS)))
	{
		usb_MidiInWrPtr = usb_MidiInBuff;
	}

}
//------------------------------------------------------------------------------
/*
 * flush FIFO and send out next block of messages stored in the usb_MidiInBuff
 * called periodically by usb_tick()
 * TODO:  maybe there is a better way to call this automatically by the USB driver when it is ready to TX some more data?
 * probably using the USBD_CDC_TransmitPacket() callback
 */
void usb_flushMidi()
{

	//(was (uint8_t)(Wr - Rd): after the write pointer wrapped this sent up to 255
	//bytes from past the buffer end, and data was dropped when the USB was busy)
	uint8_t* const end = usb_MidiInBuff + (TOTAL_MIDI_BUF_SIZE * NUM_SUB_BUFFERS);
	if(usb_MidiInWrPtr == usb_MidiInRdPtr)
		return;

	if(usbAudio_isSwitching())
		return;

	if(usbAudio_isActive())
	{
		//the buffer holds whole 4 byte packets
		while(usb_MidiInRdPtr != usb_MidiInWrPtr && usbAudio_sendMidiPacket(usb_MidiInRdPtr))
		{
			usb_MidiInRdPtr += 4;
			if(usb_MidiInRdPtr >= end) usb_MidiInRdPtr = usb_MidiInBuff;
		}
		return;
	}

	//up to the write pointer, or up to the buffer end if it wrapped (the rest is sent next time)
	uint8_t* const stop = usb_MidiInWrPtr > usb_MidiInRdPtr ? usb_MidiInWrPtr : end;
	if(CDC_Transmit_FS(usb_MidiInRdPtr, (uint16_t)(stop - usb_MidiInRdPtr)) != USBD_OK)
		return;	//busy or not connected: try again next time

	usb_MidiInRdPtr = stop >= end ? usb_MidiInBuff : stop;

}
//------------------------------------------------------------------------------
void usb_sendMidi(MidiMsg msg)
{
	//MIDI byte[0] = 4 bits cable number + 4 bits event type code
	usb_sendByte(msg.status>>4);

	//then the 3 midi message bytes
	//USB MIDI msg has to be ALWAYS 4 bytes long
	//even if it is just a single clock byte
	usb_sendByte(msg.status);
	usb_sendByte(msg.data1);
	usb_sendByte(msg.data2);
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
