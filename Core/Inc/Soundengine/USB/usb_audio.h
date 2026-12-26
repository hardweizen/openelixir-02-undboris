/*
 * usb_audio.h - optional class compliant USB audio (config menu "usb").
 *
 * Off: the device is the USB-MIDI device of the stock firmware (ST USB stack).
 * 6ch, 2ch: it re-enumerates as a USB audio (UAC2) + MIDI device (TinyUSB):
 *        LXR -> host, 6ch: the voices, mono, whatever their output is. Never the host's own audio
 *        LXR -> host, 2ch: the main output (stereo output 1) in stereo, as it leaves the limiter, without the host's
 *        channels 1+2 that play directly on an output
 *        host -> LXR: 1+2 the tracks with the engine midi that take it in, otherwise an output,
 *        3+4 return of the host's effects, to an output and the reverb. Both ducked by the
 *        master compressor
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */
#ifndef USB_AUDIO_H_
#define USB_AUDIO_H_

#include <stdint.h>

/** what the computer sees: values of the setting PAR_USB_AUDIO, saved in the global settings */
enum UsbAudioLayout
{
	USB_AUDIO_OFF,			//MIDI only
	USB_AUDIO_VOICES,		//6 channels to the host. 1 = "on" of versions up to 0.16
	USB_AUDIO_STEREO,		//2 channels to the host
	USB_AUDIO_NUM_LAYOUTS
};

/** wanted layout (enum UsbAudioLayout); the switch itself happens in usbAudio_task() */
void usbAudio_setLayout(uint8_t layout);
/** 1 if the audio device is the one with 2 channels to the host */
uint8_t usbAudio_isStereo(void);
/** 1: leave the setting for a while and show the SD card as a drive (see usb_card.h), 0: back to the setting */
void usbAudio_setCard(uint8_t on);
/** 1 if the device is the drive */
uint8_t usbAudio_isCard(void);
/** 1 while a computer uses the drive */
uint8_t usbAudio_isCardConnected(void);
/** 1 while TinyUSB owns the USB peripheral */
uint8_t usbAudio_isActive(void);
/** 1 while neither USB stack may be used (switching) */
uint8_t usbAudio_isSwitching(void);
/** switches between the USB stacks: call from the main loop */
void usbAudio_task(void);
/** runs the USB stack and queues received MIDI: called by usb_process() */
void usbAudio_poll(void);
/** the host's audio for this block, USB_AUDIO_FROM_HOST samples per frame, or NULL if there is none */
const int16_t* usbAudio_receive(uint32_t frames);
/** send one block to the host: beginSend returns the buffer to fill, USB_AUDIO_TO_HOST samples per frame
 *  (USB_AUDIO_TO_HOST_STEREO if usbAudio_isStereo()), or NULL if nobody records (no endSend then) */
int16_t* usbAudio_beginSend(uint32_t frames);
void usbAudio_endSend(uint32_t frames);
/** send a 4 byte USB-MIDI event packet; returns 0 if it has to be retried */
uint8_t usbAudio_sendMidiPacket(const uint8_t* packet);

#endif
