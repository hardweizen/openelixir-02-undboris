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
#include "stm32f7xx.h"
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

//time constant of changes of the make-up gain
#define MAKEUP_MS		10.f

//level detector with the gain reduction that follows it
typedef struct
{
	float peak;							//1 = full scale
	float reduction;					//dB, >= 0
	float gain;							//at the end of the last block
} Follower;
static Follower ducker = { 0.f, 0.f, 1.f };
static Follower comp = { 0.f, 0.f, 1.f };

static struct
{
	uint8_t attackKnob, releaseKnob;	//knob positions the coefficients belong to
	float attack, release;
} coef = { 0xFF, 0xFF, 0.f, 0.f };
static float makeup = 1.f;				//make-up gain, smoothed

float masterComp_gain[OUTPUT_DMA_SIZE];
static MasterCompBus bus;

static float stepCoef(float ms)
{
	return 1.f - expf(-1000.f * STEP_FRAMES / (ms * REAL_FS));
}
static void updateCoefs(void)
{
	const uint8_t attackKnob = masterFx_value[MFX_COMP_ATTACK];
	const uint8_t releaseKnob = masterFx_value[MFX_COMP_RELEASE];
	if(attackKnob != coef.attackKnob)
	{
		coef.attackKnob = attackKnob;
		coef.attack = stepCoef(masterFx_unit(MFX_COMP_ATTACK, attackKnob));
	}
	if(releaseKnob != coef.releaseKnob)
	{
		coef.releaseKnob = releaseKnob;
		coef.release = stepCoef(masterFx_unit(MFX_COMP_RELEASE, releaseKnob));
	}
}
static void rest(Follower* f)
{
	f->peak = 0.f;
	f->reduction = 0.f;
	f->gain = 1.f;
}
//one step with the largest level in it, 1 = full scale
static void follow(Follower* f, const float in, const float threshold, const float slope, const float maxReduction)
{
	f->peak *= 1.f - 1000.f * STEP_FRAMES / (DETECTOR_MS * REAL_FS);
	if(in > f->peak) f->peak = in;

	float target = 0.f;
	if(f->peak > 1.e-4f)
	{
		target = (logf(f->peak) * (1.f / DB_TO_LOG) - threshold) * slope;
		if(target < 0.f) target = 0.f;
		if(target > maxReduction) target = maxReduction;
	}
	f->reduction += (target - f->reduction) * (target > f->reduction ? coef.attack : coef.release);
}
//----------------------------------------------------------------------
MasterCompBus* masterComp_begin(void)
{
	if(masterFx_value[MFX_DUCK_LEVEL] == 0 && ducker.reduction < GR_OFF)
	{
		rest(&ducker);
		return NULL;
	}
	memset(&bus, 0, sizeof(bus));
	return &bus;
}
//----------------------------------------------------------------------
void masterComp_key(const int16_t* key)
{
	updateCoefs();
	const float maxReduction = masterFx_unit(MFX_DUCK_LEVEL, masterFx_value[MFX_DUCK_LEVEL]);
	const uint8_t threshKnob = masterFx_value[MFX_COMP_THRESH];
	const float threshold = threshKnob >= COMP_THRESH_OFF ? DUCK_THRESH_DB : masterFx_unit(MFX_COMP_THRESH, threshKnob);
	const float slope = masterFx_unit(MFX_COMP_AMOUNT, masterFx_value[MFX_COMP_AMOUNT]);
	const float wet = masterFx_unit(MFX_COMP_MIX, masterFx_value[MFX_COMP_MIX]);
	const float scale = expf(DB_TO_LOG * masterFx_unit(MFX_COMP_KEY_GAIN, masterFx_value[MFX_COMP_KEY_GAIN])) * (1.f / 32768.f);

	float gain = ducker.gain;
	for(uint32_t step=0;step<NUM_STEPS;step++)
	{
		int32_t max = 0;
		for(uint32_t i=0;i<STEP_FRAMES;i++)
		{
			const int32_t k = key[i] < 0 ? -key[i] : key[i];
			if(k > max) max = k;
		}
		key += STEP_FRAMES;
		follow(&ducker, max * scale, threshold, slope, maxReduction);

		//parallel compression: the unchanged signal mixed with the compressed one
		const float end = 1.f - wet + wet * expf(-DB_TO_LOG * ducker.reduction);
		const float inc = (end - gain) * (1.f / STEP_FRAMES);
		for(uint32_t i=0;i<STEP_FRAMES;i++)
		{
			gain += inc;
			masterComp_gain[step*STEP_FRAMES + i] = gain;
		}
		gain = end;
	}
	ducker.gain = gain;
}
//----------------------------------------------------------------------
static uint8_t isSilent(const int32_t* x)
{
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE*2;i+=4)
	{
		if(x[i] | x[i+1] | x[i+2] | x[i+3])
			return 0;
	}
	return 1;
}
static void duck(int32_t* mix, const int32_t* key)
{
	//an output that nothing is routed to
	if(isSilent(mix) && isSilent(key))
		return;
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		const float g = masterComp_gain[i];
		mix[2*i]   = key[2*i]   + (int32_t)((float)mix[2*i]   * g);
		mix[2*i+1] = key[2*i+1] + (int32_t)((float)mix[2*i+1] * g);
	}
}
void masterComp_duck(int32_t* mix, int32_t* mix2)
{
	duck(mix, bus.mix);
	duck(mix2, bus.mix2);
}
void masterComp_duckFx(int16_t* fx)
{
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		const float g = masterComp_gain[i];
		fx[2*i]   = (int16_t)__SSAT(bus.fx[2*i]   + (int32_t)((float)fx[2*i]   * g), 16);
		fx[2*i+1] = (int16_t)__SSAT(bus.fx[2*i+1] + (int32_t)((float)fx[2*i+1] * g), 16);
	}
}
//----------------------------------------------------------------------
uint8_t masterComp_process(int32_t* mix, int32_t* mix2, const uint8_t isDucking)
{
	const uint8_t isOff = masterFx_value[MFX_COMP_THRESH] >= COMP_THRESH_OFF;
	const float makeupTarget = expf(DB_TO_LOG * masterFx_unit(MFX_COMP_GAIN, masterFx_value[MFX_COMP_GAIN]));
	if(isOff && comp.reduction < GR_OFF && fabsf(makeupTarget - 1.f) < 0.001f && fabsf(makeup - 1.f) < 0.001f)
	{
		rest(&comp);
		makeup = 1.f;
		return 0;
	}
	updateCoefs();
	const float threshold = masterFx_unit(MFX_COMP_THRESH, masterFx_value[MFX_COMP_THRESH]);
	const float slope = isOff ? 0.f : masterFx_unit(MFX_COMP_AMOUNT, masterFx_value[MFX_COMP_AMOUNT]);
	const float wet = masterFx_unit(MFX_COMP_MIX, masterFx_value[MFX_COMP_MIX]);
	//an output that nothing is routed to
	const uint8_t isUsed = !isSilent(mix), isUsed2 = !isSilent(mix2);

	float gain = comp.gain;
	for(uint32_t step=0;step<NUM_STEPS;step++)
	{
		//largest and smallest sample of both outputs: they get the same gain
		int32_t max = 0, min = 0;
		for(uint32_t i=0;isUsed && i<STEP_FRAMES*2;i++)
		{
			if(mix[i] > max) max = mix[i];
			if(mix[i] < min) min = mix[i];
		}
		for(uint32_t i=0;isUsed2 && i<STEP_FRAMES*2;i++)
		{
			if(mix2[i] > max) max = mix2[i];
			if(mix2[i] < min) min = mix2[i];
		}
		follow(&comp, (max > -min ? max : -min) * (1.f / 32768.f), threshold, slope, 1000.f);
		makeup += (makeupTarget - makeup) * (1000.f * STEP_FRAMES / (MAKEUP_MS * REAL_FS));

		const float end = 1.f - wet + wet * makeup * expf(-DB_TO_LOG * comp.reduction);
		const float inc = (end - gain) * (1.f / STEP_FRAMES);
		float* const total = &masterComp_gain[step*STEP_FRAMES];
		for(uint32_t i=0;i<STEP_FRAMES;i++)
		{
			gain += inc;
			if(isUsed)
			{
				mix[2*i]   = (int32_t)((float)mix[2*i]   * gain);
				mix[2*i+1] = (int32_t)((float)mix[2*i+1] * gain);
			}
			if(isUsed2)
			{
				mix2[2*i]   = (int32_t)((float)mix2[2*i]   * gain);
				mix2[2*i+1] = (int32_t)((float)mix2[2*i+1] * gain);
			}
			total[i] = isDucking ? total[i] * gain : gain;
		}
		gain = end;
		mix += STEP_FRAMES*2;
		mix2 += STEP_FRAMES*2;
	}
	comp.gain = gain;
	return 1;
}
