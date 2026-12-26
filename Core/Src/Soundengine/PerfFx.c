/*
 * PerfFx.c
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */

#include "Soundengine/PerfFx.h"
#include "Soundengine/config.h"
#include "Soundengine/globals.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/Sequencer/sequencer.h"
#include <math.h>
#include <string.h>

#define SWEEP_BARS			2.f
//the high-pass in the echoes: at once at the first cutoff, so that no bass gets in, one bar later at the second
#define DUB_HP_START		200.f	//Hz
#define DUB_HP_END			800.f
#define DUB_HP_OFF			20.f
#define DUB_SMOOTHING		0.1f	//of the feedback, per block
#define DUB_HP_FALL			0.974f	//per block after the release: 800 to 20 Hz in 0.2 s
#define DUB_HP_RISE			1.1f	//pressed again meanwhile
#define DUB_DRIVE			2.5f	//gain in the loop after a bar: noise after about two (1.5: later, and it ends in a whistle)
#define DUB_REVERB			0.7f	//send to the reverb after a bar
#define DUB_CALM_BLOCKS		1380.f	//2 s after the release
#define DUB_CALM_FEEDBACK	0.5f
//short: full level for 20 ms, -40 dB at 60 ms
#define SHORT_HOLD			14
#define SHORT_DECAY			0.848f
#define SHORT_SILENT		0.001f
#define SHORT_ATTACK		32		//samples: fade in when the voice was faded out, no click

volatile uint8_t perfFx_held;
volatile uint8_t perfFx_loop = PERF_NONE;
static volatile uint8_t perfFx_filter = PERF_NONE;

static uint8_t perfFx_sweeping = PERF_NONE;		//the filter perfFx_sweepPos belongs to
static float perfFx_sweepPos;
static float perfFx_feedback;
static float perfFx_highPass;	//Hz, 0 = off
static float perfFx_build;		//0..1 over the first bar
static float perfFx_calm;		//1 while held, then down to 0

static struct
{
	float reduction;		//1 - gain
	uint8_t age;			//blocks since the hit
	uint8_t triggered;
} perfFx_voice[NUM_VOICE_SLOTS];

