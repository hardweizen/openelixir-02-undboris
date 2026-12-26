/*
 * mixer.c
 *
 *  Created on: 11.04.2012
 *
 * Copyright (C) 2012-2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */

#include "Soundengine/PerfFx.h"
#include "Soundengine/USB/usb_audio.h"
#include "Soundengine/DSPAudio/mixer.h"
#include "tusb_config.h"
#include "Soundengine/DSPAudio/DjFilter.h"
#include "Soundengine/DSPAudio/MasterComp.h"
#include "Soundengine/DSPAudio/MasterEq.h"
#include "Soundengine/DSPAudio/MasterFx.h"
#include "Soundengine/DSPAudio/FX/TailReverb.h"
#include "Soundengine/config.h"
#include "Soundengine/AudioCodecManager.h"
#include "Soundengine/DSPAudio/CymbalVoice.h"
#include "Soundengine/DSPAudio/DrumVoice.h"
#include "Soundengine/DSPAudio/Snare.h"
#include "Soundengine/DSPAudio/HiHat.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/DSPAudio/BufferTools.h"
#include "Soundengine/DSPAudio/squareRootLut.h"
#include "main.h"
#include "Soundengine/TriggerOut.h"
#include "menu/menu.h"
#include "Soundengine/FxBus.h"
#include "Soundengine/CpuMeter.h"

	uint8_t r2_Available;
	uint8_t l1_Available;
	uint8_t l2_Available;
	uint8_t r1_Available;


INDTCMZ uint8_t mixer_audioRouting[6];
//send gains of the voices (effect, reverb) at the end of the last block
static INDTCMZ float mixer_fxSend[6];
static INDTCMZ float mixer_reverbSend[6];
//-----------------------------------------------------------------------
#if USE_DECIMATOR
INDTCMZ float mixer_decimation_rate[7];		/**<sets the sample rate decimation. 0..1 = full rate*/
INDTCMZ float mixer_decimation_cnt[6];		/**<s'n'h counter for decimator*/
INDTCMZ int16_t mixer_voice_samples[6];		/**< stores the last outputted sample of the 6 voices*/
#endif
#if CPU_METER
//an extra cymbal voice, rendered to simulate kits with more FM voices
INDTCMZ static CymbalVoice mixer_stressVoice;
#endif
//-----------------------------------------------------------------------
void mixer_init()
{
#if USE_DECIMATOR
	int i;
	for(i=0;i<6;i++)
	{
		mixer_decimation_rate[i] 	= 1;
		mixer_decimation_cnt[i] 	= 0;
		mixer_voice_samples[i] 		= 0;
		mixer_audioRouting[i]		= 0;
	}
	mixer_decimation_rate[6] 		= 1;
#endif

	FxBus_init();
#if CPU_METER
	Cymbal_init(&mixer_stressVoice, 4);
#endif
}
//-----------------------------------------------------------------------
static IN_ITCM_RAM void mixer_decimateBlock(const uint8_t voiceNr, int16_t* buffer)
{
	uint8_t i;
	float phaseInc = mixer_decimation_rate[voiceNr]*mixer_decimation_rate[6];
	for(i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		mixer_decimation_cnt[voiceNr] += phaseInc;
		if(mixer_decimation_cnt[voiceNr] >= 1.f)
		{
			mixer_decimation_cnt[voiceNr] -= 1.f;
			mixer_voice_samples[voiceNr] = buffer[i];

		}
		buffer[i] = mixer_voice_samples[voiceNr];
	}
}
//#pragma GCC push_options
//#pragma GCC optimize ("O0")
//-----------------------------------------------------------------------
/*IN_ITCM_RAM*/ uint8_t mixer_checkOutJackAvailable(uint8_t dest)
{
	//(off, and numbers out of range from a modulation, reach no output)
	if(dest >= MIXER_ROUTING_OLD_USB_L && dest <= MIXER_ROUTING_OLD_USB_STEREO)
	{
		dest = dest == MIXER_ROUTING_OLD_USB_L ? MIXER_ROUTING_DAC1_L :
			   dest == MIXER_ROUTING_OLD_USB_R ? MIXER_ROUTING_DAC1_R : MIXER_ROUTING_DAC1_STEREO;
	}
	//read input pins
	//TODO move pin reading in low priority idle loop
	/*
	 #define switch_l1_Pin GPIO_PIN_6
#define switch_l1_GPIO_Port GPIOD
#define switch_r1_Pin GPIO_PIN_7
#define switch_r1_GPIO_Port GPIOD
#define switch_l2_Pin GPIO_PIN_3
#define switch_l2_GPIO_Port GPIOB
#define switch_r2_Pin GPIO_PIN_4
#define switch_r2_GPIO_Port GPIOB
	 */


	//return MIXER_ROUTING_DAC2_STEREO;

	switch(dest)
	{
		case MIXER_ROUTING_FX_BUS:
			return MIXER_ROUTING_FX_BUS;
			break;

		case MIXER_ROUTING_DAC1_STEREO:
			if(r1_Available && l1_Available) {
				return MIXER_ROUTING_DAC1_STEREO;
			} else
			if (r2_Available && l2_Available) {
				return MIXER_ROUTING_DAC2_STEREO;
			}
			else if(r1_Available) {
				return MIXER_ROUTING_DAC1_R;
			}else if(l1_Available) {
				return MIXER_ROUTING_DAC1_L;
			} else
			if (r2_Available) {
				return MIXER_ROUTING_DAC2_R;
			}else
			if (l2_Available) {
				return MIXER_ROUTING_DAC2_L;
			}
			break;

		case MIXER_ROUTING_DAC2_STEREO:

			if (r2_Available && l2_Available) {
				return MIXER_ROUTING_DAC2_STEREO;
			} else
			if(r1_Available && l1_Available) {
				return MIXER_ROUTING_DAC1_STEREO;
			}
			else
			if (r2_Available) {
				return MIXER_ROUTING_DAC2_R;
			}else
			if (l2_Available) {
				return MIXER_ROUTING_DAC2_L;
			}else if(r1_Available) {
				return MIXER_ROUTING_DAC1_R;
			}else if(l1_Available) {
				return MIXER_ROUTING_DAC1_L;
			}
			break;

		case MIXER_ROUTING_DAC1_L:
			if(l1_Available) {
				return dest;
			} else if (r1_Available) {
				return MIXER_ROUTING_DAC1_R;
			} else if (l2_Available) {
				return MIXER_ROUTING_DAC2_L;
			} else if (r2_Available) {
				return MIXER_ROUTING_DAC2_R;
			}
			break;

		case MIXER_ROUTING_DAC1_R:
			if(r1_Available) {
				return dest;
			} else if (l1_Available) {
				return MIXER_ROUTING_DAC1_L;
			} else if (l2_Available) {
				return MIXER_ROUTING_DAC2_L;
			} else if (r2_Available) {
				return MIXER_ROUTING_DAC2_R;
			}
			break;

		case MIXER_ROUTING_DAC2_L:
			if(l2_Available) {
				return dest;
			} else if (r2_Available) {
				return MIXER_ROUTING_DAC2_R;
			} else if (l1_Available) {
				return MIXER_ROUTING_DAC1_L;
			} else if (r1_Available) {
				return MIXER_ROUTING_DAC1_R;
			}
			break;

		case MIXER_ROUTING_DAC2_R:
			if(r2_Available) {
				return dest;
			} else if (l2_Available) {
				return MIXER_ROUTING_DAC2_L;
			} else if (r1_Available) {
				return MIXER_ROUTING_DAC1_R;
			} else if (l1_Available) {
				return MIXER_ROUTING_DAC1_L;
			}
			break;
	}
	return dest;
}

