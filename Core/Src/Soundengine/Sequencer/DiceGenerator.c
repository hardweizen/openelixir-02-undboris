/*
 * DiceGenerator.c
 *
 * Copyright (C) 2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * See DiceGenerator.h
 */

#include "Soundengine/Sequencer/DiceGenerator.h"
#include "Soundengine/Sequencer/sequencer.h"
#include "Soundengine/DSPAudio/random.h"
#include "Soundengine/DSPAudio/Scale.h"
#include "Soundengine/DSPAudio/MasterFx.h"
#include <math.h>

extern volatile uint32_t systick_ticks;

#define DICE_PAUSE		4000	//0.25 ms: a value that rested this long rolls again

//how likely a note is, compared to the others
#define DICE_ROOT		10.f
#define DICE_FIFTH		5.f
#define DICE_OTHER		2.f
#define DICE_FALLOFF	12.f	//semitones from the root until it is only 1/e as likely
#define DICE_FIRST_ROOT	4.f		//the root on the first beat of a bar: this much more likely

typedef struct
{
	uint32_t seed;
	uint32_t lastMove;
	uint8_t value;
}DiceKnob;

static struct
{
	DiceKnob density;
	DiceKnob range;
	uint8_t isOpen;
	uint8_t track;
	uint8_t pattern;
	//the track before the dice, each part is stored when its value leaves "off"
	uint8_t notes[NUM_STEPS];
	uint16_t steps[NUM_BARS];
}dice;

