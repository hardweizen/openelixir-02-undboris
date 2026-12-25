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
#include "Soundengine/PerfFx.h"
#include "Soundengine/DSPAudio/BufferTools.h"
#include "Soundengine/DSPAudio/mixer.h"
#include "Soundengine/DSPAudio/FX/TailReverb.h"
#include "Soundengine/DSPAudio/FX/Claudia.h"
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
//the performance effect "dub" needs a delay: that of the kit, or if it has another effect this one,
//which fades out after the button is released
static struct
{
	Delay delay;
	uint8_t on;
	float level;		//of the delay
	float kitLevel;		//of the kit's effect, which pauses while the button is held
} fxBus_dub = { .kitLevel = 1.f };
static float fxBus_dubFilter[2][2];	//state of the high-pass
#define DUB_FILTER		0.85f		//squared: PERF_DUB_TONE
#define DUB_FADE_BLOCKS	690		//1 s
#define DUB_FADE_FEEDBACK	0.5f

static void FxBus_processDelay(Delay* d, int16_t *fxBuffer, int32_t* out, int32_t* out2, uint32_t size, uint8_t channels)
{
	const float feedback = d->feedback;
	const float tone = d->tone.r;
	const float tone2 = d->tone2.r;
	const float dub = perfFx_dubFeedback();
	const float highPass = perfFx_dubHighPass();
	const uint32_t from = d->write;
	const float limit = perfFx_dubFeedbackLimit();
	if(feedback > limit)
		d->feedback = limit;
	if(dub != 0.f)
	{
		d->feedback += (1.f - d->feedback) * dub;
		if(tone < PERF_DUB_TONE) d->tone.r += (PERF_DUB_TONE - tone) * dub;
		if(tone2 < PERF_DUB_TONE) d->tone2.r += (PERF_DUB_TONE - tone2) * dub;
	}
	if(d->delayType == DELAY_NORMAL || d->delayType == DELAY_SYNC)
		Delay_process(d, fxBuffer, out, out2, size, channels, WET_ONLY);
	else
		Delay_processPingPong(d, fxBuffer, out, out2, size, channels, WET_ONLY);
	d->feedback = feedback;
	if(dub != 0.f)
	{
		d->tone.r = tone;
		d->tone2.r = tone2;
	}
	if(highPass != 0.f)
		Delay_highPass(d, from, size, highPass, perfFx_dubDrive(), fxBus_dubFilter);
	else
		memset(fxBus_dubFilter, 0, sizeof(fxBus_dubFilter));
}
//adds a stereo block (mono: only the left channel) with a gain that moves from "from" to "to"
static void FxBus_addFaded(int32_t* out, const int32_t* in, uint32_t size, uint8_t channels, float from, float to)
{
	const float step = (to - from) / size;
	for(uint32_t i=0;i<size;i++)
	{
		out[0] += (int32_t)(in[0] * from);
		if(channels == 2) out[1] += (int32_t)(in[1] * from);
		from += step;
		out += 2;
		in += 2;
	}
}
//the delays and Claudia share FX_BUFFER: whoever takes it over finds it empty
static uint8_t fxBus_isClaudias;
static void FxBus_takeBuffer(const uint8_t claudia)
{
	if(claudia == fxBus_isClaudias)
		return;
	fxBus_isClaudias = claudia;
	if(claudia)
		claudia_init();
	else
		memset(FX_BUFFER, 0, sizeof(__fp16) * (FX_BUFFER_SIZE + 1));
}
static void FxBus_startDub(void)
{
	if(!fxBus_dub.on)
	{
		//nothing old in the echoes
		fxBus_isClaudias = 0;
		memset(FX_BUFFER, 0, sizeof(__fp16) * (FX_BUFFER_SIZE + 1));
		Delay_init(&fxBus_dub.delay);
		fxBus_dub.delay.delayType = DELAY_SYNC;
		Delay_setFilter(&fxBus_dub.delay, DUB_FILTER);
		Delay_setFeedback(&fxBus_dub.delay, DUB_FADE_FEEDBACK);
		fxBus_dub.level = 1.f;
	}
	fxBus_dub.on = 1;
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

	//"dub" with a kit that has another effect: the delay plays instead of it
	const uint8_t dub = perfFx_isHeld(PERF_DUB) && fxBus.fxType != FX_DELAY;
	if(fxBus.fxType == FX_DELAY)
		fxBus_dub.on = 0;	//(they share the buffer)
	int32_t kitOut[OUTPUT_DMA_SIZE*2];
	int32_t* const effectOut = out;
	const float kitLevel = fxBus_dub.kitLevel;
	fxBus_dub.kitLevel = dub ? 0.f : 1.f;
	const uint8_t kitFades = kitLevel != fxBus_dub.kitLevel;
	if(kitFades)
	{
		memset(kitOut, 0, sizeof(kitOut));
		out = kitOut;
		if(out2) out2 = kitOut + 1;
	}

	if(!dub || kitFades)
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
		FxBus_takeBuffer(0);
		if(fxBus.delay.delayType == DELAY_SYNC)
			FxBus_updateSyncedDelay();
		FxBus_processDelay(&fxBus.delay, fxBuffer, out, out2, size, channels);
		break;

	case FX_CLAUDIA:
		if(fxBus_dub.on)
			break;		//its echoes still fade out in the same buffer
		FxBus_takeBuffer(1);
		claudia_process(fxBus.parameter, fxBuffer, out, channels);
		break;
#if USE_REVERB
	case FX_REVERB:
		Reverb_process(&fxBus.reverb, fxBuffer, out, out2, size, channels, WET_ONLY);
		break;
#endif

	}
	if(kitFades)
		FxBus_addFaded(effectOut, kitOut, size, channels, kitLevel, fxBus_dub.kitLevel);

	//(after the last block of Claudia, as it clears the buffer)
	if(dub)
		FxBus_startDub();
	if(fxBus_dub.on)
	{
		const float level = fxBus_dub.level;
		if(dub)
			fxBus_dub.level = level < 0.95f ? level + 0.05f : 1.f;	//(pressed again while it faded out)
		else
		{
			//released: the echoes fade out, nothing new goes in
			memset(fxBuffer, 0, size * 2 * sizeof(int16_t));
			fxBus_dub.level = level > 1.f / DUB_FADE_BLOCKS ? level - 1.f / DUB_FADE_BLOCKS : 0.f;
			fxBus_dub.on = fxBus_dub.level != 0.f;
		}
		memset(kitOut, 0, sizeof(kitOut));
		Delay_setSyncedTime(&fxBus_dub.delay, Delay_noteSamples(DELAY_NOTE_DEFAULT, FxBus_syncBpm()));
		FxBus_processDelay(&fxBus_dub.delay, fxBuffer, kitOut, kitOut + 1, size, channels);
		FxBus_addFaded(effectOut, kitOut, size, channels, level, fxBus_dub.level);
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


