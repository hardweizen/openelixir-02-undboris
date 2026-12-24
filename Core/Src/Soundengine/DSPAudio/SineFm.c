/*
 * SineFm.c
 *
 * Copyright (C) 2026 MONO2K contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 */
#include "Soundengine/DSPAudio/SineFm.h"
#include "Soundengine/config.h"
#include <math.h>
#include <string.h>

#define N				SINEFM_BLOCK_SIZE
#define CONTROL			16			//samples per envelope step, as in MONO2K
#define TWO_PI			6.2831853f
#define PHASE_ONE		4294967296.f
#define NOISE_SEED		0x21u

//------------------------------------------------------------------------------------
//sin(2 pi phase / 2^32)
static inline float sinefm_sine(const uint32_t phase)
{
	float t = (float)(int32_t)phase * (1.f / PHASE_ONE);
	if(t > 0.25f)
		t = 0.5f - t;
	else if(t < -0.25f)
		t = -0.5f - t;
	const float z = t*t;
	return t * (6.2831853f + z * (-41.3417022f + z * (81.6052493f + z * (-76.7058597f + z * 42.0586939f))));
}
//a phase offset in turns (up to +-100)
static inline uint32_t sinefm_turns(const float x)
{
	return (uint32_t)(int32_t)(x * 16777216.f) << 8;
}
static inline float sinefm_clip(const float x)
{
	return x < -1.f ? -1.f : x > 1.f ? 1.f : x;
}
//triangle folder: goes back at +-1
static inline float sinefm_fold(const float x)
{
	float p = (x + 1.f) * 0.25f;
	p = (p - floorf(p)) * 4.f;
	return (p > 2.f ? 4.f - p : p) - 1.f;
}
static inline float sinefm_gain(const float setting)
{
	return setting * setting * (1.f / (127.f * 127.f));
}
//points of a curve (setting, value)
static float sinefm_curve(const float (*points)[2], const uint8_t num, const float setting)
{
	uint8_t i = 1;
	while(i < num-1 && setting > points[i][0])
		i++;
	const float* a = points[i-1];
	const float* b = points[i];
	return a[1] + (b[1] - a[1]) * (setting - a[0]) / (b[0] - a[0]);
}
//====================================================================================
// Sine
//====================================================================================
float sineSource_sweepTime(const float setting)
{
	return setting < 1.f ? 0.0003f + 0.00077177f * setting : 0.001f * exp2f(setting * 0.1f);
}
//------------------------------------------------------------------------------------
void sineSource_init(SineSource* s)
{
	memset(s, 0, sizeof(*s));
	s->noise = NOISE_SEED;
	s->dirty = 1;
}
//------------------------------------------------------------------------------------
void sineSource_render(SineSource* s, const uint8_t trigger, const float f0, float* out)
{
	if(trigger)
	{
		s->phase = s->subPhase = 0;
		s->sweepEnv = s->clickEnv = 1.f;
	}
	if(s->dirty)
	{
		s->dirty = 0;
		s->sweepCoef = expf(-6.9078f * CONTROL / (sineSource_sweepTime(s->sweepDecay) * REAL_FS));
		s->subGain = sinefm_gain(s->sub);
		s->harmonicGain = sinefm_gain(s->harmonic) * 0.5f;
		s->noiseGain = sinefm_gain(s->noiseLevel) * 0.5f;
	}

	const float foldGain = 1.f + s->fold * (1.f / 16.f);
	const float sub = s->subGain, harmonic = s->harmonicGain;
	uint32_t phase = s->phase, subPhase = s->subPhase, noise = s->noise;
	for(uint32_t block=0;block<N;block+=CONTROL)
	{
		float f = f0;
		if(s->sweepEnv > 0.f)
			f *= exp2f(s->sweep * (24.f / 64.f / 12.f) * s->sweepEnv);
		const uint32_t inc = (uint32_t)(fminf(f, 0.45f) * PHASE_ONE);
		const float noiseGain = s->noiseGain + s->clickEnv * s->click * (1.f / 128.f);
		s->sweepEnv = s->sweepEnv < 1e-5f ? 0.f : s->sweepEnv * s->sweepCoef;
		s->clickEnv = s->clickEnv < 1e-5f ? 0.f : s->clickEnv * 0.79162418f;
		for(uint32_t i=0;i<CONTROL;i++)
		{
			float x = sinefm_sine(phase);
			if(harmonic > 0.f)
				x += sinefm_sine(phase * 2) * harmonic;
			if(foldGain > 1.f)
				x = sinefm_fold(x * foldGain);
			if(sub > 0.f)
				x += sinefm_sine(subPhase) * sub;
			noise ^= noise << 13;
			noise ^= noise >> 17;
			noise ^= noise << 5;
			x += (float)(int32_t)noise * (1.f / 2147483648.f) * noiseGain;
			phase += inc;
			subPhase += inc >> 1;
			*out++ = sinefm_clip(x);
		}
	}
	s->phase = phase;
	s->subPhase = subPhase;
	s->noise = noise;
}
//====================================================================================
// FM
//====================================================================================
static const float fm_ratios[FM_NUM_RATIOS] = { 1/64.f, 1/32.f, 1/16.f, 3/32.f, 1/8.f, 5/32.f, 3/16.f, 1/4.f, 5/16.f,
		3/8.f, 7/16.f, 1/2.f, 5/8.f, 3/4.f, 7/8.f, 1.f, 1.25f, 1.5f, 1.75f, 2.f, 2.5f, 3.f, 3.5f, 4.f };