//-----------------------------------------------------------------------
#if 0
static inline void mixer_moveDataToOutput(uint8_t dest, const float panL, const float panR, int16_t* data,int16_t* outL,int16_t* outR,int16_t* outL2, int16_t* outR2)
{
	//check if a cable is in the selected out
	dest = mixer_checkOutJackAvailable(dest);

	uint8_t i;
	switch(dest)
	{

	case MIXER_ROUTING_DAC1_STEREO:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outL2 = data[i] * panL;
			outL2 += 2;

			*outR2 = data[i] * panR;
			outR2 += 2;
		}
		break;
	case MIXER_ROUTING_DAC2_STEREO:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outL = data[i] * panL;
			outL += 2;

			*outR = data[i] * panR;
			outR += 2;
		}
		break;
	case MIXER_ROUTING_DAC1_L:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outL2 = data[i];
			outL2 += 2;
		}
		break;
	case MIXER_ROUTING_DAC1_R:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outR2 = data[i];
			outR2 += 2;
		}
		break;
	case MIXER_ROUTING_DAC2_L:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outL = data[i];
			outL += 2;
		}
		break;
	case MIXER_ROUTING_DAC2_R:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outR = data[i];
			outR += 2;
		}
		break;
	}
}
#endif
//-----------------------------------------------------------------------
#if 0
static float fastTanh(float var)
{
   if(var < -1.95f)     return -1.0f;
   else if(var > 1.95f) return  1.0f;
   else					return  4.15f*var/(4.29f+var*var);
}




double ecc83(float x, float v)
{
	/*
	double input = x -0.05*v*x +0.01*v;//(h100f(x -0.05*v*x +0.01*v))*(1.0+0.55*v) +0.55*v;
	input += 1.0; // [0:2]
	input *= 64.0;
	uint8_t itg = input;
	float frac = input-itg;
	double val;
	if(itg<127)
		val = (1.0-frac) * ecc83Table[itg] + frac * ecc83Table[itg+1];
	else val = ecc83Table[127];
	val = val *(1.0+0.55*v) +0.55*v;
	//if(val>0.999999)val =0.999999;
	return val;
	*/
}

