/*
 * FxBus.c
 *
 *  Created on: 26.08.2020
 *      Author: julian
 *
 * Copyright (C) 2012-2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */


#include "Soundengine/USB/usb_audio.h"
#include "Soundengine/FxBus.h"
#include "Soundengine/DSPAudio/BufferTools.h"
#include "Soundengine/DSPAudio/mixer.h"
#include "Soundengine/DSPAudio/FX/TailReverb.h"
#include "Soundengine/Sequencer/sequencer.h"
#include <string.h>
#include <stdlib.h>
//the voices' sends set the level of the effect: its output has no dry signal
#define WET_ONLY	1.f

INDTCMZ FxBus fxBus;

void FxBus_init()
{
	fxBus.dryWet = WET_ONLY;
	fxBus.audioRouting = 0;
	fxBus.fxType = FX_OFF;

	fxBus.delay.delayType = DELAY_NORMAL;

	Distortion_init(&fxBus.distortion);
	Ringmod_init(&fxBus.ringmod);
	Compressor_init(&fxBus.compressor);
	Delay_init(&fxBus.delay);



#if USE_REVERB
	Reverb_init(&fxBus.reverb);
#endif
}

//the tempo for the synced delay. Every change of its time is a short fade, so follow the tempo only when
//it holds: a MIDI clock jitters by 1 bpm, and its average needs 8 clocks after a start or a change
static uint16_t FxBus_syncBpm(void)
{
	static uint16_t used = 0, last = 0, blocks = 0;
	const uint16_t bpm = seq_getBpm();
	if(bpm == 0)
		return used ? used : 120;
	if(used == 0 || bpm == used)
	{
		used = last = bpm;
		blocks = 0;
		return used;
	}
	if(abs(bpm - last) > (abs(bpm - used) > 1 ? 1 : 0))
	{
		last = bpm;
		blocks = 0;
	}
	//8 clocks = 1/3 of a quarter, in blocks of 1.45 ms
	else if(++blocks >= 20 + (seq_getExtSync() ? 13800 / bpm : 0))
	{
		used = last = bpm;
		blocks = 0;
	}
	return used;
}
static void FxBus_updateSyncedDelay(void)
{
	//here and not when a setting changes: also an LFO on the time and the tempo arrive this way
	float time = fxBus.parameter[0];
	time = time < 0.f ? 0.f : time > 1.f ? 1.f : time;
	const uint8_t note = Delay_noteOfTime((uint8_t)(time * 127.f + 0.5f));
	Delay_setSyncedTime(&fxBus.delay, Delay_noteSamples(note, FxBus_syncBpm()));
}

