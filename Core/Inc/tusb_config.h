/*
 * TinyUSB configuration for the USB audio mode (4 channels in + out, UAC2, plus MIDI).
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef TUSB_CONFIG_H_
#define TUSB_CONFIG_H_

#define CFG_TUSB_MCU				OPT_MCU_STM32F7
#define CFG_TUSB_OS					OPT_OS_NONE
#define CFG_TUSB_DEBUG				0
#define CFG_TUD_ENABLED				1
#define CFG_TUD_MAX_SPEED			OPT_MODE_FULL_SPEED
#define CFG_TUD_ENDPOINT0_SIZE		64

#define CFG_TUD_AUDIO				1
#define CFG_TUD_MIDI				1

#define CFG_TUD_MIDI_RX_BUFSIZE		256
#define CFG_TUD_MIDI_TX_BUFSIZE		256

//both directions, see usb_audio.h
#define USB_AUDIO_CHANNELS			4
//48 frames of 16 bit: room above the 44/45 of a normal 1 ms packet. The endpoints fit into the 320 words
//of the USB FIFO: 140 for everything received, 129 to send
#define USB_AUDIO_EP_SIZE			(48 * 2 * USB_AUDIO_CHANNELS)
#define USB_AUDIO_CLOCK_ID			0x10

#define CFG_TUD_AUDIO_ENABLE_EP_IN		1
#define CFG_TUD_AUDIO_ENABLE_EP_OUT		1
#define CFG_TUD_AUDIO_ENABLE_FEEDBACK_EP	1

#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SZ_MAX		USB_AUDIO_EP_SIZE
#define CFG_TUD_AUDIO_FUNC_1_EP_IN_SW_BUF_SZ	(8 * USB_AUDIO_EP_SIZE)
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX		USB_AUDIO_EP_SIZE
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ	(16 * USB_AUDIO_EP_SIZE)

#endif
