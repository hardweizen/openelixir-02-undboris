/*
 * MasterEq.c
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 */
#include "Soundengine/DSPAudio/MasterEq.h"
#include "Soundengine/DSPAudio/MasterFx.h"
#include "Soundengine/config.h"
#include "stm32f7xx.h"
#include "main.h"
#include <math.h>
#include <string.h>

#define EQ_LOW_HZ		200.f
#define EQ_HIGH_HZ		4000.f
#define EQ_Q			0.707f
//the bands follow the knobs in steps of 16 samples (0.36 ms), too small to be heard: from the center all
//the way down in 80 ms
#define STEP_FRAMES		16
#define NUM_STEPS		(OUTPUT_DMA_SIZE / STEP_FRAMES)
#define EQ_STEP_DB		0.12f
#define EQ_STEP_FREQ	0.03f		//octaves

enum { EQ_LOW, EQ_MID, EQ_HIGH, EQ_BANDS };

//state variable filter with zero delay feedback; output m0*in + m1*band-pass + m2*low-pass
typedef struct
{
	float a1, a2, a3, m0, m1, m2;
} EqCoefs;

static struct
{
	float dB[EQ_BANDS];					//smoothed gains, exactly 0 = band off
	float freq;							//of the mid band, smoothed, log2 of Hz
	EqCoefs coefs[EQ_BANDS];
} eq;
INDTCMZ static float eq_state[EQ_BANDS][4][2];	//4 channels: both stereo outputs

//(one copy: ITCM is small)
IN_ITCM_RAM __attribute__((noinline)) static void eq_filter(float* buf, float* state, const EqCoefs* c)
{
	float ic1 = state[0], ic2 = state[1];
	const float a1 = c->a1, a2 = c->a2, a3 = c->a3, m0 = c->m0, m1 = c->m1, m2 = c->m2;
	for(uint32_t i=0;i<STEP_FRAMES;i++)
	{
		const float v0 = buf[i];
		const float v3 = v0 - ic2;
		const float v1 = a1*ic1 + a2*v3;
		const float v2 = ic2 + a2*ic1 + a3*v3;
		ic1 = 2.f*v1 - ic1;
		ic2 = 2.f*v2 - ic2;
		buf[i] = m0*v0 + m1*v1 + m2*v2;
	}
	state[0] = ic1;
	state[1] = ic2;
}
//----------------------------------------------------------------------
static void eq_calcCoefs(const uint8_t band)
{
	const float freq = band == EQ_LOW ? EQ_LOW_HZ : band == EQ_HIGH ? EQ_HIGH_HZ : exp2f(eq.freq);
	EqCoefs* const c = &eq.coefs[band];
	const float a = powf(10.f, eq.dB[band] / 40.f);
	float g = tanf(3.14159265f * freq / REAL_FS);
	float k = 1.f / EQ_Q;
	switch(band)
	{
	case EQ_LOW:
		g /= sqrtf(a);
		c->m0 = 1.f;
		c->m1 = k * (a - 1.f);
		c->m2 = a*a - 1.f;
		break;
	case EQ_MID:
		k /= a;
		c->m0 = 1.f;
		c->m1 = k * (a*a - 1.f);
		c->m2 = 0.f;
		break;
	default:
		g *= sqrtf(a);
		c->m0 = a*a;
		c->m1 = k * (1.f - a) * a;
		c->m2 = 1.f - a*a;
		break;
	}
	c->a1 = 1.f / (1.f + g*(g + k));
	c->a2 = g * c->a1;
	c->a3 = g * c->a2;
}
static float eq_approach(const float from, const float to, const float step)
{
	return to > from + step ? from + step : to < from - step ? from - step : to;
}
static uint8_t eq_isSilent(const int32_t* x)
{
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE*2;i+=4)
	{
		if(x[i] | x[i+1] | x[i+2] | x[i+3])
			return 0;
	}
	return 1;
}
//an output that nothing is routed to, and nothing rings on
static uint8_t eq_isAsleep(const int32_t* mix, const uint8_t channel)
{
	if(!eq_isSilent(mix))
		return 0;
	for(uint8_t band=0;band<EQ_BANDS;band++)
	{
		for(uint8_t i=0;i<4;i++)
		{
			if(fabsf(eq_state[band][channel + i/2][i%2]) > 0.5f)
				return 0;
		}
	}
	for(uint8_t band=0;band<EQ_BANDS;band++)
		memset(eq_state[band][channel], 0, 2*sizeof(eq_state[band][channel]));
	return 1;
}
//----------------------------------------------------------------------
void masterEq_process(int32_t* mix, int32_t* mix2)
{
	float target[EQ_BANDS];
	uint8_t isOn = 0;
	for(uint8_t band=0;band<EQ_BANDS;band++)
	{
		target[band] = masterFx_unit((uint8_t)(MFX_EQ_LOW + band), masterFx_value[MFX_EQ_LOW + band]);
		if(target[band] != 0.f || eq.dB[band] != 0.f)
			isOn = 1;
	}
	const float freq = log2f(masterFx_unit(MFX_EQ_FREQ, masterFx_value[MFX_EQ_FREQ]));
	if(!isOn)
	{
		eq.freq = freq;
		return;
	}
	int32_t* const out[2] = { eq_isAsleep(mix, 0) ? NULL : mix, eq_isAsleep(mix2, 2) ? NULL : mix2 };

	for(uint32_t step=0;step<NUM_STEPS;step++)
	{
		const uint8_t isNewFreq = eq.freq != freq;
		eq.freq = eq_approach(eq.freq, freq, EQ_STEP_FREQ);
		uint8_t active[EQ_BANDS];
		for(uint8_t band=0;band<EQ_BANDS;band++)
		{
			const float old = eq.dB[band];
			eq.dB[band] = eq_approach(old, target[band], EQ_STEP_DB);
			active[band] = eq.dB[band] != 0.f;
			if(!active[band])
			{
				if(old != 0.f) memset(eq_state[band], 0, sizeof(eq_state[band]));	//for eq_isAsleep
				continue;
			}
			if(old == 0.f)
			{
				//a band that starts: as if the signal had stood still at its present value
				for(uint8_t ch=0;ch<4;ch++)
				{
					eq_state[band][ch][0] = 0.f;
					eq_state[band][ch][1] = out[ch/2] ? (float)out[ch/2][step*STEP_FRAMES*2 + ch%2] : 0.f;
				}
			}
			if(old != eq.dB[band] || (band == EQ_MID && isNewFreq))
				eq_calcCoefs(band);
		}
		for(uint8_t ch=0;ch<4;ch++)
		{
			if(!out[ch/2]) continue;
			int32_t* const x = out[ch/2] + step*STEP_FRAMES*2 + ch%2;
			float buf[STEP_FRAMES];
			for(uint32_t i=0;i<STEP_FRAMES;i++) buf[i] = (float)x[2*i];
			for(uint8_t band=0;band<EQ_BANDS;band++)
			{
				if(active[band]) eq_filter(buf, eq_state[band][ch], &eq.coefs[band]);
			}
			for(uint32_t i=0;i<STEP_FRAMES;i++) x[2*i] = (int32_t)buf[i];
		}
	}
}
