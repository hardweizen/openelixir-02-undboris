/*
 * usb_descriptors.c - descriptors of the USB audio mode, see usb_audio.h, and of the SD card as a drive, see usb_card.h
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include <string.h>
#include "stm32f7xx.h"
#include "tusb.h"
#include "Soundengine/USB/usb_audio.h"

enum { ITF_AUDIO_CONTROL, ITF_AUDIO_OUT, ITF_AUDIO_IN, ITF_MIDI, ITF_MIDI_STREAM, ITF_COUNT };

#define EP_AUDIO_OUT	0x01
#define EP_AUDIO_FB		0x81
#define EP_AUDIO_IN		0x82
#define EP_MIDI_OUT		0x03
#define EP_MIDI_IN		0x83

//audio entities
#define ID_HOST_STREAM	0x01	//audio from the host
#define ID_LINE_OUT		0x02
#define ID_LINE_IN		0x03
#define ID_DEVICE_STREAM	0x04	//audio to the host

#define AC_ENTITIES_LEN	(TUD_AUDIO20_DESC_CLK_SRC_LEN + 2*TUD_AUDIO20_DESC_INPUT_TERM_LEN + 2*TUD_AUDIO20_DESC_OUTPUT_TERM_LEN)

#define AS_LEN			(2*TUD_AUDIO20_DESC_STD_AS_LEN + TUD_AUDIO20_DESC_CS_AS_INT_LEN + TUD_AUDIO20_DESC_TYPE_I_FORMAT_LEN \
						+ TUD_AUDIO20_DESC_STD_AS_ISO_EP_LEN + TUD_AUDIO20_DESC_CS_AS_ISO_EP_LEN)

#define CONFIG_LEN		(TUD_CONFIG_DESC_LEN + TUD_AUDIO20_DESC_IAD_LEN + TUD_AUDIO20_DESC_STD_AC_LEN + TUD_AUDIO20_DESC_CS_AC_LEN \
						+ AC_ENTITIES_LEN + 2*AS_LEN + TUD_AUDIO20_DESC_STD_AS_ISO_FB_EP_LEN + TUD_MIDI_DESC_LEN)

//no speaker positions: the host must not mix the pairs. Their names instead, see channelNames
#define CHANNELS		AUDIO20_CHANNEL_CONFIG_NON_PREDEFINED
#define NAMES_FROM_HOST	4		//number of the first string
#define NAMES_VOICES	(NAMES_FROM_HOST + USB_AUDIO_FROM_HOST)
#define NAMES_MAIN		(NAMES_VOICES + USB_AUDIO_TO_HOST)

#define DEVICE_DESCRIPTOR(pid, class, subClass, protocol) \
{ \
	.bLength			= sizeof(tusb_desc_device_t), \
	.bDescriptorType	= TUSB_DESC_DEVICE, \
	.bcdUSB				= 0x0200, \
	.bDeviceClass		= class, \
	.bDeviceSubClass	= subClass, \
	.bDeviceProtocol	= protocol, \
	.bMaxPacketSize0	= CFG_TUD_ENDPOINT0_SIZE, \
	.idVendor			= 0x0483, \
	.idProduct			= pid, \
	.bcdDevice			= 0x0200, \
	.iManufacturer		= 1, \
	.iProduct			= 2, \
	.iSerialNumber		= 3, \
	.bNumConfigurations	= 1 \
}

//hosts cache descriptors by VID/PID: every set of channels has its own PID, and none is that of the MIDI-only mode
//(0xA0D3 and 0xA0D4 were versions with 2 and 4 channels to the host)
static const tusb_desc_device_t deviceVoices = DEVICE_DESCRIPTOR(0xA0D5, TUSB_CLASS_MISC, MISC_SUBCLASS_COMMON, MISC_PROTOCOL_IAD);
static const tusb_desc_device_t deviceStereo = DEVICE_DESCRIPTOR(0xA0D6, TUSB_CLASS_MISC, MISC_SUBCLASS_COMMON, MISC_PROTOCOL_IAD);
static const tusb_desc_device_t deviceCard = DEVICE_DESCRIPTOR(0xA0D7, 0, 0, 0);

//toHost: number of channels to the host, names: number of the string of the first one
#define CONFIG_DESCRIPTOR(toHost, names) \
	TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, CONFIG_LEN, 0x00, 100), \
\
	TUD_AUDIO20_DESC_IAD(ITF_AUDIO_CONTROL, 3, 0), \
	TUD_AUDIO20_DESC_STD_AC(ITF_AUDIO_CONTROL, 0, 0), \
	TUD_AUDIO20_DESC_CS_AC(0x0200, AUDIO20_FUNC_MUSICAL_INSTRUMENT, AC_ENTITIES_LEN, 0), \
	/*internal fixed clock, frequency and validity read only */ \
	TUD_AUDIO20_DESC_CLK_SRC(USB_AUDIO_CLOCK_ID, 0x01, 0x05, 0, 0), \
	TUD_AUDIO20_DESC_INPUT_TERM(ID_HOST_STREAM, AUDIO_TERM_TYPE_USB_STREAMING, 0, USB_AUDIO_CLOCK_ID, USB_AUDIO_FROM_HOST, CHANNELS, NAMES_FROM_HOST, 0, 0), \
	TUD_AUDIO20_DESC_OUTPUT_TERM(ID_LINE_OUT, AUDIO_TERM_TYPE_OUT_GENERIC_SPEAKER, 0, ID_HOST_STREAM, USB_AUDIO_CLOCK_ID, 0, 0), \
	TUD_AUDIO20_DESC_INPUT_TERM(ID_LINE_IN, AUDIO_TERM_TYPE_IN_GENERIC_MIC, 0, USB_AUDIO_CLOCK_ID, toHost, CHANNELS, names, 0, 0), \
	TUD_AUDIO20_DESC_OUTPUT_TERM(ID_DEVICE_STREAM, AUDIO_TERM_TYPE_USB_STREAMING, 0, ID_LINE_IN, USB_AUDIO_CLOCK_ID, 0, 0), \
