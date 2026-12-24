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

//time without a device on the bus, so the host notices the change
#define SWITCH_PAUSE_MS		250

//sample rate shown to the host
#define HOST_SAMPLE_RATE	44100
//sample rate the LXR really runs at (REAL_FS), used for the feedback endpoint
#define DEVICE_SAMPLE_RATE	44141

#define FRAME_BYTES			4

enum { MODE_MIDI, MODE_SWITCHING, MODE_AUDIO };

static volatile uint8_t mode = MODE_MIDI;
static uint8_t wanted = 0;
static uint8_t switchTarget = MODE_MIDI;
static uint32_t switchStart = 0;
//1 once enough host audio is buffered to start playing it
static uint8_t playing = 0;

void usbAudio_setEnabled(uint8_t on)	{ wanted = on ? 1 : 0; }
uint8_t usbAudio_isActive(void)			{ return mode == MODE_AUDIO; }
uint8_t usbAudio_isSwitching(void)		{ return mode == MODE_SWITCHING; }

uint32_t tusb_time_millis_api(void)		{ return HAL_GetTick(); }

//----------------------------------------------------------------------
// audio
//----------------------------------------------------------------------
//the host's audio of this block, valid if received
static INDTCMZ int16_t hostAudio[OUTPUT_DMA_SIZE*2];
static uint8_t received = 0;
static uint8_t takenChannels = 0;

const int16_t* usbAudio_receive(uint8_t taken, uint32_t frames)
{
	received = 0;
	takenChannels = taken;
	if(frames > OUTPUT_DMA_SIZE) return NULL;

	if(mode != MODE_AUDIO || !tud_audio_mounted())
	{
		playing = 0;
		return NULL;
	}

	//start with two blocks in the buffer to ride out the jitter of the packets
	const uint16_t bytes = (uint16_t)(frames * FRAME_BYTES);
	const uint16_t available = tud_audio_available();
	if(!playing && available >= 4 * bytes) playing = 1;
	if(playing && available < bytes) playing = 0;	//host stopped or underrun
	if(!playing) return NULL;

	tud_audio_read(hostAudio, bytes);
	received = 1;
	return hostAudio;
}

void usbAudio_process(const int32_t* send, int16_t* out, const float* gain, uint32_t frames)
{
	static int16_t buf[OUTPUT_DMA_SIZE*2];

	if(frames > OUTPUT_DMA_SIZE) return;

	if(mode != MODE_AUDIO || !tud_audio_mounted())
		return;

	const uint16_t bytes = (uint16_t)(frames * FRAME_BYTES);

	//the host audio is not part of the bus, so it is never sent back (no loop).
	//Without a recording host the FIFO is not drained: only write when it has room
	tu_fifo_t* const txFifo = tud_audio_get_ep_in_ff();
	if(tu_fifo_remaining(txFifo) >= bytes)
	{
		for(uint32_t i = 0; i < frames * 2; i++) buf[i] = (int16_t)__SSAT(send[i], 16);
		tud_audio_write(buf, bytes);
	}

	if(!received) return;
	for(uint32_t channel = 0; channel < 2; channel++)
	{
		if(takenChannels & (1 << channel)) continue;		//goes through a voice
		for(uint32_t i = 0; i < frames; i++)
		{
			int16_t x = hostAudio[2*i + channel];
			if(gain) x = (int16_t)(x * gain[i]);
			out[2*i + channel] = (int16_t)__SSAT((int32_t)out[2*i + channel] + x, 16);
		}
	}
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
	while(tud_midi_packet_read(packet))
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

void usbAudio_task(void)
{
	switch(mode)
	{
	case MODE_MIDI:
		if(wanted)
		{
			mode = MODE_SWITCHING;
			switchTarget = MODE_AUDIO;
			USBD_DeInit(&hUsbDeviceFS);
			switchStart = HAL_GetTick();
		}
		break;

	case MODE_AUDIO:
		if(!wanted)
		{
			tud_disconnect();
			HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
			mode = MODE_SWITCHING;
			switchTarget = MODE_MIDI;
			tud_deinit(0);
			switchStart = HAL_GetTick();
			break;
		}
		tud_task();
		receiveMidi();
		break;

	case MODE_SWITCHING:
		if(HAL_GetTick() - switchStart < SWITCH_PAUSE_MS) break;
		if(switchTarget == MODE_AUDIO)
		{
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