static const char* const perfFx_names[NUM_PERF_EFFECTS] =
{
	"Loop 4", "Loop 8", "Loop 16", "Loop 32", "Low-pass", "High-pass", "Dub", "Short"
};
//----------------------------------------------------------------------
const char* perfFx_name(const uint8_t effect)
{
	return effect < NUM_PERF_EFFECTS ? perfFx_names[effect] : "";
}
//----------------------------------------------------------------------
//the held effect of a group (the shortest loop), PERF_NONE if there is none
static uint8_t perfFx_heldOf(const uint8_t first, const uint8_t last)
{
	for(uint8_t i=last+1;i>first;i--)
	{
		if(perfFx_isHeld(i-1))
			return i-1;
	}
	return PERF_NONE;
}
//----------------------------------------------------------------------
void perfFx_press(const uint8_t effect)
{
	if(effect >= NUM_PERF_EFFECTS)
		return;
	perfFx_held |= (uint8_t)(1 << effect);
	if(effect <= PERF_LOOP_32)
		perfFx_loop = effect;
	else if(effect <= PERF_HIGHPASS)
		perfFx_filter = effect;
}
//----------------------------------------------------------------------
void perfFx_release(const uint8_t effect)
{
	if(effect >= NUM_PERF_EFFECTS)
		return;
	perfFx_held &= (uint8_t)~(1 << effect);
	if(effect == perfFx_loop)
		perfFx_loop = perfFx_heldOf(PERF_LOOP_4, PERF_LOOP_32);
	else if(effect == perfFx_filter)
		perfFx_filter = perfFx_heldOf(PERF_LOWPASS, PERF_HIGHPASS);
}
//----------------------------------------------------------------------
void perfFx_tick(void)
{
	const uint16_t bpm = seq_getBpm();
	//bars per block
	const float bars = (OUTPUT_DMA_SIZE / (REAL_FS * 240.f)) * (bpm ? bpm : 120);

	const uint8_t filter = perfFx_filter;
	if(filter != perfFx_sweeping)
	{
		perfFx_sweeping = filter;
		perfFx_sweepPos = 0.f;
	}
	else if(filter != PERF_NONE)
	{
		perfFx_sweepPos += bars / SWEEP_BARS;
		if(perfFx_sweepPos > 1.f) perfFx_sweepPos = 1.f;
	}

	if(perfFx_isHeld(PERF_DUB))
	{
		perfFx_feedback += (1.f - perfFx_feedback) * DUB_SMOOTHING;
		if(perfFx_feedback > 0.999f) perfFx_feedback = 1.f;
		if(perfFx_highPass == 0.f)
			perfFx_highPass = DUB_HP_START;
		else if(perfFx_highPass < DUB_HP_START)
			perfFx_highPass *= DUB_HP_RISE;
		else
			perfFx_highPass *= powf(DUB_HP_END / DUB_HP_START, bars);
		if(perfFx_highPass > DUB_HP_END) perfFx_highPass = DUB_HP_END;
		perfFx_build += bars;
		if(perfFx_build > 1.f) perfFx_build = 1.f;
		if(perfFx_calm < perfFx_feedback) perfFx_calm = perfFx_feedback;
	}
	else if(perfFx_feedback != 0.f || perfFx_highPass != 0.f || perfFx_calm != 0.f)
	{
		perfFx_build = 0.f;
		perfFx_calm = perfFx_calm > 1.f / DUB_CALM_BLOCKS ? perfFx_calm - 1.f / DUB_CALM_BLOCKS : 0.f;
		perfFx_feedback -= perfFx_feedback * DUB_SMOOTHING;
		if(perfFx_feedback < 0.001f) perfFx_feedback = 0.f;
		perfFx_highPass *= DUB_HP_FALL;
		if(perfFx_highPass < DUB_HP_OFF) perfFx_highPass = 0.f;
	}
}
//----------------------------------------------------------------------
int8_t perfFx_sweep(float* position)
{
	*position = perfFx_sweepPos;
	return perfFx_sweeping == PERF_LOWPASS ? -1 : perfFx_sweeping == PERF_HIGHPASS ? 1 : 0;
}
//----------------------------------------------------------------------
float perfFx_dubFeedback(void)
{
	return perfFx_feedback;
}
//----------------------------------------------------------------------
float perfFx_dubFeedbackLimit(void)
{
	//back to the kit's in the last quarter
	return perfFx_calm > 0.25f ? DUB_CALM_FEEDBACK : 1.f - perfFx_calm * 4.f * (1.f - DUB_CALM_FEEDBACK);
}
//----------------------------------------------------------------------
float perfFx_dubDrive(void)
{
	return 1.f + (DUB_DRIVE - 1.f) * perfFx_build;
}
//----------------------------------------------------------------------
float perfFx_dubReverbSend(void)
{
	return DUB_REVERB * perfFx_build;
}
//----------------------------------------------------------------------
float perfFx_dubCutoff(void)
{
	return perfFx_highPass;
}
//----------------------------------------------------------------------
float perfFx_dubHighPass(void)
{
	//tan(x) = x this far down
	return (3.14159265f / REAL_FS) * perfFx_highPass;
}
//----------------------------------------------------------------------
void perfFx_trigger(const uint8_t slot)
{
	perfFx_voice[slot].triggered = 1;
}
//----------------------------------------------------------------------
//the gain moves from "from" by step over the first num samples
static void perfFx_ramp(int16_t* buf, const uint32_t num, const float from, const float step)
{
	for(uint32_t i=0;i<num;i++)
		buf[i] = (int16_t)(buf[i] * (from + step * i));
}
//----------------------------------------------------------------------
//right: the second channel of a stereo voice, else NULL
void perfFx_shorten(const uint8_t slot, int16_t* buf, int16_t* right)
{
	const float before = 1.f - perfFx_voice[slot].reduction;
	if(perfFx_voice[slot].triggered)
	{
		perfFx_voice[slot].triggered = 0;
		perfFx_voice[slot].age = 0;
		perfFx_voice[slot].reduction = 0.f;
		if(before != 1.f)
		{
			const float attack = (1.f - before) * (1.f / SHORT_ATTACK);
			perfFx_ramp(buf, SHORT_ATTACK, before, attack);
			if(right)
				perfFx_ramp(right, SHORT_ATTACK, before, attack);
		}
		return;
	}
	if(perfFx_voice[slot].age < 0xff)
		perfFx_voice[slot].age++;
	//a fade that has begun goes on after the button is released: the next hit is the first long one
	if(before == 1.f && !(perfFx_isHeld(PERF_SHORT) && perfFx_voice[slot].age >= SHORT_HOLD))
		return;
	if(before <= 0.f)
	{
		memset(buf, 0, OUTPUT_DMA_SIZE * sizeof(int16_t));
		if(right)
			memset(right, 0, OUTPUT_DMA_SIZE * sizeof(int16_t));
		return;
	}
	float after = before * SHORT_DECAY;
	if(after < SHORT_SILENT) after = 0.f;
	perfFx_voice[slot].reduction = 1.f - after;
	const float step = (after - before) * (1.f / OUTPUT_DMA_SIZE);
	perfFx_ramp(buf, OUTPUT_DMA_SIZE, before, step);
	if(right)
		perfFx_ramp(right, OUTPUT_DMA_SIZE, before, step);
}
