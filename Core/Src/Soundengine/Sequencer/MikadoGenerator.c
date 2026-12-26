/*
 * MikadoGenerator.c
 *
 * Copyright (C) 2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * See MikadoGenerator.h
 */

#include "Soundengine/Sequencer/MikadoGenerator.h"
#include "Soundengine/Sequencer/sequencer.h"
#include "Soundengine/DSPAudio/random.h"
#include "Soundengine/DSPAudio/Scale.h"
#include "Soundengine/DSPAudio/MasterFx.h"
#include <math.h>

extern volatile uint32_t systick_ticks;

#define MIKADO_PAUSE		4000	//0.25 ms: a value that rested this long throws again

//how likely a note is, compared to the others
#define MIKADO_ROOT		6.f
#define MIKADO_FIFTH		5.f
#define MIKADO_OTHER		2.f
#define MIKADO_FIRST_ROOT	4.f		//the root on the first beat of a bar: this much more likely

typedef struct
{
	uint32_t seed;
	uint32_t lastMove;
	uint8_t value;
	uint8_t busy;			//mikado_process still writes it, from nextStep on
	uint8_t nextStep;
}MikadoKnob;

static struct
{
	MikadoKnob density;
	MikadoKnob range;
	uint8_t isOpen;
	uint8_t track;
	uint8_t pattern;
	//the track before the throw, each part is stored when its value leaves "off"
	uint8_t notes[NUM_STEPS];
	uint16_t steps[NUM_BARS];
}mikado;

