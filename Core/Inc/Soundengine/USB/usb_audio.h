/*
 * usb_audio.h - optional class compliant stereo USB audio (config menu "usb").
 *
 * Off: the device is the USB-MIDI device of the stock firmware (ST USB stack).
 * On:  it re-enumerates as a USB audio (UAC2) + MIDI device (TinyUSB):
 *        LXR -> host: the voices routed to "USB"
 *        host -> LXR: added to output 1 behind the mixer, at unity gain (ducked by
 *        the master compressor)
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
/** the host's audio for this block (interleaved stereo) or NULL if there is none. taken: channels
 *  that go through a voice (bit 0 left, bit 1 right), usbAudio_process leaves them out */
const int16_t* usbAudio_receive(uint8_t taken, uint32_t frames);
/** send one block of the USB bus to the host and add the host's audio to out
 *  (output 1). Both interleaved stereo, called once per rendered block after
 *  usbAudio_receive. gain: factor for
 *  each frame of the host's audio, NULL = unity */
void usbAudio_process(const int32_t* send, int16_t* out, const float* gain, uint32_t frames);
/** send a 4 byte USB-MIDI event packet; returns 0 if it has to be retried */
uint8_t usbAudio_sendMidiPacket(const uint8_t* packet);

#endif
