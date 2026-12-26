/*
 * usb_card.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * The SD card as a USB drive (mass storage, bulk only transport), a class driver for TinyUSB. The computer reads and
 * writes sectors and keeps the file system to itself: nothing else may use the card meanwhile. usbAudio_setCard switches
 * the USB port to it.
 */
#ifndef USB_CARD_H_
#define USB_CARD_H_

#include <stdint.h>

/** before the drive appears: buffer: 4 byte aligned, size: a multiple of 1024 */
void usbCard_start(uint8_t* buffer, uint32_t size);
/** 1 once the computer has ejected the drive */
uint8_t usbCard_isEjected(void);
/** 1 if the card was pulled out since usbCard_start, also if there is one again */
uint8_t usbCard_wasRemoved(void);
/** 1 if the computer has read or written since the last call */
uint8_t usbCard_wasActive(void);

#endif /* USB_CARD_H_ */