IN_ITCM_RAM void FxBus_process(int16_t *fxBuffer, int32_t* outL,int32_t* outR,int32_t* outL2, int32_t* outR2, const int32_t* reverbSends, uint32_t size)
{
	int32_t* out;
	int32_t* out2 = NULL;
	//values 6-8 were the USB outputs up to 0.8, now output 1: left, right, stereo
	uint8_t routing = fxBus.audioRouting;
	switch(routing)
	{
	case MIXER_ROUTING_DAC2_R + 1:	routing = MIXER_ROUTING_DAC1_L;			break;
	case MIXER_ROUTING_DAC2_R + 2:	routing = MIXER_ROUTING_DAC1_R;			break;
	case MIXER_ROUTING_DAC2_R + 3:	routing = MIXER_ROUTING_DAC1_STEREO;	break;
	}
	// stereo: St1 and St2
	const uint8_t channels = routing < MIXER_ROUTING_DAC1_L ? 2 : 1;
	switch(routing)
	{
	default:
	case MIXER_ROUTING_DAC1_STEREO:
		out = outL2;
		out2 = outR2;
		break;
	case MIXER_ROUTING_DAC2_STEREO:
		out = outL;
		out2 = outR;
		break;
	case MIXER_ROUTING_DAC1_L:
		out = outL2;
		break;
	case MIXER_ROUTING_DAC1_R:
		out = outR2;
		break;
	case MIXER_ROUTING_DAC2_L:
		out = outL;
		break;
	case MIXER_ROUTING_DAC2_R:
		out = outR;
		break;
	}

	//the reverb needs the output of the effect alone: collect it first, then add both to the output
	int32_t fxOut[OUTPUT_DMA_SIZE*2];
	int32_t* const dest = out;
	const uint8_t reverb = reverbSends || tailReverb_isActive();
	if(reverb)
	{
		memset(fxOut, 0, sizeof(fxOut));
		out = fxOut;
		if(out2) out2 = fxOut + 1;
	}

	switch(fxBus.fxType)
	{
	default:
	case FX_OFF:
	{
		if(channels == 2)
		{
			for(uint8_t i=0;i<size*2;i++)
			{
				out[i] += fxBuffer[i];
			}
		}
		else
		{
			//mono out: left channel of the FX bus
			for(uint8_t i=0;i<size;i++)
			{
				*out += fxBuffer[i*2];
				out +=2;
			}
		}
	}
	break;

	case FX_DISTORTION:
		Distortion_process(&fxBus.distortion, fxBuffer, out, out2, size, channels, WET_ONLY);
		break;

	case FX_RING:
		Ringmod_process(&fxBus.ringmod, fxBuffer, out, out2, size, channels, WET_ONLY);
		break;

	case FX_COMPRESSOR:
		Compressor_process(&fxBus.compressor, fxBuffer, out, out2, size, channels, WET_ONLY);
		break;

	case FX_DELAY:
		if(fxBus.delay.delayType == DELAY_SYNC)
			FxBus_updateSyncedDelay();
		if(fxBus.delay.delayType == DELAY_NORMAL || fxBus.delay.delayType == DELAY_SYNC)
		{
			Delay_process(&fxBus.delay, fxBuffer, out, out2, size, channels, WET_ONLY);
		}
		else
		{
			Delay_processPingPong(&fxBus.delay, fxBuffer, out, out2, size, channels, WET_ONLY);
		}
		break;
#if USE_REVERB
	case FX_REVERB:
		Reverb_process(&fxBus.reverb, fxBuffer, out, out2, size, channels, WET_ONLY);
		break;
#endif

	}

	if(reverb)
	{
		tailReverb_process(fxOut, reverbSends, dest, channels);
	}
}

void FxBus_prepareFxChange()
{
	//memset(FX_BUFFER, 0, FX_BUFFER_SIZE*sizeof(__fp16) );
//	Ringmod_resetPhase(&fxBus.ringmod);
}

IN_ITCM_RAM void FxBus_updateParameter()
{
	switch(fxBus.fxType)
	{
	case FX_OFF:

		break;

	case FX_DISTORTION:
		Distortion_setDrive(&fxBus.distortion, fxBus.parameter[0] );
		Distortion_setParam1(&fxBus.distortion, fxBus.parameter[1] );
		Distortion_setParam2(&fxBus.distortion, fxBus.parameter[2] );
		Distortion_setParam3(&fxBus.distortion, fxBus.parameter[3] );
		break;

	case FX_RING:
		Ringmod_setFreq(&fxBus.ringmod, fxBus.parameter[0] );
		//Ringmod_setWave(&fxBus.ringmod, fxBus.parameter[1] );
		break;

	case FX_COMPRESSOR:

		Compressor_setAttack(&fxBus.compressor , fxBus.parameter[0]);
		Compressor_setRelease(&fxBus.compressor , fxBus.parameter[1]);
		Compressor_setTreshold(&fxBus.compressor , fxBus.parameter[2]);
		Compressor_setGain(&fxBus.compressor , fxBus.parameter[3]);
		break;

	case FX_DELAY:
		if(fxBus.delay.delayType != DELAY_SYNC)	//(FxBus_updateSyncedDelay)
		{
			fxBus.delay.syncedSamples = 0;
			Delay_setRange(&fxBus.delay, fxBus.parameter[1]);
			Delay_setDelayTime(&fxBus.delay, fxBus.parameter[0]);
		}
		Delay_setFilter(&fxBus.delay, fxBus.parameter[2]);
		Delay_setFeedback(&fxBus.delay, fxBus.parameter[3]);

		break;
#if USE_REVERB
	case FX_REVERB:
		Reverb_setDelayTime(&fxBus.reverb, fxBus.parameter[0]);
		Reverb_setFeedback(&fxBus.reverb, fxBus.parameter[1]);
		Reverb_setComposition(&fxBus.reverb, fxBus.parameter[2]);

		Reverb_setVariation(&fxBus.reverb, fxBus.parameter[3]);
		break;
#endif
	default:
		break;
	}
}

IN_ITCM_RAM void FxBus_setParameter(uint8_t idx, float value)
{
	fxBus.parameter[idx] = value;

	FxBus_updateParameter();


}