void mixer_saturateOutputs(float gain,  int16_t* outL,int16_t* outR,int16_t* outL2, int16_t* outR2)
{
    gain = 1+gain*2;
    //float v = gain
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		/*
		*outR = __SSAT((int32_t)(ecc83(*outR/32768.0f, gain) * 32768.0f), 16); ;
		outR += 2;

		*outL =  __SSAT((int32_t)(ecc83(*outL/32768.0f, gain) * 32768.0f), 16); ;
		outL += 2;
		*/

		*outR2 =  __SSAT((int32_t)(ecc83(*outR2/32768.0f*gain, 1.) * 32768.0f), 16); ;
		outR2 += 2;

		*outL2 =  __SSAT((int32_t)(ecc83(*outL2/32768.0f*gain, 1.) * 32768.0f), 16); ;
		outL2 += 2;
	}
}
#endif
//-----------------------------------------------------------------------
IN_ITCM_RAM static inline void mixer_addDataToOutputFilteredPan(uint8_t dest, const float pan,  int16_t* data,int32_t* outL,int32_t* outR,int32_t* outL2, int32_t* outR2, int16_t *fxBuffer, OnePoleFilter* filter)
{


	//check if a cable is in the selected out
	dest = mixer_checkOutJackAvailable(dest);
	//assert_param(dest <= MIXER_ROUTING_DAC2_R);

	//TODO may be possible to optimize here using both halfwords of add for stereo mixing
	uint8_t i;
	switch(dest)
	{

	case MIXER_ROUTING_FX_BUS:
#if 0
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			fxBuffer[i] = __QADD16(fxBuffer[i],data[i]) & 0xFFFF;
		}
#else
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{

			//----
			float mixPan 	= calcOnePole(filter, pan);
			float panL = sqrtf((127-mixPan)/127.f);
			float panR = sqrtf(mixPan/127.f);
			//----
			int32_t y;
			int32_t x;
			y = *((int32_t*)fxBuffer);
			x = __PKHBT( (int16_t)(data[i] * panL), (int16_t)(data[i] * panR), 16);

			*((int32_t*)fxBuffer) = __QADD16(x, y);
			fxBuffer += 2;
		}
#endif
		break;

	case MIXER_ROUTING_DAC1_STEREO:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			//----
			float mixPan 	= calcOnePole(filter, pan);
			float panL = sqrtf((127-mixPan)/127.f);
			float panR = sqrtf(mixPan/127.f);
			//----
			outL2[0] += (int16_t)(data[i] * panL);
			outL2[1] += (int16_t)(data[i] * panR);
			outL2 += 2;
		}
		break;
	case MIXER_ROUTING_DAC2_STEREO:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			//----
			float mixPan 	= calcOnePole(filter, pan);
			float panL = sqrtf((127-mixPan)/127.f);
			float panR = sqrtf(mixPan/127.f);
			//----
			outL[0] += (int16_t)(data[i] * panL);
			outL[1] += (int16_t)(data[i] * panR);
			outL += 2;
		}
		break;
	case MIXER_ROUTING_DAC1_L:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{

			*outL2 += data[i];
			outL2 += 2;
		}
		break;
	case MIXER_ROUTING_DAC1_R:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outR2 += data[i];
			outR2 += 2;
		}
		break;
	case MIXER_ROUTING_DAC2_L:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outL += data[i];
			outL += 2;
		}
		break;
	case MIXER_ROUTING_DAC2_R:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outR += data[i];
			outR += 2;
		}
		break;

	}
}
//-----------------------------------------------------------------------
IN_ITCM_RAM static inline void mixer_addDataToOutput(uint8_t dest, const float panL, const float panR,  const int16_t* data,int32_t* outL,int32_t* outR,int32_t* outL2, int32_t* outR2, int16_t *fxBuffer)
{
	//check if a cable is in the selected out
	dest = mixer_checkOutJackAvailable(dest);
	//assert_param(dest <= MIXER_ROUTING_DAC2_R);

	//TODO may be possible to optimize here using both halfwords of add for stereo mixing
	uint8_t i;
	switch(dest)
	{

	case MIXER_ROUTING_FX_BUS:
#if 0
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			fxBuffer[i] = __QADD16(fxBuffer[i],data[i]) & 0xFFFF;
		}
#else
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			int32_t y;
			int32_t x;
			y = *((int32_t*)fxBuffer);
			x = __PKHBT( (int16_t)(data[i] * panL), (int16_t)(data[i] * panR), 16);

			*((int32_t*)fxBuffer) = __QADD16(x, y);
			fxBuffer += 2;
		}