\
	/*host -> LXR: asynchronous, with feedback endpoint */ \
	TUD_AUDIO20_DESC_STD_AS_INT(ITF_AUDIO_OUT, 0, 0, 0), \
	TUD_AUDIO20_DESC_STD_AS_INT(ITF_AUDIO_OUT, 1, 2, 0), \
	TUD_AUDIO20_DESC_CS_AS_INT(ID_HOST_STREAM, 0, AUDIO20_FORMAT_TYPE_I, AUDIO20_DATA_FORMAT_TYPE_I_PCM, USB_AUDIO_FROM_HOST, CHANNELS, NAMES_FROM_HOST), \
	TUD_AUDIO20_DESC_TYPE_I_FORMAT(2, 16), \
	TUD_AUDIO20_DESC_STD_AS_ISO_EP(EP_AUDIO_OUT, (uint8_t)(TUSB_XFER_ISOCHRONOUS | TUSB_ISO_EP_ATT_ASYNCHRONOUS), USB_AUDIO_OUT_EP_SIZE, 1), \
	TUD_AUDIO20_DESC_CS_AS_ISO_EP(AUDIO20_CS_AS_ISO_DATA_EP_ATT_NON_MAX_PACKETS_OK, 0, AUDIO20_CS_AS_ISO_DATA_EP_LOCK_DELAY_UNIT_UNDEFINED, 0), \
	TUD_AUDIO20_DESC_STD_AS_ISO_FB_EP(EP_AUDIO_FB, 4, 1), \
