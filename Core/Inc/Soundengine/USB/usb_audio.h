/*
 * usb_audio.h - optional class compliant USB audio (config menu "usb").
 *
 * Off: the device is the USB-MIDI device of the stock firmware (ST USB stack).
 * On:  it re-enumerates as a USB audio (UAC2) + MIDI device (TinyUSB):
 *        LXR -> host: 1+2 the mix of output 1, 3+4 what the voices send to the effect "usb"
 *        host -> LXR: 1+2 the tracks with the engine midi that take it in, otherwise an output
 *        (ducked by the master compressor), 3+4 the return of the effect "usb"
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef USB_AUDIO_H_
#define USB_AUDIO_H_

#include <stdint.h>

/** wanted mode; the switch itself happens in usbAudio_task() */
void usbAudio_setEnabled(uint8_t on);
/** 1 while TinyUSB owns the USB peripheral */
uint8_t usbAudio_isActive(void);
/** 1 while neither USB stack may be used (switching) */
uint8_t usbAudio_isSwitching(void);
/** call from the main loop */
void usbAudio_task(void);
/** the host's audio for this block, USB_AUDIO_CHANNELS samples per frame, or NULL if there is none */
const int16_t* usbAudio_receive(uint32_t frames);
/** send one block to the host: channels 1+2 and 3+4, each interleaved stereo or NULL (silence). Both
 *  functions are called once per rendered block */
void usbAudio_send(const int16_t* mix, const int16_t* fxSend, uint32_t frames);
/** send a 4 byte USB-MIDI event packet; returns 0 if it has to be retried */
uint8_t usbAudio_sendMidiPacket(const uint8_t* packet);

#endif
