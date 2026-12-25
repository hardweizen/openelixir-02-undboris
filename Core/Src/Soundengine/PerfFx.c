/*
 * PerfFx.c
 *
 * Copyright (C) 2026 undboris contributors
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
#define DUB_HP_START		20.f	//Hz
#define DUB_HP_END			400.f
#define DUB_SMOOTHING		0.1f	//of the feedback, per block
#define DUB_HP_OFF_BLOCKS	140.f	//the cutoff goes back within 0.2 s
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
static float perfFx_hpPos;
static uint8_t perfFx_hpOn;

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
		perfFx_hpPos += bars;
		if(perfFx_hpPos > 1.f) perfFx_hpPos = 1.f;
		perfFx_hpOn = 1;
	}
	else if(perfFx_hpOn)
	{
		perfFx_feedback -= perfFx_feedback * DUB_SMOOTHING;
		if(perfFx_feedback < 0.001f) perfFx_feedback = 0.f;
		perfFx_hpPos -= 1.f / DUB_HP_OFF_BLOCKS;
		if(perfFx_hpPos <= 0.f)
		{
			perfFx_hpPos = 0.f;
			perfFx_hpOn = perfFx_feedback != 0.f;
		}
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
float perfFx_dubHighPass(void)
{
	if(!perfFx_hpOn)
		return 0.f;
	//tan(x) = x this far down
	return (3.14159265f / REAL_FS) * DUB_HP_START * powf(DUB_HP_END / DUB_HP_START, perfFx_hpPos);
}
//----------------------------------------------------------------------
void perfFx_trigger(const uint8_t slot)
{
	perfFx_voice[slot].triggered = 1;
}
//----------------------------------------------------------------------
void perfFx_shorten(const uint8_t slot, int16_t* buf)
{
	const float before = 1.f - perfFx_voice[slot].reduction;
	if(perfFx_voice[slot].triggered)
	{
		perfFx_voice[slot].triggered = 0;
		perfFx_voice[slot].age = 0;
		perfFx_voice[slot].reduction = 0.f;
		if(before != 1.f)
		{
			for(uint32_t i=0;i<SHORT_ATTACK;i++)
				buf[i] = (int16_t)(buf[i] * (before + (1.f - before) * i * (1.f / SHORT_ATTACK)));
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
		return;
	}
	float after = before * SHORT_DECAY;
	if(after < SHORT_SILENT) after = 0.f;
	perfFx_voice[slot].reduction = 1.f - after;
	const float step = (after - before) * (1.f / OUTPUT_DMA_SIZE);
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
		buf[i] = (int16_t)(buf[i] * (before + step * i));
}
