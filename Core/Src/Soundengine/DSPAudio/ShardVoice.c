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
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/DSPAudio/modulationNode.h"
#include "Soundengine/config.h"
#include "IO/adcPots.h"
#include "Soundengine/Sequencer/sequencer.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

#define SHARD_SEED_STEP	0x2545F491u	//every slot has its own random numbers
#define SHARD_VA_MAX_CUTOFF	0.4f	//the filter envelope of va opens up to here
#define SHARD_C4		261.6256f	//Claudia plays the recording at its pitch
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
	case SHARD_SINE:
		sineSource_init(&v->e.sine);
		v->e.sine.noise += slot * SHARD_SEED_STEP;
		break;
	case SHARD_VA:
		vaSource_init(&v->e.va);
		break;
	case SHARD_CLAUDIA:
		claudia_init(&v->e.claudia, slot);
		//sounds without a trigger
		v->velo = 1.f;
		v->osc.baseNote = SEQ_DEFAULT_NOTE;
		break;
	default:
		fmSource_init(&v->e.fm);
		break;
	}
}
//------------------------------------------------------------------------------------
static void Shard_setPan(ShardVoice* v)
{
	v->triggeredPanL = sqrtf((127-v->pan)/127.f);
	v->triggeredPanR = sqrtf(v->pan/127.f);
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

	Shard_setPan(v);

	v->pending = 1;
}
//------------------------------------------------------------------------------------
void Shard_setRole(ShardVoice* v, const uint8_t role, const float value)
{
	//string: -, damping, structure, brightness, exciter level
	//particle: -, resonance/diffusion, spread, density
	//sine: harmonic, sweep decay, sweep, click, fold, sub, noise
	//fm: ratio 2, depth 1, tone, feedback 1, ratio 1, fine 1, depth 2
	//claudia: texture, position, density, size, input, dry level of the input, freeze
	//va: detune, filter envelope decay, its amount, glide, shape, pulse width, sub
	float* setting = NULL;
	float range = 1.f;
	switch(v->type)
	{
	case SHARD_STRING:
	{
		ShardString* s = &v->e.string;
		float* const settings[NUM_SHARD_ROLES] = { NULL, &s->damping, &s->structure, &s->brightness, &s->exciter, NULL, NULL };
		if(role < NUM_SHARD_ROLES) setting = settings[role];
		break;
	}
	case SHARD_PARTICLE:
	{
		ShardParticle* p = &v->e.particle;
		float* const settings[NUM_SHARD_ROLES] = { NULL, &p->resonance, &p->spread, &p->density, NULL, NULL, NULL };
		if(role < NUM_SHARD_ROLES) setting = settings[role];
		break;
	}
	case SHARD_SINE:
	{
		SineSource* s = &v->e.sine;
		float* const settings[NUM_SHARD_ROLES] = { &s->harmonic, &s->sweepDecay, &s->sweep, &s->click, &s->fold, &s->sub, &s->noiseLevel };
		if(role < NUM_SHARD_ROLES) setting = settings[role];
		range = 127.f;
		break;
	}
	case SHARD_CLAUDIA:
	{
		ClaudiaSettings* s = &v->e.claudia;
		float* const settings[NUM_SHARD_ROLES] = { &s->texture, &s->position, &s->density, &s->size, &s->input, &s->dry, &s->freeze };
		if(role < NUM_SHARD_ROLES) setting = settings[role];
		range = 127.f;
		break;
	}
	case SHARD_VA:
	{
		VaSource* s = &v->e.va;
		float* const settings[NUM_SHARD_ROLES] = { &s->detune, &s->envDecay, &s->envAmount, &s->glide, &s->shape, &s->width, &s->sub };
		if(role < NUM_SHARD_ROLES) setting = settings[role];
		range = 127.f;
		break;
	}
	default:
	{
		FmSource* s = &v->e.fm;
		float* const settings[NUM_SHARD_ROLES] = { &s->ratio2, &s->depth1, &s->tone, &s->feedback1, &s->ratio1, &s->fine1, &s->depth2 };
		if(role < NUM_SHARD_ROLES) setting = settings[role];
		range = 127.f;
		break;
	}
	}
	if(setting)
		*setting = (value < 0.f ? 0.f : value > 1.f ? 1.f : value) * range;
	//after the value: the audio interrupt may come in between
	if(v->type == SHARD_SINE)
		v->e.sine.dirty = 1;
	else if(v->type == SHARD_FM)
		v->e.fm.dirty = 1;
	else if(v->type == SHARD_VA)
		v->e.va.dirty = 1;
}
//------------------------------------------------------------------------------------
//Claudia with the longest decay: always on, the steps only set pitch and velocity
static uint8_t Shard_isHeld(const ShardVoice* v)
{
	if(v->type != SHARD_CLAUDIA)
		return 0;
	//(slot 6 gets the decay of track 6 or 7 with the trigger: that of track 6 counts)
	const double decay = v->slot == NUM_VOICE_SLOTS-1 ? voiceSlots[v->slot].decay[0] : v->oscVolEg.decay;
	return decay <= slopeEg2_calcDecay(127);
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
	const float freq = v->type == SHARD_VA ? vaSource_glide(&v->e.va, v->osc.freq) : v->osc.freq;
	const float f0 = freq * v->osc.pitchMod * v->osc.modNodeValue * (1.f / REAL_FS);
	v->f0 = f0 < 0.0001f ? 0.0001f : f0 > 0.45f ? 0.45f : f0;

	if(start)
	{
		const uint8_t restarts = v->type == SHARD_SINE || v->type == SHARD_FM;
		v->freshHit = !v->sounding || restarts;
		if(restarts)
		{
			//every hit starts from rest, the rest of the previous one fades out
			v->declick = v->sounding ? v->lastOut : 0.f;
			SVF_reset(&v->filter);
			slopeEg2_trigger(&v->oscVolEg);
			if(v->oscVolEg.state == EG_A)
				v->oscVolEg.value = 0;
		}
		else
		{
			//string and particles go on, the new hit adds to them; the oscillators of va run on
			if(!v->sounding)
				SVF_reset(&v->filter);
			slopeEg2_trigger(&v->oscVolEg);
		}
		v->strike = 1;
		v->sounding = 1;
	}
	v->egValueOscVol = slopeEg2_calc(&v->oscVolEg);
	if(Shard_isHeld(v))
	{
		v->sounding = 1;
		v->freshHit = 0;
		Shard_setPan(v);	//there may never be a trigger
		v->egValueOscVol = seq_isTrackMuted(v->slot) ? 0.f : 1.f;
	}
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
}
//------------------------------------------------------------------------------------
//the filter of va: its envelope opens it above the voice's cutoff. The cutoff itself isn't touched, as
//knobs and modulation may set it at any time
static void Shard_vaFilter(ShardVoice* v, int16_t* buf)
{
	ResonantFilter filter = v->filter;
	const float cutoff = filter.f;
	const float limit = cutoff > SHARD_VA_MAX_CUTOFF ? cutoff : SHARD_VA_MAX_CUTOFF;
	for(uint8_t i=0;i<VA_BLOCK_SIZE;i+=VA_CONTROL)
	{
		const float f = cutoff * vaSource_filterStep(&v->e.va);
		filter.f = f > limit ? limit : f;
		SVF_recalcFreq(&filter);
		SVF_calcBlockZDF(&filter,v->filterType,&buf[i],VA_CONTROL);
	}
	v->filter.s1 = filter.s1;
	v->filter.s2 = filter.s2;
	v->filter.a = filter.a;
	v->filter.b = filter.b;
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
	case SHARD_SINE:
		sineSource_render(&v->e.sine, strike, v->f0, out);
		active = 1;
		break;
	case SHARD_VA:
		vaSource_render(&v->e.va, strike, strike && v->freshHit, v->f0, out);
		active = 1;
		break;
	case SHARD_CLAUDIA:
		//only one slot has the recording
		if(claudia_slot() == v->slot)
			claudia_render(&v->e.claudia, strike, v->f0 * (REAL_FS / SHARD_C4), out);
		else
			memset(out, 0, sizeof(out));
		active = 1;
		break;
	default:
		fmSource_render(&v->e.fm, strike, v->f0, out);
		active = 1;
		break;
	}
	transient_calcBlock(&v->transGen,transBuf,size);
	for(uint8_t i=0;i<size;i++)
	{
		buf[i] = __SSAT((int32_t)(out[i] * 32767.f) + transBuf[i], 16);
		active |= transBuf[i] != 0;
	}
	if(v->type == SHARD_VA && v->e.va.env > 0.f)
		Shard_vaFilter(v,buf);
	else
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
	const uint8_t closed = !Shard_isHeld(v) && v->egValueOscVol <= 0.f && (v->oscVolEg.state == EG_D || v->oscVolEg.state == EG_STOPPED);
	if(v->declick == 0.f && (closed || (!active && peak <= 1)))
		Shard_rest(v);
}