//---------------------------------------------------
//the same random value for the same roll, step and item
static uint32_t dice_random(const uint32_t seed, const uint8_t step, const uint8_t item)
{
	uint32_t h = seed ^ (((uint32_t)step << 8 | item) * 0x9E3779B1u);
	h = (h ^ h >> 16) * 0x85EBCA6Bu;
	h = (h ^ h >> 13) * 0xC2B2AE35u;
	return h ^ h >> 16;
}
//---------------------------------------------------
static uint8_t dice_trackLength(void)
{
	const uint8_t length = seq_getTrackLength(dice.track);
	return length == 0 ? 16 : length > NUM_STEPS ? NUM_STEPS : length;
}
//---------------------------------------------------
static uint8_t dice_stepsPerBeat(void)
{
	static const uint8_t steps[NUM_TRACK_SPEEDS] = { 1, 2, 3, 4, 6, 8, 16 };
	return steps[seq_getTrackSpeed(dice.track)];
}
//---------------------------------------------------
//head start of a step against the random part (0-255) of its priority: the beats come first
static uint8_t dice_accent(const uint8_t step, const uint8_t perBeat)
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
static void dice_writeSteps(void)
{
	const uint8_t length = dice_trackLength();
	const uint8_t perBeat = dice_stepsPerBeat();
	uint16_t priority[NUM_STEPS];
	for(uint8_t s=0;s<length;s++)
		priority[s] = (uint16_t)(dice_accent(s, perBeat) + (dice_random(dice.density.seed, s, 0) & 0xFF));

	const uint8_t wanted = (uint8_t)((dice.density.value * length + 50) / 100);
	uint16_t steps[NUM_BARS];
	for(uint8_t bar=0;bar<NUM_BARS;bar++)
		steps[bar] = seq_patternSet.seq_mainSteps[bar][dice.pattern][dice.track];
	for(uint8_t s=0;s<length;s++)
	{
		//its place among all steps
		uint8_t before = 0;
		for(uint8_t i=0;i<length;i++)
			before += priority[i] > priority[s] || (priority[i] == priority[s] && i < s);
		const uint16_t bit = (uint16_t)(1u << (s & 15));
		if(before < (wanted ? wanted : 1))
			steps[s >> 4] |= bit;
		else
			steps[s >> 4] &= (uint16_t)~bit;
	}
	for(uint8_t bar=0;bar<NUM_BARS;bar++)
		seq_patternSet.seq_mainSteps[bar][dice.pattern][dice.track] = steps[bar];
}
//---------------------------------------------------
//All steps get a note, also those that are off: they may be switched on later.
//A weighted draw where every note has its own random number: a wider range only adds notes to the draw, so most steps
//keep theirs
static void dice_writeNotes(void)
{
	//the root next to what the track plays with the default note
	const int16_t tuning = seq_playedPitch(dice.track, SEQ_DEFAULT_NOTE);
	int16_t root = (int16_t)(tuning + 6 - (tuning + 6 + 120 - masterFx_value[MFX_SCALE_ROOT] % 12) % 12);
	root += root > 127 ? -12 : root < 0 ? 12 : 0;

	const int8_t range = (int8_t)dice.range.value;
	float weight[2*DICE_MAX_RANGE + 1];
	for(int8_t d=-range;d<=range;d++)
	{
		const int16_t pitch = root + d;
		const int16_t note = pitch - tuning + SEQ_DEFAULT_NOTE;
		const uint8_t interval = (uint8_t)((d + 120) % 12);
		float w = 0.f;
		if(pitch >= 0 && pitch <= 127 && note >= 0 && note <= 127 && scale_quantize(pitch) == pitch)
			w = (interval == 0 ? DICE_ROOT : interval == 7 ? DICE_FIFTH : DICE_OTHER) * expf(-fabsf(d) / DICE_FALLOFF);
		weight[d + range] = w;
	}

	const uint8_t length = dice_trackLength();
	const uint8_t perBeat = dice_stepsPerBeat();
	for(uint8_t s=0;s<length;s++)
	{
		float best = 0.f;
		int8_t bestD = 0;
		uint8_t found = 0;
		for(int8_t d=-range;d<=range;d++)
		{
			float w = weight[d + range];
			if(w == 0.f)
				continue;
			if(d == 0 && s % (4*perBeat) == 0)
				w *= DICE_FIRST_ROOT;
			const float u = ((dice_random(dice.range.seed, s, (uint8_t)(d + DICE_MAX_RANGE)) >> 8) + 1) * (1.f / 16777217.f);
			const float key = logf(u) / w;	//(the highest wins, with a chance of w)
			if(!found || key > best)
			{
				best = key;
				bestD = d;
				found = 1;
			}
		}
		if(found)
			seq_patternSet.seq_subStepPattern[dice.pattern][dice.track][s].note = (uint8_t)(root + bestD - tuning + SEQ_DEFAULT_NOTE);
	}
}
//---------------------------------------------------
//returns 1 if the value leaves "off"
static uint8_t dice_move(DiceKnob* knob, const uint8_t value)
{
	const uint8_t wasOff = knob->value == 0;
	const uint32_t now = systick_ticks;
	if(wasOff || now - knob->lastMove > DICE_PAUSE)
		knob->seed = GetRngValue();
	knob->lastMove = now;
	knob->value = value;
	return wasOff;
}
//---------------------------------------------------
void dice_open(const uint8_t trackNr, const uint8_t patternNr)
{
	if(dice.isOpen && dice.track == trackNr && dice.pattern == patternNr)
		return;
	dice.track = trackNr;
	dice.pattern = patternNr;
	dice.density.value = dice.range.value = 0;
	dice.isOpen = 1;
}
//---------------------------------------------------
void dice_close(void)
{
	dice.isOpen = 0;
	dice.density.value = dice.range.value = 0;
}
//---------------------------------------------------
uint8_t dice_getDensity(void)
{
	return dice.density.value;
}
//---------------------------------------------------
uint8_t dice_getRange(void)
{
	return dice.range.value;
}
//---------------------------------------------------
void dice_setDensity(const uint8_t density)
{
	if(!dice.isOpen || (density == 0 && dice.density.value == 0))
		return;
	if(density == 0)
	{
		dice.density.value = 0;
		for(uint8_t bar=0;bar<NUM_BARS;bar++)
			seq_patternSet.seq_mainSteps[bar][dice.pattern][dice.track] = dice.steps[bar];
		return;
	}
	if(dice_move(&dice.density, density))
	{
		for(uint8_t bar=0;bar<NUM_BARS;bar++)
			dice.steps[bar] = seq_patternSet.seq_mainSteps[bar][dice.pattern][dice.track];
	}
	dice_writeSteps();
}
//---------------------------------------------------
void dice_setRange(const uint8_t range)
{
	if(!dice.isOpen || (range == 0 && dice.range.value == 0))
		return;
	Step* const steps = seq_patternSet.seq_subStepPattern[dice.pattern][dice.track];
	if(range == 0)
	{
		dice.range.value = 0;
		for(uint8_t s=0;s<NUM_STEPS;s++)
			steps[s].note = dice.notes[s];
		return;
	}
	if(dice_move(&dice.range, range))
	{
		for(uint8_t s=0;s<NUM_STEPS;s++)
			dice.notes[s] = steps[s].note;
	}
	dice_writeNotes();
}
