/*
 * usb_audio.c - see usb_audio.h
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "Soundengine/USB/usb_audio.h"
#include "Soundengine/USB/usb_manager.h"
#include "Soundengine/config.h"
#include "stm32f7xx_hal.h"
#include "tusb.h"
#include "usb_device.h"

extern USBD_HandleTypeDef hUsbDeviceFS;

//time without a device on the bus, so the host notices the change. It starts again with every step in the menu, so
//the host doesn't see the setting that is only passed
#define SWITCH_PAUSE_MS		500

//sample rate shown to the host
#define HOST_SAMPLE_RATE	44100
//sample rate the LXR really runs at (REAL_FS), used for the feedback endpoint
#define DEVICE_SAMPLE_RATE	44141

#define FRAME_BYTES_IN		(2 * USB_AUDIO_FROM_HOST)

enum { MODE_MIDI, MODE_SWITCHING, MODE_AUDIO };

static volatile uint8_t mode = MODE_MIDI;
//the SD card as a drive: one more layout, only for a session, never a setting
#define LAYOUT_CARD			USB_AUDIO_NUM_LAYOUTS
static uint8_t wanted = USB_AUDIO_OFF;
static uint8_t wantedAfterCard = USB_AUDIO_OFF;
//what the audio device is (enum UsbAudioLayout), only changed while there is no device on the bus
static volatile uint8_t layout = USB_AUDIO_VOICES;
static uint32_t switchStart = 0;
//1 once enough host audio is buffered to start playing it
static uint8_t playing = 0;

uint8_t usbAudio_isActive(void)			{ return mode == MODE_AUDIO; }
uint8_t usbAudio_isSwitching(void)		{ return mode == MODE_SWITCHING; }
uint8_t usbAudio_isStereo(void)			{ return layout == USB_AUDIO_STEREO; }
uint8_t usbAudio_isCard(void)			{ return layout == LAYOUT_CARD; }
uint8_t usbAudio_isCardConnected(void)	{ return mode == MODE_AUDIO && layout == LAYOUT_CARD && tud_ready(); }

static uint32_t channelsToHost(void)	{ return usbAudio_isStereo() ? USB_AUDIO_TO_HOST_STEREO : USB_AUDIO_TO_HOST; }

uint32_t tusb_time_millis_api(void)		{ return HAL_GetTick(); }

void usbAudio_setLayout(uint8_t newLayout)
{
	if(newLayout >= USB_AUDIO_NUM_LAYOUTS) newLayout = USB_AUDIO_OFF;
	if(newLayout == wanted) return;
	wanted = newLayout;
	switchStart = HAL_GetTick();
}

void usbAudio_setCard(const uint8_t on)
{
	if(on == (wanted == LAYOUT_CARD)) return;
	if(on) wantedAfterCard = wanted;
	wanted = on ? LAYOUT_CARD : wantedAfterCard;
	switchStart = HAL_GetTick();
}

//----------------------------------------------------------------------
// audio
//----------------------------------------------------------------------
const int16_t* usbAudio_receive(uint32_t frames)
{
	static INDTCMZ int16_t buf[OUTPUT_DMA_SIZE*USB_AUDIO_FROM_HOST];

	if(frames > OUTPUT_DMA_SIZE) return NULL;

	if(mode != MODE_AUDIO || !tud_audio_mounted())
	{
		playing = 0;
		return NULL;
	}

	//start with four blocks in the buffer to ride out the jitter of the packets
	const uint16_t bytes = (uint16_t)(frames * FRAME_BYTES_IN);
	const uint16_t available = tud_audio_available();
	if(!playing && available >= 4 * bytes) playing = 1;
	if(playing && available < bytes) playing = 0;	//host stopped or underrun
	if(!playing) return NULL;

	tud_audio_read(buf, bytes);
	return buf;
}

static INDTCMZ int16_t sendBuffer[OUTPUT_DMA_SIZE*USB_AUDIO_TO_HOST];

int16_t* usbAudio_beginSend(uint32_t frames)
{
	if(frames > OUTPUT_DMA_SIZE || mode != MODE_AUDIO || !tud_audio_mounted()) return NULL;
	//without a recording host the FIFO is not drained: only write when it has room
	if(tu_fifo_remaining(tud_audio_get_ep_in_ff()) < frames * 2 * channelsToHost()) return NULL;
	return sendBuffer;
}

void usbAudio_endSend(uint32_t frames)
{
	tud_audio_write(sendBuffer, (uint16_t)(frames * 2 * channelsToHost()));
}

//----------------------------------------------------------------------
// MIDI
//----------------------------------------------------------------------
uint8_t usbAudio_sendMidiPacket(const uint8_t* packet)
{
	//no host: drop, a stale message must not be sent later
	if(!tud_midi_mounted()) return 1;
	return tud_midi_packet_write(packet);
}

static void receiveMidi(void)
{
	uint8_t packet[4];
	//no room: it stays with TinyUSB, and the computer waits when that is full too
	while(usb_receiveSpace() && tud_midi_packet_read(packet))
	{
		usb_receiveMidiPacket(packet);
	}
}

//----------------------------------------------------------------------
// switching between the two USB stacks
//----------------------------------------------------------------------
static void startAudioDevice(void)
{
	GPIO_InitTypeDef gpio = {0};
	__HAL_RCC_GPIOA_CLK_ENABLE();
	gpio.Pin = GPIO_PIN_11 | GPIO_PIN_12;
	gpio.Mode = GPIO_MODE_AF_PP;
	gpio.Pull = GPIO_NOPULL;
	gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
	gpio.Alternate = GPIO_AF10_OTG_FS;
	HAL_GPIO_Init(GPIOA, &gpio);

	__HAL_RCC_USB_OTG_FS_CLK_ENABLE();
	__HAL_RCC_USB_OTG_FS_FORCE_RESET();
	__HAL_RCC_USB_OTG_FS_RELEASE_RESET();
	HAL_NVIC_SetPriority(OTG_FS_IRQn, 3, 0);

	const tusb_rhport_init_t init = { .role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL };
	playing = 0;
	mode = MODE_AUDIO;	//before the first interrupt: it selects the handler
	tusb_rhport_init(0, &init);
}

//the host has chosen the configuration (called by tud_task()); there is no FIFO before
void tud_mount_cb(void)
{
	if(usbAudio_isCard()) return;
	//it holds the same time with fewer channels: it is kept half full, so its size is the delay of a recording
	tu_fifo_t* const fifo = tud_audio_get_ep_in_ff();
	if(fifo) tu_fifo_config(fifo, fifo->buffer, (uint16_t)USB_AUDIO_IN_FIFO_SIZE(channelsToHost()), true);
}

void usbAudio_poll(void)
{
	if(mode != MODE_AUDIO) return;
	tud_task();
	if(!usbAudio_isCard()) receiveMidi();
}

void usbAudio_task(void)
{
	switch(mode)
	{
	case MODE_MIDI:
		if(wanted != USB_AUDIO_OFF)
		{
			mode = MODE_SWITCHING;
			USBD_DeInit(&hUsbDeviceFS);
			switchStart = HAL_GetTick();
		}
		break;

	case MODE_AUDIO:
		if(wanted != layout)
		{
			tud_disconnect();
			HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
			mode = MODE_SWITCHING;
			tud_deinit(0);
			switchStart = HAL_GetTick();
			break;
		}
		break;	//runs in usbAudio_poll()

	case MODE_SWITCHING:
		if(HAL_GetTick() - switchStart < SWITCH_PAUSE_MS) break;
		if(wanted != USB_AUDIO_OFF)
		{
			layout = wanted;
			startAudioDevice();
		}
		else
		{
			__HAL_RCC_USB_OTG_FS_FORCE_RESET();
			__HAL_RCC_USB_OTG_FS_RELEASE_RESET();
			mode = MODE_MIDI;
			MX_USB_DEVICE_Init();
		}
		break;
	}
}

//----------------------------------------------------------------------
// audio class requests: one fixed 44.1 kHz clock
//----------------------------------------------------------------------
bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const* p_request)
{
	const uint8_t entity	= TU_U16_HIGH(p_request->wIndex);
	const uint8_t selector	= TU_U16_HIGH(p_request->wValue);

	if(entity != USB_AUDIO_CLOCK_ID) return false;

	if(selector == AUDIO20_CS_CTRL_SAM_FREQ)
	{
		if(p_request->bRequest == AUDIO20_CS_REQ_CUR)
		{
			audio20_control_cur_4_t cur = { .bCur = HOST_SAMPLE_RATE };
			return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &cur, sizeof(cur));
		}
		if(p_request->bRequest == AUDIO20_CS_REQ_RANGE)
		{
			audio20_control_range_4_n_t(1) range = { .wNumSubRanges = 1 };
			range.subrange[0].bMin = HOST_SAMPLE_RATE;
			range.subrange[0].bMax = HOST_SAMPLE_RATE;
			range.subrange[0].bRes = 0;
			return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &range, sizeof(range));
		}
	}
	else if(selector == AUDIO20_CS_CTRL_CLK_VALID && p_request->bRequest == AUDIO20_CS_REQ_CUR)
	{
		audio20_control_cur_1_t valid = { .bCur = 1 };
		return tud_audio_buffer_and_schedule_control_xfer(rhport, p_request, &valid, sizeof(valid));
	}
	return false;
}

void tud_audio_feedback_params_cb(uint8_t func_id, uint8_t alt_itf, audio_feedback_params_t* feedback_param)
{
	(void)func_id;
	(void)alt_itf;
	//the host follows the fill level of the receive buffer
	feedback_param->method = AUDIO_FEEDBACK_METHOD_FIFO_COUNT;
	feedback_param->sample_freq = DEVICE_SAMPLE_RATE;
}