#endif
		break;

	case MIXER_ROUTING_DAC1_STEREO:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			outL2[0] += (int16_t)(data[i] * panL);
			outL2[1] += (int16_t)(data[i] * panR);
			outL2 += 2;
		}
		break;
	case MIXER_ROUTING_DAC2_STEREO:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			outL[0] += (int16_t)(data[i] * panL);
			outL[1] += (int16_t)(data[i] * panR);
			outL += 2;
		}
		break;
	case MIXER_ROUTING_DAC1_L:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outL2 += data[i];
			outL2 += 2;
		}
		break;
	case MIXER_ROUTING_DAC1_R:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outR2 += data[i];
			outR2 += 2;
		}
		break;
	case MIXER_ROUTING_DAC2_L:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outL += data[i];
			outL += 2;
		}
		break;
	case MIXER_ROUTING_DAC2_R:
		for(i=0;i<OUTPUT_DMA_SIZE;i++)
		{
			*outR += data[i];
			outR += 2;
		}
		break;

	}
}
//#pragma GCC pop_options
//-----------------------------------------------------------------------
/* Output limiter, one per DAC (L and R linked, to keep the stereo image).
 * Up to full scale the mix passes unchanged, so anything that did not clip
 * before sounds exactly as before. When the sum of the voices and the FX
 * return gets louder, the gain drops at once so that no sample exceeds full
 * scale (no clipping), and then recovers smoothly. */
#define MIXER_LIMITER_THRESHOLD	32768.f
//gain recovery per sample: 1-exp(-1/(0.1s * REAL_FS)), i.e. ~100 ms time constant
#define MIXER_LIMITER_RELEASE	0.000227f

INDTCM float mixer_limiterGain[2] = {1.f, 1.f};

//1 = the limiter above, 0 = the stock mix (config menu "lim")
INDTCM uint8_t mixer_limiterOn = 1;

//the stock mix added every voice and the FX return with 16-bit saturation;
//saturating the 32-bit sums after each of them gives exactly the same result
IN_ITCM_RAM static void mixer_saturateMix(int32_t* mix)
{
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE*2;i++)
	{
		mix[i] = __SSAT(mix[i], 16);
	}
}

IN_ITCM_RAM static void mixer_limitBlock(float* gainState, const int32_t* in, int16_t* out)
{
	float gain = *gainState;
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE*2;i+=2)
	{
		const int32_t l = in[i];
		const int32_t r = in[i+1];
		const int32_t absL = l < 0 ? -l : l;
		const int32_t absR = r < 0 ? -r : r;
		const int32_t peak = absL > absR ? absL : absR;

		//instant attack: scale this sample down to full scale
		if(peak * gain > MIXER_LIMITER_THRESHOLD)
		{
			gain = MIXER_LIMITER_THRESHOLD / peak;
		}

		if(gain < 1.f)
		{
			out[i]   = __SSAT((int32_t)(l * gain), 16);
			out[i+1] = __SSAT((int32_t)(r * gain), 16);

			gain += (1.f - gain) * MIXER_LIMITER_RELEASE;
			//snap to exactly 1 (a step of < 0.01 dB): in float the release stalls
			//at ~0.99987 and would never get back to a bit-exact pass-through
			if(gain > 0.999f) gain = 1.f;
		}
		else
		{
			out[i]   = __SSAT(l, 16);
			out[i+1] = __SSAT(r, 16);
		}
	}
	*gainState = gain;
}
//-----------------------------------------------------------------------
//nothing is routed to this output
static uint8_t __attribute__((noinline)) mixer_isSilent(const int32_t* mix)
{
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE*2;i+=4)
	{
		if(mix[i] | mix[i+1] | mix[i+2] | mix[i+3])
			return 0;
	}
	return 1;
}
//-----------------------------------------------------------------------
//engine functions of the voice in a slot
IN_ITCM_RAM static inline void mixer_calcVoiceAsync(VoiceSlot* s)
{
	switch(s->engine)
	{
	case ENGINE_SNARE:	Snare_calcAsync(&s->u.snare);		break;
	case ENGINE_CYMBAL:	Cymbal_calcAsync(&s->u.cymbal);	break;
	case ENGINE_HIHAT:	HiHat_calcAsync(&s->u.hat);		break;
	case ENGINE_MODAL:	Modal_calcAsync(&s->u.modal);		break;
	case ENGINE_STRING:
	case ENGINE_PARTICLE:
	case ENGINE_SINE:
	case ENGINE_FM:
	case ENGINE_VA:
	case ENGINE_STREAM:
	case ENGINE_WAVETABLE:	Shard_calcAsync(&s->u.shard);		break;
	case ENGINE_MIDI:	break;
	default:			calcDrumVoiceAsync(&s->u.drum);	break;
	}
}
IN_ITCM_RAM static inline void mixer_calcVoiceSyncBlock(VoiceSlot* s, int16_t* buf)
{
	switch(s->engine)
	{
	case ENGINE_SNARE:	Snare_calcSyncBlock(&s->u.snare, buf, OUTPUT_DMA_SIZE);		break;
	case ENGINE_CYMBAL:	Cymbal_calcSyncBlock(&s->u.cymbal, buf, OUTPUT_DMA_SIZE);	break;
	case ENGINE_HIHAT:	HiHat_calcSyncBlock(&s->u.hat, buf, OUTPUT_DMA_SIZE);		break;
	case ENGINE_MODAL:	Modal_calcSyncBlock(&s->u.modal, buf, OUTPUT_DMA_SIZE);	break;
	case ENGINE_STRING:
	case ENGINE_PARTICLE:
	case ENGINE_SINE:
	case ENGINE_FM:
	case ENGINE_VA:
	case ENGINE_WAVETABLE:	Shard_calcSyncBlock(&s->u.shard, buf, NULL, OUTPUT_DMA_SIZE);	break;
	default:			calcDrumVoiceSyncBlock(&s->u.drum, buf, OUTPUT_DMA_SIZE);		break;
	}
}
//-----------------------------------------------------------------------
//the output (where the sound really goes, see mixer_checkOutJackAvailable) has one channel
static uint8_t __attribute__((noinline)) mixer_isMonoOutput(const uint8_t routing)
{
	const uint8_t dest = mixer_checkOutJackAvailable(routing);
	return dest != MIXER_ROUTING_DAC1_STEREO && dest != MIXER_ROUTING_DAC2_STEREO && dest != MIXER_ROUTING_OFF
		&& dest != MIXER_ROUTING_FX_BUS;
}
//-----------------------------------------------------------------------
//outputs of USB channels 1+2 and 3+4 (config menu "u12", "u34"), see mixer.h
uint8_t mixer_usbInput[2] = { 0, 0 };
//gain of 3+4 into the reverb at the end of the last block
static float mixer_usbReverbSend = 0.f;

