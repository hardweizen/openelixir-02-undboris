/*
 * usb_manager.h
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
 *      Author: Julian
 */

#ifndef USB_MANAGER_H_
#define USB_MANAGER_H_
#include "Soundengine/MIDI/MidiMessages.h"




#include "stm32f7xx_hal.h"
#include "usbd_cdc.h"



//void usb_init();
//void usb_stop();
//void usb_start();
/** receive and handle USB MIDI, send what is waiting. Called with the audio: from the main loop, and from the audio
 * interrupt while the main loop reads or writes the SD card */
void usb_process(void);

void usb_sendMidi(MidiMsg msg);
uint8_t usb_getMidi(MidiMsg* msg);
void usb_flushMidi();
/** queue a received 4 byte USB-MIDI event packet */
void usb_receiveMidiPacket(const uint8_t* packet);
/** how many more messages fit into the queue */
uint8_t usb_receiveSpace(void);
/** MIDI only mode: connected / one USB packet has been queued, allow the next one when there is room */
void usb_receiveStart(void);
void usb_receiveNext(void);

#endif /* USB_MANAGER_H_ */