\
	/*LXR -> host */ \
	TUD_AUDIO20_DESC_STD_AS_INT(ITF_AUDIO_IN, 0, 0, 0), \
	TUD_AUDIO20_DESC_STD_AS_INT(ITF_AUDIO_IN, 1, 1, 0), \
	TUD_AUDIO20_DESC_CS_AS_INT(ID_DEVICE_STREAM, 0, AUDIO20_FORMAT_TYPE_I, AUDIO20_DATA_FORMAT_TYPE_I_PCM, toHost, CHANNELS, names), \
	TUD_AUDIO20_DESC_TYPE_I_FORMAT(2, 16), \
	TUD_AUDIO20_DESC_STD_AS_ISO_EP(EP_AUDIO_IN, (uint8_t)(TUSB_XFER_ISOCHRONOUS | TUSB_ISO_EP_ATT_ASYNCHRONOUS), USB_AUDIO_IN_EP_SIZE(toHost), 1), \
	TUD_AUDIO20_DESC_CS_AS_ISO_EP(AUDIO20_CS_AS_ISO_DATA_EP_ATT_NON_MAX_PACKETS_OK, 0, AUDIO20_CS_AS_ISO_DATA_EP_LOCK_DELAY_UNIT_UNDEFINED, 0), \
\
	TUD_MIDI_DESCRIPTOR(ITF_MIDI, 0, EP_MIDI_OUT, EP_MIDI_IN, 64)

static const uint8_t configVoices[] = { CONFIG_DESCRIPTOR(USB_AUDIO_TO_HOST, NAMES_VOICES) };
static const uint8_t configStereo[] = { CONFIG_DESCRIPTOR(USB_AUDIO_TO_HOST_STEREO, NAMES_MAIN) };
//(the mass storage class of TinyUSB, where these belong, isn't part of this repository)
#define MSC_SUBCLASS_SCSI	0x06
#define MSC_PROTOCOL_BOT	0x50
static const uint8_t configCard[] =
{
	TUD_CONFIG_DESCRIPTOR(1, 1, 0, TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN, 0x00, 100),
	TUD_MSC_DESCRIPTOR(0, 0, 0x01, 0x81, 64)
};
_Static_assert(sizeof(configVoices) == CONFIG_LEN && sizeof(configStereo) == CONFIG_LEN, "USB configuration descriptor length");

static const char* const channelNames[USB_AUDIO_FROM_HOST + USB_AUDIO_TO_HOST + USB_AUDIO_TO_HOST_STEREO] =
{
	"Synth L", "Synth R", "FX return L", "FX return R",						//host -> LXR
	"Voice 1", "Voice 2", "Voice 3", "Voice 4", "Voice 5", "Voice 6/7",		//LXR -> host
	"Main L", "Main R",														//LXR -> host, stereo
};

uint8_t const* tud_descriptor_device_cb(void)
{
	if(usbAudio_isCard()) return (uint8_t const*)&deviceCard;
	return (uint8_t const*)(usbAudio_isStereo() ? &deviceStereo : &deviceVoices);
}

uint8_t const* tud_descriptor_configuration_cb(uint8_t index)
{
	(void)index;
	if(usbAudio_isCard()) return configCard;
	return usbAudio_isStereo() ? configStereo : configVoices;
}

uint16_t const* tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
	(void)langid;
	static uint16_t desc[33];
	char serial[25];
	const char* str;
	uint8_t len;

	switch(index)
	{
	case 0:
		desc[1] = 0x0409;	//English
		desc[0] = (uint16_t)((TUSB_DESC_STRING << 8) | 4);
		return desc;
	case 1:	str = "tunefish.at";			break;
	case 2:	str = usbAudio_isCard() ? FIRMWARE_NAME " Card" : usbAudio_isStereo() ? FIRMWARE_NAME " Stereo" : FIRMWARE_NAME " Audio";	break;
	case 3:
	{
		const uint8_t* uid = (const uint8_t*)UID_BASE;
		for(int i = 0; i < 12; i++)
		{
			serial[2*i]		= "0123456789ABCDEF"[uid[i] >> 4];
			serial[2*i+1]	= "0123456789ABCDEF"[uid[i] & 15];
		}
		serial[24] = 0;
		str = serial;
		break;
	}
	default:
		if(index < NAMES_FROM_HOST || index >= NAMES_FROM_HOST + sizeof(channelNames)/sizeof(channelNames[0]))
			return NULL;
		str = channelNames[index - NAMES_FROM_HOST];
		break;
	}

	len = (uint8_t)strlen(str);
	if(len > 32) len = 32;
	for(uint8_t i = 0; i < len; i++) desc[1+i] = str[i];
	desc[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2*len + 2));
	return desc;
}
