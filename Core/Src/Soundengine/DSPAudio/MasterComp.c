/*
 * MasterComp.c
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 */
#include "Soundengine/DSPAudio/MasterComp.h"
#include "Soundengine/DSPAudio/MasterFx.h"
#include "Soundengine/config.h"
#include <math.h>
#include <string.h>

//the gain is computed every 16 samples (0.36 ms) and interpolated in between
#define STEP_FRAMES		16
#define NUM_STEPS		(OUTPUT_DMA_SIZE / STEP_FRAMES)
//decay of the peak detector: bridges the half waves of a low kick drum
#define DETECTOR_MS		15.f
//gain reduction in dB below which the compressor counts as open
#define GR_OFF			0.01f
#define DB_TO_LOG		0.11512925f		//ln(10)/20

static struct
{
	uint8_t active;
	uint8_t attackKnob, releaseKnob;	//knob positions the coefficients belong to
	float attack, release;
	float peak;							//detector, 1 = full scale
	float reduction;					//dB, >= 0
	float gain;							//at the end of the last block
} comp = { 0, 0xFF, 0xFF, 0.f, 0.f, 0.f, 0.f, 1.f };

static float gains[OUTPUT_DMA_SIZE];
static int32_t dry[2][OUTPUT_DMA_SIZE*2];

static float stepCoef(float ms)
{
	return 1.f - expf(-1000.f * STEP_FRAMES / (ms * REAL_FS));
}
//----------------------------------------------------------------------
void masterComp_key(const int16_t* key, const int32_t* mix, const int32_t* mix2)
{
	const uint8_t level = masterFx_value[MFX_DUCK_LEVEL];
	if(level == 0 && comp.reduction < GR_OFF)
	{
		comp.active = 0;
		comp.peak = 0.f;
		comp.reduction = 0.f;
		comp.gain = 1.f;
		return;
	}
	comp.active = 1;

	const uint8_t attackKnob = masterFx_value[MFX_COMP_ATTACK];
	const uint8_t releaseKnob = masterFx_value[MFX_COMP_RELEASE];
	if(attackKnob != comp.attackKnob)
	{
		comp.attackKnob = attackKnob;
		comp.attack = stepCoef(masterFx_unit(MFX_COMP_ATTACK, attackKnob));
	}
	if(releaseKnob != comp.releaseKnob)
	{
		comp.releaseKnob = releaseKnob;
		comp.release = stepCoef(masterFx_unit(MFX_COMP_RELEASE, releaseKnob));
	}
	const float maxReduction = masterFx_unit(MFX_DUCK_LEVEL, level);
	const float threshold = masterFx_unit(MFX_COMP_THRESH, masterFx_value[MFX_COMP_THRESH]);
	const float slope = masterFx_unit(MFX_COMP_AMOUNT, masterFx_value[MFX_COMP_AMOUNT]);
	const float detectorDecay = 1.f - 1000.f * STEP_FRAMES / (DETECTOR_MS * REAL_FS);

	float gain = comp.gain;
	for(uint32_t step=0;step<NUM_STEPS;step++)
	{
		int32_t max = 0;
		for(uint32_t i=0;i<STEP_FRAMES;i++)
		{
			const int32_t k = key[i] < 0 ? -key[i] : key[i];
			if(k > max) max = k;
		}
		key += STEP_FRAMES;
		const float in = max * (1.f / 32768.f);
		comp.peak *= detectorDecay;
		if(in > comp.peak) comp.peak = in;

		float target = 0.f;
		if(comp.peak > 1.e-4f)
		{
			target = (logf(comp.peak) * (1.f / DB_TO_LOG) - threshold) * slope;
			if(target < 0.f) target = 0.f;
			if(target > maxReduction) target = maxReduction;
		}
		comp.reduction += (target - comp.reduction) * (target > comp.reduction ? comp.attack : comp.release);

		const float end = expf(-DB_TO_LOG * comp.reduction);
		const float inc = (end - gain) * (1.f / STEP_FRAMES);
		for(uint32_t i=0;i<STEP_FRAMES;i++)
		{
			gain += inc;
			gains[step*STEP_FRAMES + i] = gain;
		}
		gain = end;
	}
	comp.gain = gain;

	memcpy(dry[0], mix, sizeof(dry[0]));
	memcpy(dry[1], mix2, sizeof(dry[1]));
}
//----------------------------------------------------------------------
static void duck(int32_t* mix, const int32_t* keep)
{
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		const float g = gains[i];
		mix[2*i]   = keep[2*i]   + (int32_t)((float)(mix[2*i]   - keep[2*i])   * g);
		mix[2*i+1] = keep[2*i+1] + (int32_t)((float)(mix[2*i+1] - keep[2*i+1]) * g);
	}
}
const float* masterComp_process(int32_t* mix, int32_t* mix2)
{
	if(!comp.active)
		return NULL;
	duck(mix, dry[0]);
	duck(mix2, dry[1]);
	return gains;
}