//the voice to its USB channel, whatever its output is. right: NULL if it is mono
static void __attribute__((noinline)) mixer_sendVoice(int16_t* usbOut, const uint8_t v, const int16_t* data, const int16_t* right)
{
	//a track with the engine midi has no sound of its own: the host's audio never goes back to it
	const uint8_t isMidi = voiceSlots[v].engine == ENGINE_MIDI;
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
		usbOut[USB_AUDIO_TO_HOST*i + v] = isMidi ? 0 : right ? (int16_t)((data[i] + right[i]) / 2) : data[i];
}
static uint8_t mixer_isDac2(const uint8_t dest)
{
	return dest == MIXER_ROUTING_DAC2_STEREO || dest == MIXER_ROUTING_DAC2_L || dest == MIXER_ROUTING_DAC2_R;
}
//the finished stereo output 1 to USB channels 1+2, from where it really plays (output2 is DAC1)
static void __attribute__((noinline)) mixer_sendMain(const int16_t* output, const int16_t* output2)
{
	int16_t* const usbOut = usbAudio_beginSend(OUTPUT_DMA_SIZE);
	if(!usbOut) return;
	const uint8_t dest = mixer_checkOutJackAvailable(MIXER_ROUTING_DAC1_STEREO);
	const int16_t* const main = mixer_isDac2(dest) ? output : output2;
	//only one cable: everything is on that side, record it on both
	const uint8_t left = dest == MIXER_ROUTING_DAC1_R || dest == MIXER_ROUTING_DAC2_R;
	const uint8_t right = !(dest == MIXER_ROUTING_DAC1_L || dest == MIXER_ROUTING_DAC2_L);
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		usbOut[2*i]   = main[2*i + left];
		usbOut[2*i+1] = main[2*i + right];
	}
	usbAudio_endSend(OUTPUT_DMA_SIZE);
}
//USB channels 1+2, behind everything else: ducked by gain (NULL: unity)
static void __attribute__((noinline)) mixer_addUsbInput(const int16_t* in, const float* gain, int16_t* output, int16_t* output2)
{
	if(!in || mixer_usbInput[0] >= MIXER_USB_INPUT_OFF || midiVoice_inputTrack())
		return;
	//output2 is DAC1
	int16_t* const out = mixer_isDac2(mixer_checkOutJackAvailable(mixer_usbInput[0])) ? output : output2;
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE*2;i++)
	{
		int16_t x = in[i/2*USB_AUDIO_FROM_HOST + i%2];
		if(gain) x = (int16_t)(x * gain[i/2]);
		out[i] = (int16_t)__SSAT((int32_t)out[i] + x, 16);
	}
}
//USB channels 3+4, the host's effects: into the mix like the effect of the FX bus
static void __attribute__((noinline)) mixer_addUsbReturn(const int16_t* in, int32_t* mix, int32_t* mix2)
{
	if(!in || mixer_usbInput[1] >= MIXER_USB_INPUT_OFF)
		return;
	const uint8_t dest = mixer_checkOutJackAvailable(mixer_usbInput[1]);
	int32_t* const out = mixer_isDac2(dest) ? mix : mix2;
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		const int32_t l = in[USB_AUDIO_FROM_HOST*i+2], r = in[USB_AUDIO_FROM_HOST*i+3];
		switch(dest)
		{
		case MIXER_ROUTING_DAC1_L:
		case MIXER_ROUTING_DAC2_L:	out[2*i] += (l + r) / 2;	break;	//one cable: both sides there
		case MIXER_ROUTING_DAC1_R:
		case MIXER_ROUTING_DAC2_R:	out[2*i+1] += (l + r) / 2;	break;
		default:
			out[2*i]   += l;
			out[2*i+1] += r;
			break;
		}
	}
}
//and into the reverb. duck: gain of each frame, NULL = 1
static void __attribute__((noinline)) mixer_addUsbReverbSend(const int16_t* in, float from, float to, const float* duck, int32_t* reverb)
{
	const float inc = (to - from) * (1.f / OUTPUT_DMA_SIZE);
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		from += inc;
		const float gain = from * TAILREVERB_SEND_SCALE * (duck ? duck[i] : 1.f);
		reverb[2*i]   += (int32_t)(in[USB_AUDIO_FROM_HOST*i+2] * gain);
		reverb[2*i+1] += (int32_t)(in[USB_AUDIO_FROM_HOST*i+3] * gain);
	}
}
//-----------------------------------------------------------------------
//The sends of a voice, after its volume and pan, whatever its output is. The gains move linearly
//over the block from "from" to "to".
IN_ITCM_RAM static void mixer_addFxSend(const int16_t* data, float from, float to, float panL, float panR, int16_t* fx)
{
	const float inc = (to - from) * (1.f / OUTPUT_DMA_SIZE);
	int32_t* stereo = (int32_t*)fx;
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		from += inc;
		const float x = data[i] * from;
		const int32_t send = __PKHBT((int16_t)(x * panL), (int16_t)(x * panR), 16);
		*stereo = __QADD16(*stereo, send);
		stereo++;
	}
}
//duck: gain of each frame, NULL = 1
IN_ITCM_RAM static void mixer_addReverbSend(const int16_t* data, float from, float to, float panL, float panR, const float* duck, int32_t* reverb)
{
	const float inc = (to - from) * (1.f / OUTPUT_DMA_SIZE);
	panL *= TAILREVERB_SEND_SCALE;
	panR *= TAILREVERB_SEND_SCALE;
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		from += inc;
		float x = data[i] * from;
		if(duck) x *= duck[i];
		reverb[0] += (int32_t)(x * panL);
		reverb[1] += (int32_t)(x * panR);
		reverb += 2;
	}
}
//-----------------------------------------------------------------------
IN_ITCM_RAM void mixer_calcNextSampleBlock(int16_t* output,int16_t* output2)
{

	r2_Available = (switch_r2_GPIO_Port->IDR & switch_r2_Pin)>0;
	l1_Available = (switch_l1_GPIO_Port->IDR & switch_l1_Pin)>0;
	l2_Available = (switch_l2_GPIO_Port->IDR & switch_l2_Pin)>0;
	r1_Available = (switch_r1_GPIO_Port->IDR & switch_r1_Pin)>0;

	perfFx_tick();
	const float dubReverbSend = perfFx_dubReverbSend();
	modNode_resetTargets();
	//re assign velocity modulation
	modNode_reassignVeloMod();

	//calc and dispatch LFO
	uint8_t v;
	for(v=0;v<6;v++)
	{
		lfo_dispatchNextValue(&voiceSlots[v].u.c.lfo);
	}

	//update filter frequencies
	for(v=0;v<6;v++)
	{
		SVF_recalcFreq(&voiceSlots[v].u.c.filter);
	}

	//--- Calc async -----
	for(v=0;v<6;v++)
	{
		mixer_calcVoiceAsync(&voiceSlots[v]);
	}

	//CCs and note offs of tracks that play an external instrument, and the audio that comes back by USB
	midiVoice_tick();
	const int16_t* const usbIn = usbAudio_receive(OUTPUT_DMA_SIZE);
	const uint8_t usbStereo = usbAudio_isStereo();
	int16_t* const usbOut = usbStereo ? NULL : usbAudio_beginSend(OUTPUT_DMA_SIZE);

	//calculate trigger io phase
	//trigger_tickPhaseCounter();

	//an array to store intermediate voice samples
	//befor output distribution
	int16_t sampleData[OUTPUT_DMA_SIZE];
	int16_t rightData[OUTPUT_DMA_SIZE];		//(a stereo input from USB or a stereo file)
	int16_t fxBusData[OUTPUT_DMA_SIZE*2];

	const uint8_t pos = 0;
#if CPU_METER
	uint32_t meterStart;
#endif

	//32-bit mix buffers, interleaved L/R like the DMA buffers (see mixer.h)
	int32_t mix[OUTPUT_DMA_SIZE*2];
	int32_t mix2[OUTPUT_DMA_SIZE*2];

	//Clear is necessary, otherwise we keep trash data on non routed outputs
	memset(mix, 0, sizeof(mix));
	memset(mix2, 0, sizeof(mix2));

	bufferTool_clearBuffer(fxBusData,OUTPUT_DMA_SIZE*2);
	//what the voices send to the reverb
	int32_t reverbData[OUTPUT_DMA_SIZE*2];
	uint8_t reverbUsed = 0;

	//master compressor on: voice 1 goes to buffers of its own, so that it can duck all the others
	MasterCompBus* const keyBus = masterComp_begin();
	const uint8_t keyOnFxBus = mixer_audioRouting[0] == MIXER_ROUTING_FX_BUS;

	//calc the voices, decimate them and add them to the selected outputs
	for(v=0;v<6;v++)
	{
		VoiceCommon* const voice = &voiceSlots[v].u.c;
#if CPU_METER
		meterStart = DWT->CYCCNT;
#endif
		uint8_t stereo = 0;
		int16_t* heldRight = &voiceSlots[v].u.midi.heldRight;
		if(voiceSlots[v].engine == ENGINE_MIDI)
			stereo = midiVoice_calcBlock(&voiceSlots[v].u.midi, usbIn, mixer_isMonoOutput(mixer_audioRouting[v]), sampleData, rightData);
		else
		{
			if(voiceSlots[v].engine == ENGINE_STREAM)
			{
				stereo = Shard_calcSyncBlock(&voiceSlots[v].u.shard, sampleData, mixer_isMonoOutput(mixer_audioRouting[v]) ? NULL : rightData, OUTPUT_DMA_SIZE);
				heldRight = &voiceSlots[v].u.shard.e.sample.heldRight;
			}
			else
				mixer_calcVoiceSyncBlock(&voiceSlots[v], sampleData);
			perfFx_shorten(v, sampleData, stereo ? rightData : NULL);
		}
#if CPU_METER
		cpuMeter_section(CPU_SECTION_VOICE1+v, meterStart);
#endif
		//decimate voice
		if(stereo)
		{
			//the right channel in step with the left one
			const float count = mixer_decimation_cnt[v];
			const int16_t held = mixer_voice_samples[v];
			mixer_voice_samples[v] = *heldRight;
			mixer_decimateBlock(v,rightData);
			*heldRight = mixer_voice_samples[v];
			mixer_decimation_cnt[v] = count;
			mixer_voice_samples[v] = held;
		}
		mixer_decimateBlock(v,sampleData);
		if(usbOut) mixer_sendVoice(usbOut, v, sampleData, stereo ? rightData : NULL);
		//copy to selected dma buffer
#if USE_SQRT_LUT
		const float panL = squareRootLut[127-voice->pan];
		const float panR = squareRootLut[voice->pan];
#elif USE_TRIGGERED_PAN
		float panL = voice->triggeredPanL;
		float panR = voice->triggeredPanR;
#else
		const float panL = sqrtf((127-voice->pan)/127.f);
		const float panR = sqrtf(voice->pan/127.f);
#endif
		const uint8_t isKey = v == 0 && keyBus;
		int32_t* const voiceMix = isKey ? keyBus->mix : mix;
		int32_t* const voiceMix2 = isKey ? keyBus->mix2 : mix2;
		const float right = panR;
		if(stereo) panR = 0.f;
		const int16_t* data = sampleData;
addVoice:
		mixer_addDataToOutput(mixer_audioRouting[v], panL, panR, data,&voiceMix[pos],&voiceMix[pos+1],&voiceMix2[pos],&voiceMix2[pos+1],
				isKey ? keyBus->fx : fxBusData);
		if(!mixer_limiterOn)
		{
			mixer_saturateMix(mix);
			mixer_saturateMix(mix2);
		}
		if(isKey && data == sampleData) masterComp_key(sampleData);

		//sends. A voice routed to the FX bus is in the effect already; without an effect there is
		//nothing to send to
		float fxSend = mixer_audioRouting[v] == MIXER_ROUTING_FX_BUS || fxBus.fxType == FX_OFF ? 0.f :
				masterFx_sendGain(masterFx_value[MFX_SEND_FX1 + v]);
		//performance effect "dub": everything into the delay, and into the reverb below
		if(perfFx_isHeld(PERF_DUB) && mixer_audioRouting[v] != MIXER_ROUTING_FX_BUS && fxSend < PERF_DUB_SEND)
			fxSend = PERF_DUB_SEND;
		if(fxSend != 0.f || mixer_fxSend[v] != 0.f)
			mixer_addFxSend(data, mixer_fxSend[v], fxSend, panL, panR, fxBusData);
		float reverbSend = masterFx_sendGain(masterFx_value[MFX_SEND_RVB1 + v]);
		if(reverbSend < dubReverbSend)
			reverbSend = dubReverbSend;
		if(reverbSend != 0.f || mixer_reverbSend[v] != 0.f)
		{
			if(!reverbUsed)
			{
				memset(reverbData, 0, sizeof(reverbData));
				reverbUsed = 1;
			}
			//voice 1 only on the FX bus: the others are ducked in front of it, see below
			mixer_addReverbSend(data, mixer_reverbSend[v], reverbSend, panL, panR,
					keyBus && keyOnFxBus && !isKey ? masterComp_gain : NULL, reverbData);
		}
		if(stereo)
		{
			//the same again with the right channel
			stereo = 0;
			data = rightData;
			panL = 0.f;
			panR = right;
			goto addVoice;
		}
		mixer_fxSend[v] = fxSend;
		mixer_reverbSend[v] = reverbSend;
	}

#if CPU_METER
	//simulate kits with more FM voices: render an extra cymbal voice (into the
	//no longer needed sampleData)
	for(uint8_t i=0;i<cpuMeter.stressFm;i++)
	{
		Cymbal_calcSyncBlock(&mixer_stressVoice, sampleData,OUTPUT_DMA_SIZE);
	}
#endif
#if CPU_METER
	meterStart = DWT->CYCCNT;
#endif
	if(usbOut) usbAudio_endSend(OUTPUT_DMA_SIZE);

	//return of the host's effects
	mixer_addUsbReturn(usbIn, mix, mix2);
	const float usbReverbSend = masterFx_sendGain(masterFx_value[MFX_RVB_USB]);
	if(usbIn && (usbReverbSend != 0.f || mixer_usbReverbSend != 0.f))
	{
		if(!reverbUsed) memset(reverbData, 0, sizeof(reverbData));
		reverbUsed = 1;
		mixer_addUsbReverbSend(usbIn, mixer_usbReverbSend, usbReverbSend, keyBus && keyOnFxBus ? masterComp_gain : NULL, reverbData);
	}
	mixer_usbReverbSend = usbReverbSend;

	//voice 1 on the FX bus: duck the others in front of the effect, else voice 1 would duck itself
	if(keyBus && keyOnFxBus)
	{
		masterComp_duckFx(fxBusData);
		masterComp_duck(mix, mix2);
	}
	FxBus_process(fxBusData,  &mix[pos],&mix[pos+1],&mix2[pos],&mix2[pos+1],
			reverbUsed ? reverbData : NULL, OUTPUT_DMA_SIZE);
	//voice 1 on an output: duck the complete mix with the FX bus
	if(keyBus && !keyOnFxBus)
		masterComp_duck(mix, mix2);
	masterEq_process(mix, mix2);
	if(!mixer_limiterOn)
	{
		mixer_saturateMix(mix);
		mixer_saturateMix(mix2);
		//the sums are within 16 bit now: the limiter passes them unchanged
		mixer_limiterGain[0] = mixer_limiterGain[1] = 1.f;
	}
#if CPU_METER
	cpuMeter_section(CPU_SECTION_FX, meterStart);
#endif

	//global DJ filter on the final mix of all outputs (performance page); off: unchanged
	if(djFilter_process(mix, mix2) && !mixer_limiterOn)
	{
		//its resonance can exceed full scale: clip like the stock mix
		mixer_saturateMix(mix);
		mixer_saturateMix(mix2);
	}

	//bring the sums back into the 16-bit range of the DACs
	if(mixer_limiterGain[0] == 1.f && mixer_isSilent(mix))
		memset(output, 0, OUTPUT_DMA_SIZE*2*sizeof(int16_t));
	else
		mixer_limitBlock(&mixer_limiterGain[0], mix, output);
	mixer_limitBlock(&mixer_limiterGain[1], mix2, output2);

	//before the host's own channels 1+2 are added: a DAW that plays its recording must not feed back
	if(usbStereo) mixer_sendMain(output, output2);
	mixer_addUsbInput(usbIn, keyBus ? masterComp_gain : NULL, output, output2);
/*
	if(activeParameters[UNUSED_PAR_GLO_SAT])
	{
		mixer_saturateOutputs(activeParameters[UNUSED_PAR_GLO_SAT]/127.f, &mix[pos],&mix[pos+1],&mix2[pos],&mix2[pos+1]);
	}
	*/


}
