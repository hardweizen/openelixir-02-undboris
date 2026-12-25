/*
 * Claudia.c
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * Grain scheduler, normalization, diffuser and feedback after Mutable Instruments Clouds
 * (clouds/dsp/granular_processor.cc, granular_sample_player.h, grain.h, fx/diffuser.h):
 *
 * Copyright 2014 Emilie Gillet.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "Soundengine/DSPAudio/FX/Claudia.h"
#include "Soundengine/DSPAudio/FX/FxRamBuffer.h"
#include "Soundengine/DSPAudio/MasterFx.h"
#include "Soundengine/PerfFx.h"
#include "Soundengine/config.h"
#include <math.h>
#include <string.h>

#define BLOCK			(OUTPUT_DMA_SIZE / 2)
#define RATE			(REAL_FS / 2.f)
#define LEN				(FX_BUFFER_SIZE + 1)
#define POS_SHIFT		17					//positions: 15 bits sample, 17 bits fraction, wrap around by themselves
#define MAX_GRAINS		16					//Clouds in mono: 40. More of them are replaced by gain in the feedback
#define CLOUDS_GRAINS	40.f
#define MIN_SIZE		(0.032f * RATE)
#define SIZE_OCTAVES	4.f					//32 - 512 ms
#define FEEDBACK_GAIN	1.4f
#define OUTPUT_GAIN		0.6f				//a tone comes out as loud as it went in, a cloud that holds itself stays below 0 dB
#define SEAM			32					//samples over which old and new recording are joined
#define HISTORY_DOWN	18
#define HISTORY_UP		9
#define KAP				0.625f
_Static_assert(LEN == 1 << (32 - POS_SHIFT), "positions wrap around with the recording");

typedef struct
{
	uint32_t pos, inc;
	float phase, phaseInc;		//0 - 2: up and down
	float slope;				//hard edges
	float smooth;				//0 straight edges, 1 round ones
	float gainL, gainR;
	uint8_t start;				//first sample in the next block
	uint8_t active;
} Grain;

//all passes of the diffuser: the lengths of Clouds at this sample rate
#define DIFFUSERS		4
static const uint16_t claudia_diffuserLength[2][DIFFUSERS] = { { 87, 124, 185, 306 }, { 104, 141, 169, 279 } };
#define DIFFUSER_SIZE	(87 + 124 + 185 + 306 + 104 + 141 + 169 + 279)

static struct
{
	Grain grain[MAX_GRAINS];
	uint32_t head;				//next sample to record
	uint32_t silent;			//samples of silence recorded since the last sound
	uint32_t recorded;			//samples since the first sound, up to LEN
	uint32_t noise;
	float phasor;				//samples since the last grain at even distances
	float numGrains;			//smoothed
	float sizeHint;
	float norm;
	float feedback;
	float freeze;				//0 - 1: the feedback comes back slowly after a freeze
	float diffusion;
	float hp1, hp2;				//high-pass in the feedback
	float seamFrom;
	uint8_t seam;				//samples of the joint still to come
	uint8_t frozen;
	float fb[BLOCK];			//the last block of grains
	float down[HISTORY_DOWN];
	float up[2][HISTORY_UP];
	uint16_t diffuserPos[2][DIFFUSERS];
	__fp16 diffuser[DIFFUSER_SIZE];
} c;

//half band filter: center 0.5 and the taps at 1, 3, 5, 7, 9
#define HALF_BAND(sum1, sum3, sum5, sum7, sum9) \
	(0.307912f * (sum1) - 0.077709f * (sum3) + 0.025555f * (sum5) - 0.006285f * (sum7) + 0.000526f * (sum9))
//------------------------------------------------------------------------------------
static inline float claudia_random(void)	//[0:1)
{
	c.noise = c.noise * 1664525u + 1013904223u;
	return (float)(c.noise >> 8) * (1.f / 16777216.f);
}
//------------------------------------------------------------------------------------
static inline float claudia_clamp(const float x)
{
	return x < 0.f ? 0.f : x > 1.f ? 1.f : x;
}
//------------------------------------------------------------------------------------
//1 at 3 and above
static inline float claudia_softLimit(float x)
{
	x = x > 3.f ? 3.f : x < -3.f ? -3.f : x;
	const float x2 = x * x;
	return x * (27.f + x2) / (27.f + 9.f * x2);
}
//------------------------------------------------------------------------------------
void claudia_init(void)
{
	memset(FX_BUFFER, 0, sizeof(__fp16) * LEN);
	memset(&c, 0, sizeof(c));
	c.silent = LEN;
	c.noise = 1;
	c.norm = 1.f;
	c.sizeHint = MIN_SIZE;
}
//------------------------------------------------------------------------------------
static float claudia_size(const float size)
{
	return MIN_SIZE * exp2f(SIZE_OCTAVES * claudia_clamp(size));
}
float claudia_grainMs(const float size)
{
	return claudia_size(size) * (1000.f / RATE);
}
//------------------------------------------------------------------------------------
//a high pitch eats up more of the recording
static float claudia_playedSize(const float size, const float ratio)
{
	const float most = LEN * 0.25f / ratio;
	return ratio > 1.f && size > most ? most : size;
}
//distance from the recording position to the start of a grain: it meets neither that nor the oldest sample
static float claudia_distance(const float position, const float size, const float ratio)
{
	const float eaten = size * ratio;
	return claudia_clamp(position) * (LEN - eaten - size - 2.f * BLOCK) + eaten + 2.f;
}
float claudia_positionMs(const float position, const float size, const float ratio)
{
	return claudia_distance(position, claudia_playedSize(claudia_size(size), ratio), ratio) * (1000.f / RATE);
}
//------------------------------------------------------------------------------------
//0 in the center, 1 at both ends
static float claudia_overlap(const float density)
{
	return claudia_clamp((fabsf(claudia_clamp(density) - 0.5f) - 0.03f) * 2.12f);
}
float claudia_grains(const float density)
{
	const float overlap = claudia_overlap(density);
	float grains = CLOUDS_GRAINS * overlap * overlap * overlap;
	if(grains > MAX_GRAINS) grains = MAX_GRAINS;
	return density < 0.5f ? -grains : grains;
}
//------------------------------------------------------------------------------------
//one block at the full rate: half band filter, feedback, recording
static void claudia_record(const int16_t* in, const float amount, const float extraGain)
{
	const uint8_t freeze = (masterFx_value[MFX_CLAUDIA_FREEZE] || perfFx_isHeld(PERF_FREEZE)) && c.recorded >= LEN;	//(nothing to freeze before)
	if(c.frozen && !freeze)
	{
		c.seam = SEAM;
		c.seamFrom = FX_BUFFER[(c.head - 1) & FX_BUFFER_SIZE];
	}
	c.frozen = freeze;
	c.freeze += 0.0007f * (freeze - c.freeze);

	float x[OUTPUT_DMA_SIZE + HISTORY_DOWN];
	memcpy(x, c.down, sizeof(c.down));
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
		x[i + HISTORY_DOWN] = ((int32_t)in[2*i] + in[2*i+1]) * (0.5f / 32768.f);
	memcpy(c.down, &x[OUTPUT_DMA_SIZE], sizeof(c.down));

	c.feedback += 0.1f * (amount - c.feedback);
	const float gain = c.feedback * (1.f - c.freeze);
	const float loop = gain * FEEDBACK_GAIN * extraGain;
	//high-pass, Q 1: no rumble or offset builds up
	const float g = (3.14159265f / RATE) * (20.f + 100.f * c.feedback * c.feedback);
	const float h = 1.f / (1.f + g + g * g);
	float s1 = c.hp1, s2 = c.hp2;
	for(uint32_t i=0;i<BLOCK;i++)
	{
		const float hp = (c.fb[i] - s1 - g * s1 - s2) * h;
		const float bp = g * hp + s1;
		s1 = g * hp + bp;
		const float lp = g * bp + s2;
		s2 = g * bp + lp;
		if(freeze)
			continue;

		const float* p = &x[2*i + 10];
		float y = 0.5f * p[0] + HALF_BAND(p[1] + p[-1], p[3] + p[-3], p[5] + p[-5], p[7] + p[-7], p[9] + p[-9]);
		y += gain * (claudia_softLimit(loop * hp + y) - y);
		if(c.seam)
		{
			c.seam--;
			y += (c.seamFrom - y) * (c.seam + 1) * (1.f / (SEAM + 1));
		}
		if(fabsf(y) < 2e-5f)
		{
			y = 0.f;
			if(c.silent < LEN) c.silent++;
		}
		else
			c.silent = 0;
		if(c.recorded < LEN && (c.recorded || !c.silent)) c.recorded++;
		FX_BUFFER[c.head] = (__fp16)y;
		c.head = (c.head + 1) & FX_BUFFER_SIZE;
	}
	c.hp1 = s1;
	c.hp2 = s2;
}
//------------------------------------------------------------------------------------
static void claudia_startGrain(Grain* g, const float size, const float ratio, const float position, const float window, const uint8_t start)
{
	const float back = claudia_distance(position, size, ratio);
	const uint32_t samples = (uint32_t)back;
	//(+ start: grains of the same position keep the same delay, wherever in the block they start)
	g->pos = ((c.head - (c.frozen ? 0 : BLOCK - start) - samples) << POS_SHIFT) - (uint32_t)((back - samples) * (1 << POS_SHIFT));
	g->inc = (uint32_t)(ratio * (1 << POS_SHIFT));
	g->phase = 0.f;
	g->phaseInc = 2.f / size;
	g->smooth = window >= 0.5f ? 2.f * window - 1.f : 0.f;
	g->slope = window >= 0.5f ? 1.f : 0.5f / (window + 0.01f);
	const float spread = masterFx_value[MFX_CLAUDIA_SPREAD] * (1.f / 127.f);
	const float angle = (0.5f + spread * (claudia_random() - 0.5f)) * 1.57079633f;
	g->gainL = cosf(angle);
	g->gainR = sinf(angle);
	g->start = start;
	g->active = 1;
}
//------------------------------------------------------------------------------------
static void claudia_addGrain(Grain* g, float* left, float* right)
{
	const __fp16* const tape = FX_BUFFER;
	const uint32_t inc = g->inc;
	const float phaseInc = g->phaseInc, slope = g->slope, smooth = g->smooth;
	const float gainL = g->gainL, gainR = g->gainR;
	uint32_t pos = g->pos;
	float phase = g->phase;
	uint32_t i = g->start;
	g->start = 0;
	for(;i<BLOCK;i++)
	{
		if(phase >= 2.f)
		{
			g->active = 0;
			break;
		}
		float env = (phase >= 1.f ? 2.f - phase : phase) * slope;
		if(env > 1.f) env = 1.f;
		if(smooth > 0.f) env += smooth * (env * env * (3.f - 2.f * env) - env);
		phase += phaseInc;
		const uint32_t n = pos >> POS_SHIFT;
		const float a = tape[n];
		const float b = tape[(n + 1) & FX_BUFFER_SIZE];
		const float y = env * (a + (b - a) * (float)(int32_t)(pos & ((1 << POS_SHIFT) - 1)) * (1.f / (1 << POS_SHIFT)));
		left[i] += y * gainL;
		right[i] += y * gainR;
		pos += inc;
	}
	g->pos = pos;
	g->phase = phase;
}
//------------------------------------------------------------------------------------
static void claudia_play(const float* param, const float overlap, float target, const float texture, float* left, float* right)
{
	const uint8_t even = param[2] < 0.5f;
	const float ratio = exp2f(((int)masterFx_value[MFX_CLAUDIA_PITCH] - CLAUDIA_PITCH_CENTER) * (1.f / 12.f));
	const float size = claudia_playedSize(claudia_size(param[1]), ratio);
	const float window = texture < 0.75f ? texture * 1.333f : 1.f;

	//new grains
	uint8_t available[MAX_GRAINS];
	uint8_t numAvailable = 0;
	for(uint8_t i=0;i<MAX_GRAINS;i++)
	{
		if(!c.grain[i].active)
			available[numAvailable++] = i;
	}
	const float probability = target / c.sizeHint;
	const float distance = target > 0.f ? c.sizeHint / target : 1e9f;
	for(uint8_t t=0;t<BLOCK && target > 0.f;t++)
	{
		uint8_t seed;
		if(even)
		{
			c.phasor += 1.f;
			seed = c.phasor >= distance;
		}
		else
			seed = claudia_random() < probability && target > c.numGrains;
		if(!seed || !numAvailable)
			continue;
		claudia_startGrain(&c.grain[available[--numAvailable]], size, ratio, param[0], window, t);
		c.sizeHint += 0.1f * (size - c.sizeHint);
		c.phasor = 0.f;
	}

	for(uint8_t i=0;i<MAX_GRAINS;i++)
	{
		if(c.grain[i].active)
			claudia_addGrain(&c.grain[i], left, right);
	}

	//level: as if the grains had nothing in common
	const float active = MAX_GRAINS - numAvailable;
	c.numGrains += (active > c.numGrains ? 0.9f : 0.2f) * (active - c.numGrains);
	float gain = c.numGrains > 2.f ? 1.f / sqrtf(c.numGrains - 1.f) : 1.f;
	float windowGain = 1.f + 2.f * window;
	if(windowGain > 2.f) windowGain = 2.f;
	gain *= 1.f + (windowGain - 1.f) * overlap;
	float norm = c.norm;
	for(uint32_t i=0;i<BLOCK;i++)
	{
		norm += 0.0145f * (gain - norm);
		left[i] *= norm;
		right[i] *= norm;
	}
	c.norm = norm;
}
//------------------------------------------------------------------------------------
static void claudia_diffuse(float* const io[2], const float amount)
{
	const float from = c.diffusion;
	c.diffusion += 0.1f * (amount - c.diffusion);
	if(amount == 0.f && c.diffusion < 1e-3f)
		c.diffusion = 0.f;
	if(from == 0.f && c.diffusion == 0.f)
		return;
	if(from == 0.f)		//nothing old
		memset(c.diffuser, 0, sizeof(c.diffuser));
	const float step = (c.diffusion - from) * (1.f / BLOCK);
	__fp16* line = c.diffuser;
	for(uint8_t ch=0;ch<2;ch++)
	{
		float wet[BLOCK];
		memcpy(wet, io[ch], sizeof(wet));
		for(uint8_t k=0;k<DIFFUSERS;k++)
		{
			const uint32_t length = claudia_diffuserLength[ch][k];
			uint32_t pos = c.diffuserPos[ch][k];
			for(uint32_t i=0;i<BLOCK;i++)
			{
				const float old = line[pos];
				const float x = wet[i] + KAP * old;
				line[pos] = (__fp16)x;
				wet[i] = old - KAP * x;
				if(++pos == length) pos = 0;
			}
			c.diffuserPos[ch][k] = (uint16_t)pos;
			line += length;
		}
		float mix = from;
		for(uint32_t i=0;i<BLOCK;i++)
		{
			mix += step;
			io[ch][i] += mix * (wet[i] - io[ch][i]);
		}
	}
}
//------------------------------------------------------------------------------------
void claudia_process(const float* param, const int16_t* in, int32_t* out, const uint8_t channels)
{
	const float overlap = claudia_overlap(param[2]);
	float target = CLOUDS_GRAINS * overlap * overlap * overlap;
	//the feedback of Clouds rises with the number of its grains
	const float extraGain = target > MAX_GRAINS ? sqrtf(target * (1.f / MAX_GRAINS)) : 1.f;
	if(target > MAX_GRAINS) target = MAX_GRAINS;
	const float texture = masterFx_value[MFX_CLAUDIA_TEXTURE] * (1.f / 127.f);

	claudia_record(in, claudia_clamp(param[3]), extraGain);

	float y[2][BLOCK + HISTORY_UP];
	memset(y, 0, sizeof(y));
	memcpy(y[0], c.up[0], sizeof(c.up[0]));
	memcpy(y[1], c.up[1], sizeof(c.up[1]));
	float* const now[2] = { &y[0][HISTORY_UP], &y[1][HISTORY_UP] };
	//an empty recording sounds like nothing
	if(c.silent < LEN)
		claudia_play(param, overlap, target, texture, now[0], now[1]);
	else
	{
		for(uint8_t i=0;i<MAX_GRAINS;i++)
			c.grain[i].active = 0;
	}
	claudia_diffuse(now, texture > 0.75f ? (texture - 0.75f) * 4.f : 0.f);
	for(uint32_t i=0;i<BLOCK;i++)
		c.fb[i] = 0.5f * (now[0][i] + now[1][i]);

	//back to the full rate
	for(uint8_t ch=0;ch<2;ch++)
	{
		memcpy(c.up[ch], &y[ch][BLOCK], sizeof(c.up[ch]));
		if(channels == 1)
		{
			if(ch == 1) break;
			for(uint32_t i=0;i<BLOCK+HISTORY_UP;i++)
				y[0][i] = 0.5f * (y[0][i] + y[1][i]);
			memcpy(c.up[1], &y[1][BLOCK], sizeof(c.up[1]));
		}
		int32_t* dest = &out[ch];
		for(uint32_t i=0;i<BLOCK;i++)
		{
			const float* p = &y[ch][i + 4];
			const float between = 2.f * HALF_BAND(p[0] + p[1], p[-1] + p[2], p[-2] + p[3], p[-3] + p[4], p[-4] + p[5]);
			dest[0] += (int32_t)(32767.f * claudia_softLimit(OUTPUT_GAIN * p[0]));
			dest[2] += (int32_t)(32767.f * claudia_softLimit(OUTPUT_GAIN * between));
			dest += 4;
		}
	}
}