//---------------------------------------------------
//the same random value for the same throw, step and item
static uint32_t mikado_random(const uint32_t seed, const uint8_t step, const uint8_t item)
{
	uint32_t h = seed ^ (((uint32_t)step << 8 | item) * 0x9E3779B1u);
	h = (h ^ h >> 16) * 0x85EBCA6Bu;
	h = (h ^ h >> 13) * 0xC2B2AE35u;
	return h ^ h >> 16;
}
//---------------------------------------------------
static uint8_t mikado_trackLength(void)
{
	const uint8_t length = seq_getTrackLength(mikado.track);
	return length == 0 ? 16 : length > NUM_STEPS ? NUM_STEPS : length;
}
//---------------------------------------------------
static uint8_t mikado_stepsPerBeat(void)
{
	static const uint8_t steps[NUM_TRACK_SPEEDS] = { 1, 2, 3, 4, 6, 8, 16 };
	return steps[seq_getTrackSpeed(mikado.track)];
}
//---------------------------------------------------
//head start of a step against the random part (0-255) of its priority: the beats come first
static uint8_t mikado_accent(const uint8_t step, const uint8_t perBeat)
{
	if(step % (4*perBeat) == 0)
		return 200;
	if(step % perBeat == 0)
		return 140;
	if(perBeat % 2 == 0 && step % (perBeat/2) == 0)
		return 85;
	return perBeat % 4 != 0 || step % (perBeat/4) == 0 ? 35 : 0;
}
//---------------------------------------------------
static uint16_t mikado_priority(const uint8_t step, const uint8_t perBeat)
{
	return (uint16_t)(mikado_accent(step, perBeat) + (mikado_random(mikado.density.seed, step, 0) & 0xFF));
}
//---------------------------------------------------
static void mikado_writeStep(const uint8_t step, const uint8_t length)
{
	const uint8_t perBeat = mikado_stepsPerBeat();
	const uint8_t wanted = (uint8_t)((mikado.density.value * length + 50) / 100);
	//its place among all steps
	const uint16_t priority = mikado_priority(step, perBeat);
	uint8_t before = 0;
	for(uint8_t i=0;i<length;i++)
	{
		const uint16_t other = mikado_priority(i, perBeat);
		before += other > priority || (other == priority && i < step);
	}
	seq_setMainStep(mikado.pattern, mikado.track, step, before < (wanted ? wanted : 1));
}
//---------------------------------------------------
//Steps that are off get a note too: they may be switched on later.
//A weighted draw where every note has its own random number: a wider range only adds notes to the draw, so most steps
//keep theirs
static void mikado_writeNote(const uint8_t step)
{
	//e^(-semitones/12)
	static const float falloff[MIKADO_MAX_RANGE + 1] =
	{
		1.f, .9200f, .8465f, .7788f, .7165f, .6592f, .6065f, .5580f, .5134f, .4724f, .4346f, .3998f, .3679f,
		.3385f, .3114f, .2865f, .2636f, .2425f, .2231f, .2053f, .1889f, .1738f, .1599f, .1471f, .1353f
	};
	//the root next to what the track plays with the default note
	const int16_t tuning = seq_playedPitch(mikado.track, SEQ_DEFAULT_NOTE);
	int16_t root = (int16_t)(tuning + 6 - (tuning + 6 + 120 - masterFx_value[MFX_SCALE_ROOT] % 12) % 12);
	root += root > 127 ? -12 : root < 0 ? 12 : 0;

	const int8_t range = (int8_t)mikado.range.value;
	const uint8_t isDownbeat = step % (4*mikado_stepsPerBeat()) == 0;
	float best = 0.f;
	int8_t bestD = 0;
	uint8_t found = 0;
	for(int8_t d=-range;d<=range;d++)
	{
		const int16_t pitch = root + d;
		const int16_t note = pitch - tuning + SEQ_DEFAULT_NOTE;
		const uint8_t interval = (uint8_t)((d + 120) % 12);
		if(pitch < 0 || pitch > 127 || note < 0 || note > 127 || !scale_hasInterval(interval))
			continue;
		float weight = (interval == 0 ? MIKADO_ROOT : interval == 7 ? MIKADO_FIFTH : MIKADO_OTHER) * falloff[d < 0 ? -d : d];
		if(d == 0 && isDownbeat)
			weight *= MIKADO_FIRST_ROOT;
		const float u = ((mikado_random(mikado.range.seed, step, (uint8_t)(d + MIKADO_MAX_RANGE)) >> 8) + 1) * (1.f / 16777217.f);
		const float key = logf(u) / weight;	//(the highest wins, with a chance of its weight)
		if(!found || key > best)
		{
			best = key;
			bestD = d;
			found = 1;
		}
	}
	if(found)
		seq_patternSet.seq_subStepPattern[mikado.pattern][mikado.track][step].note = (uint8_t)(root + bestD - tuning + SEQ_DEFAULT_NOTE);
}
//---------------------------------------------------
uint8_t mikado_process(void)
{
	const uint8_t length = mikado.density.busy || mikado.range.busy ? mikado_trackLength() : 0;
	if(mikado.density.busy)
	{
		if(mikado.density.nextStep < length)
			mikado_writeStep(mikado.density.nextStep++, length);
		if(mikado.density.nextStep < length)
			return 0;
		mikado.density.busy = 0;
		return 1;
	}
	if(mikado.range.busy)
	{
		if(mikado.range.nextStep < length)
			mikado_writeNote(mikado.range.nextStep++);
		if(mikado.range.nextStep >= length)
			mikado.range.busy = 0;
	}
	return 0;
}
//---------------------------------------------------
//returns 1 if the value leaves "off"
static uint8_t mikado_move(MikadoKnob* knob, const uint8_t value)
{
	const uint8_t wasOff = knob->value == 0;
	const uint32_t now = systick_ticks;
	if(wasOff || now - knob->lastMove > MIKADO_PAUSE)
		knob->seed = GetRngValue();
	knob->lastMove = now;
	knob->value = value;
	knob->nextStep = 0;
	knob->busy = 1;
	return wasOff;
}
//---------------------------------------------------
void mikado_open(const uint8_t trackNr, const uint8_t patternNr)
{
	if(mikado.isOpen && mikado.track == trackNr && mikado.pattern == patternNr)
		return;
	mikado.track = trackNr;
	mikado.pattern = patternNr;
	mikado.density.value = mikado.range.value = 0;
	mikado.density.busy = mikado.range.busy = 0;
	mikado.isOpen = 1;
}
//---------------------------------------------------
void mikado_close(void)
{
	mikado.isOpen = 0;
	mikado.density.value = mikado.range.value = 0;
	mikado.density.busy = mikado.range.busy = 0;
}
//---------------------------------------------------
uint8_t mikado_getDensity(void)
{
	return mikado.density.value;
}
//---------------------------------------------------
uint8_t mikado_getRange(void)
{
	return mikado.range.value;
}
//---------------------------------------------------
void mikado_setDensity(const uint8_t density)
{
	if(!mikado.isOpen || (density == 0 && mikado.density.value == 0))
		return;
	if(density == 0)
	{
		mikado.density.value = mikado.density.busy = 0;
		for(uint8_t bar=0;bar<NUM_BARS;bar++)
			seq_patternSet.seq_mainSteps[bar][mikado.pattern][mikado.track] = mikado.steps[bar];
		return;
	}
	if(mikado_move(&mikado.density, density))
	{
		for(uint8_t bar=0;bar<NUM_BARS;bar++)
			mikado.steps[bar] = seq_patternSet.seq_mainSteps[bar][mikado.pattern][mikado.track];
	}
}
//---------------------------------------------------
void mikado_setRange(const uint8_t range)
{
	if(!mikado.isOpen || (range == 0 && mikado.range.value == 0))
		return;
	Step* const steps = seq_patternSet.seq_subStepPattern[mikado.pattern][mikado.track];
	if(range == 0)
	{
		mikado.range.value = mikado.range.busy = 0;
		for(uint8_t s=0;s<NUM_STEPS;s++)
			steps[s].note = mikado.notes[s];
		return;
	}
	if(mikado_move(&mikado.range, range))
	{
		for(uint8_t s=0;s<NUM_STEPS;s++)
			mikado.notes[s] = steps[s].note;
	}
}