//modulation index
static const float fm_index[][2] = { {0, 0}, {4, .005f}, {8, .025f}, {12, .047f}, {16, .083f}, {20, .135f}, {24, .199f},
		{28, .27f}, {32, .351f}, {36, .45f}, {40, .547f}, {44, .66f}, {48, .783f}, {52, .92f}, {56, 1.075f}, {60, 1.23f},
		{64, 1.393f}, {72, 2.75f}, {80, 4.207f}, {88, 5.578f}, {96, 6.983f}, {104, 8.394f}, {112, 9.754f}, {120, 11.2f},
		{127, 12.464f} };
//ln of the time constant in s of the decaying depth
static const float fm_logTime[][2] = { {64, 20.723266f}, {68, 5.0106353f}, {72, 3.1780538f}, {76, 1.5789787f},
		{80, .40546511f}, {84, -.46203546f}, {88, -1.2729657f}, {92, -1.89712f}, {96, -2.3859667f}, {100, -2.8473123f},
		{104, -3.2188758f}, {108, -3.5755508f}, {112, -3.9633163f}, {116, -4.2830866f}, {120, -4.5375114f},
		{124, -4.8536315f}, {127, -5.0832060f} };
static const float fm_feedback[][2] = { {0, 0}, {16, .4f}, {32, .85f}, {40, 1.f}, {127, 2.6f} };
#define CURVE(points, setting)	sinefm_curve(points, sizeof(points)/sizeof(points[0]), setting)
//------------------------------------------------------------------------------------
uint8_t fmSource_ratioStep(const float setting)
{
	return (uint8_t)(((uint32_t)setting * FM_NUM_RATIOS + 8) >> 7);
}
float fmSource_depthTime(const float setting)
{
	return expf(CURVE(fm_logTime, setting));
}
float fmSource_toneFreq(const float setting)
{
	return 1370.f * powf(1.61f, (setting - 64.f) * 0.125f);
}
//------------------------------------------------------------------------------------
void fmSource_init(FmSource* s)
{
	memset(s, 0, sizeof(*s));
	s->fine1 = 64.f;
	s->dirty = 1;
}
//------------------------------------------------------------------------------------
void fmSource_render(FmSource* s, const uint8_t trigger, const float f0, float* out)
{
	if(trigger)
	{
		s->phase = 0x80000000u;		//half a cycle on from the modulators
		s->phase1 = s->phase2 = 0;
		s->last1 = s->last2 = 0.f;
		s->lp1[0] = s->lp1[1] = s->lp2[0] = s->lp2[1] = 0.f;
		s->depthEnv = 1.f;
	}
	if(s->dirty)
	{
		s->dirty = 0;
		s->r1 = fm_ratios[fmSource_ratioStep(s->ratio1)] * (0.75f + s->fine1 * (1.f / 256.f));
		s->r2 = fm_ratios[fmSource_ratioStep(s->ratio2)];
		s->k1 = CURVE(fm_index, fminf(s->depth1, 64.f)) * (1.13f / TWO_PI);
		s->k2 = CURVE(fm_index, s->depth2) * (1.13f / TWO_PI);
		s->kf = CURVE(fm_feedback, s->feedback1) * (0.5f / TWO_PI);
		s->depthCoef = s->depth1 < 65.f ? 1.f : expf(-CONTROL / (REAL_FS * fmSource_depthTime(s->depth1)));
		s->lpCoef = 1.f - expf(-TWO_PI / REAL_FS * fmSource_toneFreq(s->tone));
	}

	const uint32_t inc = (uint32_t)(f0 * PHASE_ONE);
	const uint32_t inc1 = (uint32_t)(int64_t)(f0 * s->r1 * PHASE_ONE), inc2 = (uint32_t)(int64_t)(f0 * s->r2 * PHASE_ONE);
	const float lp = s->lpCoef, kf = s->kf, k2 = s->k2;
	const uint8_t decays = s->depth1 >= 65.f;
	uint32_t phase = s->phase, phase1 = s->phase1, phase2 = s->phase2;
	float last1 = s->last1, last2 = s->last2;
	float a0 = s->lp1[0], a1 = s->lp1[1], b0 = s->lp2[0], b1 = s->lp2[1];
	for(uint32_t block=0;block<N;block+=CONTROL)
	{
		float k1 = s->k1;
		if(decays)
		{
			k1 *= s->depthEnv;
			s->depthEnv = s->depthEnv < 1e-5f ? 0.f : s->depthEnv * s->depthCoef;
		}
		for(uint32_t i=0;i<CONTROL;i++)
		{
			const float m1 = sinefm_sine(phase1 + sinefm_turns((last1 + last2) * kf));
			last2 = last1;
			last1 = m1;
			a0 += lp * (m1 - a0);
			a1 += lp * (a0 - a1);
			b0 += lp * (sinefm_sine(phase2) - b0);
			b1 += lp * (b0 - b1);
			*out++ = sinefm_sine(phase + sinefm_turns(a1 * k1 + b1 * k2));
			phase += inc;
			phase1 += inc1;
			phase2 += inc2;
		}
	}
	s->phase = phase;
	s->phase1 = phase1;
	s->phase2 = phase2;
	s->last1 = last1;
	s->last2 = last2;
	s->lp1[0] = a0;
	s->lp1[1] = a1;
	s->lp2[0] = b0;
	s->lp2[1] = b1;
}
