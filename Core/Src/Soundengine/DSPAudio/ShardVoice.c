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
#include "Soundengine/MIDI/MidiNoteNumbers.h"
#include "IO/adcPots.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

#define SHARD_SEED_STEP	0x2545F491u	//every slot has its own random numbers
#define SHARD_VA_MAX_CUTOFF	0.4f	//the filter envelope of va opens up to here
#define SHARD_DECLICK	0.93f	//per sample: a cut off hit fades out within 1 ms

//the start of a file in the voice takes no RAM that the largest engine doesn't need anyway
_Static_assert(sizeof(SampleSource) <= sizeof(ShardString), "SampleSource makes the voices larger");
_Static_assert(sizeof(WavetableSource) <= sizeof(ShardString), "WavetableSource makes the voices larger");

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
	case SHARD_STREAM:
		sampleSource_init(&v->e.sample);
		break;
	case SHARD_WAVETABLE:		//all 0
		break;
	default:
		fmSource_init(&v->e.fm);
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
	//sine: harmonic, sweep decay, sweep, click, fold, sub, noise
	//fm: ratio 2, depth 1, tone, feedback 1, ratio 1, fine 1, depth 2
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
	case SHARD_VA:
	{
		VaSource* s = &v->e.va;
		float* const settings[NUM_SHARD_ROLES] = { &s->detune, &s->envDecay, &s->envAmount, &s->glide, &s->shape, &s->width, &s->sub };
		if(role < NUM_SHARD_ROLES) setting = settings[role];
		range = 127.f;
		break;
	}
	case SHARD_STREAM:		//sampleSource_setRole
	case SHARD_WAVETABLE:		//wavetable_setRole
		return;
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
		const uint8_t restarts = v->type == SHARD_SINE || v->type == SHARD_FM || v->type == SHARD_STREAM || v->type == SHARD_WAVETABLE;
		v->freshHit = !v->sounding || restarts;
		if(restarts)
		{
			//every hit starts from rest, the rest of the previous one fades out
			v->declick = v->sounding ? v->lastOut : 0.f;
			SVF_reset(&v->filter);
			if(v->type == SHARD_STREAM)
			{
				SampleSource* s = &v->e.sample;
				s->declick = v->sounding ? s->lastOut : 0.f;
				memset(s->filter, 0, sizeof(s->filter));
			}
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
	else if(v->type == SHARD_STREAM)
		sampleSource_rest(&v->e.sample);
	else if(v->type == SHARD_WAVETABLE)
		wavetable_rest(&v->e.wavetable);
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
//"stream": 1 = as recorded
static float Shard_sampleSpeed(const ShardVoice* v)
{
	const float speed = v->f0 * REAL_FS / MidiNoteFrequencies[SHARD_SAMPLE_NOTE];
	//the middle of fine isn't exactly in tune: without interpolation between the samples there
	return fabsf(speed - 1.f) < 0.0003f ? 1.f : speed;
}
//------------------------------------------------------------------------------------
//the knob moves a file that is playing, a stereo file by its balance: both sides unchanged in the middle
static void Shard_samplePan(ShardVoice* v, const uint8_t stereo)
{
	if(stereo)
	{
		v->triggeredPanL = v->pan <= 63 ? 1.f : sqrtf((127 - v->pan) * (1.f / 64.f));
		v->triggeredPanR = v->pan >= 63 ? 1.f : sqrtf(v->pan * (1.f / 63.f));
	}
	else
	{
		v->triggeredPanL = sqrtf((127 - v->pan) / 127.f);
		v->triggeredPanR = sqrtf(v->pan / 127.f);
	}
}
//------------------------------------------------------------------------------------
//source and transient into buf, returns 0 if the transient is silent
static uint8_t Shard_mixTransient(const float* out, const int16_t* transBuf, int16_t* buf, const uint8_t size)
{
	uint8_t active = 0;
	for(uint8_t i=0;i<size;i++)
	{
		buf[i] = __SSAT((int32_t)(out[i] * 32767.f) + transBuf[i], 16);
		active |= transBuf[i] != 0;
	}
	return active;
}
//------------------------------------------------------------------------------------
//the level moves from gain by step, then the drive. returns the peak in front of it
static int32_t Shard_calcLevel(ShardVoice* v, int16_t* buf, float gain, const float step, const float faderVolume, const uint8_t size)
{
	int32_t peak = 0;
	for(uint8_t i=0;i<size;i++)
	{
		gain += step;
		peak |= abs(buf[i]);
		buf[i] = __SSAT((int32_t)(gain * buf[i] * calcOnePole(&v->FaderVolumeFilter, faderVolume)), 16);
	}
	calcDistBlock(&v->distortion,buf,size);
	return peak;
}
//------------------------------------------------------------------------------------
//the same for "stream" and "wavetable": both channels at once (right: NULL for a mono file), and without drive the file stays as it is
static int32_t Shard_calcSampleLevel(ShardVoice* v, int16_t* buf, int16_t* right, float gain, const float step, const float faderVolume, const uint8_t size)
{
	int32_t peak = 0;
	OnePoleFilter fader = v->FaderVolumeFilter;
	for(uint8_t i=0;i<size;i++)
	{
		gain += step;
		const float level = gain * calcOnePole(&fader, faderVolume);
		peak |= abs(buf[i]);
		buf[i] = __SSAT((int32_t)(level * buf[i]), 16);
		if(right)
		{
			peak |= abs(right[i]);
			right[i] = __SSAT((int32_t)(level * right[i]), 16);
		}
	}
	v->FaderVolumeFilter.b = fader.b;
	if(v->distortion.shape > 0.f)
	{
		calcDistBlock(&v->distortion, buf, size);
		if(right)
			calcDistBlock(&v->distortion, right, size);
	}
	return peak;
}
//------------------------------------------------------------------------------------
//the rest of the cut off previous hit
static void Shard_addDeclick(float* declick, int16_t* buf, const uint8_t size)
{
	if(*declick == 0.f)
		return;
	float x = *declick;
	for(uint8_t i=0;i<size;i++)
	{
		buf[i] = __SSAT(buf[i] + (int32_t)x, 16);
		x *= SHARD_DECLICK;
	}
	*declick = fabsf(x) < 1.f ? 0.f : x;
}
//------------------------------------------------------------------------------------
//the filter of the right channel: the settings of the voice with a state of its own
static void Shard_rightFilter(ShardVoice* v, ResonantFilter* filter, int16_t* buf, const uint8_t size)
{
	float* const state = v->e.sample.filter;
	filter->s1 = state[0];
	filter->s2 = state[1];
	filter->a = state[2];
	filter->b = state[3];
	SVF_calcBlockZDF(filter,v->filterType,buf,size);
	state[0] = filter->s1;
	state[1] = filter->s2;
	state[2] = filter->a;
	state[3] = filter->b;
}
//------------------------------------------------------------------------------------
uint8_t Shard_calcSyncBlock(ShardVoice* v, int16_t* buf, int16_t* right, const uint8_t size)
{
	const float faderVolume = adc_getFaderVolume(v->slot);
	if(!v->sounding)
	{
		calcOnePole(&v->FaderVolumeFilter, faderVolume);
		memset(buf, 0, size * sizeof(int16_t));
		return 0;
	}

	float out[SHARD_BLOCK_SIZE];
	float outRight[SHARD_BLOCK_SIZE];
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
	case SHARD_STREAM:
		active = sampleSource_render(&v->e.sample, strike, Shard_sampleSpeed(v), out, right ? outRight : NULL);
		break;
	case SHARD_WAVETABLE:
		active = wavetable_render(&v->e.wavetable, strike, v->f0, out);
		break;
	default:
		fmSource_render(&v->e.fm, strike, v->f0, out);
		active = 1;
		break;
	}
	//(a mono file needs no second channel)
	if(v->type != SHARD_STREAM || sampleStream.channels != 2)
		right = NULL;
	if(v->type == SHARD_STREAM)
		Shard_samplePan(v, right != NULL);

	transient_calcBlock(&v->transGen,transBuf,size);
	ResonantFilter rightFilter;
	if(right)
	{
		rightFilter = v->filter;
		Shard_mixTransient(outRight, transBuf, right, size);
		Shard_rightFilter(v, &rightFilter, right, size);
	}
	active |= Shard_mixTransient(out, transBuf, buf, size);
	if(v->type == SHARD_VA && v->e.va.env > 0.f)
		Shard_vaFilter(v,buf);
	else
		SVF_calcBlockZDF(&v->filter,v->filterType,buf,size);

	//the amp envelope advances once per block: ramp the level over the block
	v->combinedVolume = v->vol * v->egValueOscVol * (v->volumeMod ? v->velo : 1.f);
	const float gain = v->freshHit ? v->combinedVolume : v->lastVolume;
	const float step = (v->combinedVolume - gain) / size;
	v->freshHit = 0;
	const int32_t peak = v->type == SHARD_STREAM || v->type == SHARD_WAVETABLE ? Shard_calcSampleLevel(v, buf, right, gain, step, faderVolume, size) :
			Shard_calcLevel(v, buf, gain, step, faderVolume, size);
	v->lastVolume = v->combinedVolume;

	Shard_addDeclick(&v->declick, buf, size);
	v->lastOut = buf[size-1];
	if(right)
	{
		Shard_addDeclick(&v->e.sample.declick, right, size);
		v->e.sample.lastOut = right[size-1];
	}

	//envelope closed, or the source has ended and the filter has rung out
	const uint8_t closed = v->egValueOscVol <= 0.f && (v->oscVolEg.state == EG_D || v->oscVolEg.state == EG_STOPPED);
	if(v->declick == 0.f && (closed || (!active && peak <= 1)))
		Shard_rest(v);
	return right != NULL;
}
