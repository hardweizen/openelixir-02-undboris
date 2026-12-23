/*
 * ShardVoice.c
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 */
#include "Soundengine/DSPAudio/ShardVoice.h"
#include "Soundengine/DSPAudio/modulationNode.h"
#include "Soundengine/config.h"
#include "IO/adcPots.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

#define SHARD_SEED_STEP	0x2545F491u	//every slot has its own random numbers
#define SHARD_DECLICK	0.93f	//per sample: a cut off hit fades out within 1 ms

//------------------------------------------------------------------------------------
void Shard_init(ShardVoice* v, uint8_t slot, uint8_t type)
{
	v->slot = slot;
	initOnePole(&v->FaderVolumeFilter);
	setOnePoleCoef(&v->FaderVolumeFilter,0.1);
	SnapEg_init(&v->snapEg);
	v->pan = 0;
	v->vol = 0.8f;

	v->osc.freq = 440;
	v->osc.waveform = 0;
	v->osc.fmMod = 0;
	v->osc.midiFreq = 70<<8 | 64;
	v->osc.pitchMod = 1.0f;
	v->osc.modNodeValue = 1;

	setDistortionShape(&v->distortion, 0.f);
	v->volumeMod = 1;
	transient_init(&v->transGen);
	slopeEg2_init(&v->oscVolEg);
	SVF_init(&v->filter);
	lfo_init(&v->lfo);

	v->type = type;
	v->f0 = 0.01f;
	switch(type)
	{
	case SHARD_STRING:
		shardString_init(&v->e.string);
		v->e.string.noise += slot * SHARD_SEED_STEP;
		break;
	case SHARD_PARTICLE:
		shardParticle_init(&v->e.particle, slot);
		v->e.particle.noise += slot * SHARD_SEED_STEP;
		break;
	default:
		shardBassDrum_init(&v->e.bassDrum);
		v->e.bassDrum.noise += slot * SHARD_SEED_STEP;
		break;
	}
}
//------------------------------------------------------------------------------------
void Shard_trigger(ShardVoice* v, const uint8_t vel, const uint8_t note)
{
	lfo_retrigger(v->slot);
	modNode_updateValue(&velocityModulators[v->slot],vel/127.f);

	v->velo = vel/127.f;
	osc_setBaseNote(&v->osc,note);
	transient_trigger(&v->transGen);
	SnapEg_trigger(&v->snapEg);

	v->triggeredPanL = sqrtf((127-v->pan)/127.f);
	v->triggeredPanR = sqrtf(v->pan/127.f);

	v->pending = 1;
}
//------------------------------------------------------------------------------------
void Shard_setRole(ShardVoice* v, const uint8_t role, const float value)
{
	//string: -, damping, structure, brightness, exciter level
	//particle: -, resonance/diffusion, spread, density
	//trx-bd: drive, sweep decay, sweep, hold, click, decay
	float* setting = NULL;
	switch(v->type)
	{
	case SHARD_STRING:
	{
		ShardString* s = &v->e.string;
		float* const settings[NUM_SHARD_ROLES] = { NULL, &s->damping, &s->structure, &s->brightness, &s->exciter, NULL };
		if(role < NUM_SHARD_ROLES) setting = settings[role];
		break;
	}
	case SHARD_PARTICLE:
	{
		ShardParticle* p = &v->e.particle;
		float* const settings[NUM_SHARD_ROLES] = { NULL, &p->resonance, &p->spread, &p->density, NULL, NULL };
		if(role < NUM_SHARD_ROLES) setting = settings[role];
		break;
	}
	default:
	{
		ShardBassDrum* b = &v->e.bassDrum;
		float* const settings[NUM_SHARD_ROLES] = { &b->drive, &b->sweepDecay, &b->sweep, &b->hold, &b->click, &b->decay };
		if(role < NUM_SHARD_ROLES) setting = settings[role];
		b->dirty = 1;
		break;
	}
	}
	if(setting)
		*setting = value < 0.f ? 0.f : value > 1.f ? 1.f : value;
}
//------------------------------------------------------------------------------------
void Shard_calcAsync(ShardVoice* v)
{
	const uint8_t start = v->pending;
	v->pending = 0;

	//transient "snap" mode: a short pitch drop like the other engines
	v->osc.pitchMod = 1.f;
	if(v->transGen.waveform == 0)
	{
		const float snapVal = SnapEg_calc(&v->snapEg, v->transGen.pitch);
		v->osc.pitchMod += snapVal * v->transGen.volume;
	}
	const float f0 = v->osc.freq * v->osc.pitchMod * v->osc.modNodeValue * (1.f / REAL_FS);
	v->f0 = f0 < 0.0001f ? 0.0001f : f0 > 0.45f ? 0.45f : f0;

	if(start)
	{
		v->freshHit = !v->sounding || v->type == SHARD_BASSDRUM;
		if(v->type == SHARD_BASSDRUM)
		{
			//every kick starts from rest, the rest of the previous one fades out
			v->declick = v->sounding ? v->lastOut : 0.f;
			SVF_reset(&v->filter);
			slopeEg2_trigger(&v->oscVolEg);
			if(v->oscVolEg.state == EG_A)
				v->oscVolEg.value = 0;
		}
		else
		{
			//string and particles go on, the new hit adds to them
			if(!v->sounding)
				SVF_reset(&v->filter);
			slopeEg2_trigger(&v->oscVolEg);
		}
		v->strike = 1;
		v->sounding = 1;
	}
	v->egValueOscVol = slopeEg2_calc(&v->oscVolEg);
}
//------------------------------------------------------------------------------------
//the amp envelope has closed or the sound has died away
static void Shard_rest(ShardVoice* v)
{
	v->sounding = 0;
	v->lastVolume = 0.f;
	v->lastOut = 0.f;
	if(v->type == SHARD_STRING)
		shardString_stop(&v->e.string);
	else if(v->type == SHARD_PARTICLE)
		shardParticle_stop(&v->e.particle);
	else
		v->e.bassDrum.active = 0;
}
//------------------------------------------------------------------------------------
void Shard_calcSyncBlock(ShardVoice* v, int16_t* buf, const uint8_t size)
{
	const float faderVolume = adc_getFaderVolume(v->slot);
	if(!v->sounding)
	{
		calcOnePole(&v->FaderVolumeFilter, faderVolume);
		memset(buf, 0, size * sizeof(int16_t));
		return;
	}

	float out[SHARD_BLOCK_SIZE];
	int16_t transBuf[SHARD_BLOCK_SIZE];
	uint8_t active;
	const uint8_t strike = v->strike;
	v->strike = 0;
	switch(v->type)
	{
	case SHARD_STRING:
		if(strike) v->e.string.accent = v->velo;
		shardString_render(&v->e.string, strike, v->f0, out);
		active = v->e.string.active;
		break;
	case SHARD_PARTICLE:
		shardParticle_render(&v->e.particle, strike, v->f0, out);
		active = 1;		//until the amp envelope closes
		break;
	default:
		if(strike) v->e.bassDrum.accent = v->velo;
		shardBassDrum_render(&v->e.bassDrum, strike, v->f0, out);
		active = v->e.bassDrum.active;
		break;
	}
	transient_calcBlock(&v->transGen,transBuf,size);
	for(uint8_t i=0;i<size;i++)
	{
		buf[i] = __SSAT((int32_t)(out[i] * 32767.f) + transBuf[i], 16);
		active |= transBuf[i] != 0;
	}
	SVF_calcBlockZDF(&v->filter,v->filterType,buf,size);

	//the amp envelope advances once per block: ramp the level over the block
	v->combinedVolume = v->vol * v->egValueOscVol * (v->volumeMod ? v->velo : 1.f);
	float gain = v->freshHit ? v->combinedVolume : v->lastVolume;
	const float step = (v->combinedVolume - gain) / size;
	v->freshHit = 0;
	int32_t peak = 0;
	for(uint8_t i=0;i<size;i++)
	{
		gain += step;
		peak |= abs(buf[i]);
		buf[i] = __SSAT((int32_t)(gain * buf[i] * calcOnePole(&v->FaderVolumeFilter, faderVolume)), 16);
	}
	v->lastVolume = v->combinedVolume;
	calcDistBlock(&v->distortion,buf,size);

	if(v->declick != 0.f)
	{
		float x = v->declick;
		for(uint8_t i=0;i<size;i++)
		{
			buf[i] = __SSAT(buf[i] + (int32_t)x, 16);
			x *= SHARD_DECLICK;
		}
		v->declick = fabsf(x) < 1.f ? 0.f : x;
	}
	v->lastOut = buf[size-1];

	//envelope closed, or the source has ended and the filter has rung out
	const uint8_t closed = v->egValueOscVol <= 0.f && (v->oscVolEg.state == EG_D || v->oscVolEg.state == EG_STOPPED);
	if(v->declick == 0.f && (closed || (!active && peak <= 1)))
		Shard_rest(v);
}
