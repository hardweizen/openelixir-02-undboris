/*
 * ShardEngines.c
 *
 * Copyright (C) 2026 SHARD contributors
 * SPDX-License-Identifier: GPL-3.0-only AND MIT
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * The string and the particles are ported from Mutable Instruments Plaits and stmlib:
 *
 * Copyright 2012-2016 Emilie Gillet.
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
#include "Soundengine/DSPAudio/ShardEngines.h"
#include "Soundengine/config.h"
#include "main.h"
#include <math.h>
#include <string.h>

#define N				SHARD_BLOCK_SIZE
#define SHARD_PI		3.14159265f
#define NOISE_SEED		0x21u
#define SILENCE			0.00001f

//------------------------------------------------------------------------------------
//linear congruential generator, [0:1)
static inline float shard_random(uint32_t* state)
{
	*state = *state * 1664525u + 1013904223u;
	return (float)*state * (1.f / 4294967296.f);
}
static inline float shard_ratio(const float semitones)
{
	return exp2f(semitones * (1.f / 12.f));
}
//frequency of a MIDI note relative to the sample rate
static inline float shard_noteF0(const float note)
{
	return (440.f / REAL_FS) * shard_ratio(note - 69.f);
}
static inline float shard_softClip(const float x)
{
	if(x < -3.f)
		return -1.f;
	if(x > 3.f)
		return 1.f;
	return x * (27.f + x*x) / (27.f + 9.f*x*x);
}
//------------------------------------------------------------------------------------
//state variable filter; tan(pi*f): cheap approximations of stmlib
static inline float shard_tanDirty(const float f)
{
	return f * (SHARD_PI + 0.3736f * 31.00627668f * f*f);
}
static inline float shard_tanFast(const float f)
{
	const float f2 = f*f;
	return f * (SHARD_PI + f2 * (0.326f * 31.00627668f + 0.1823f * 306.0196848f * f2));
}
static void shardSvf_set(ShardSvf* f, const float g, const float q)
{
	f->g = g;
	f->r = 1.f / q;
	f->h = 1.f / (1.f + f->r * g + g*g);
}
//returns the low-pass, *band the band-pass
static inline float shardSvf_calc(ShardSvf* f, const float in, float* band)
{
	const float hp = (in - (f->r + f->g) * f->s1 - f->s2) * f->h;
	const float bp = f->g * hp + f->s1;
	f->s1 = f->g * hp + bp;
	const float lp = f->g * bp + f->s2;
	f->s2 = f->g * bp + lp;
	*band = bp;
	return lp;
}
static void shardSvf_lowpassBlock(ShardSvf* filter, float* buf)
{
	ShardSvf f = *filter;
	for(uint32_t i=0;i<N;i++)
	{
		float band;
		buf[i] = shardSvf_calc(&f, buf[i], &band);
	}
	*filter = f;
}
//====================================================================================
// String
//====================================================================================
void shardString_init(ShardString* s)
{
	memset(s, 0, sizeof(*s));
	s->structure = 0.5f;
	s->brightness = 0.63f;
	s->damping = 0.55f;
	s->noise = NOISE_SEED;
	s->delay = 100.f;
	shardSvf_set(&s->exFilter, shard_tanDirty(0.01f), 100.f);
}
//------------------------------------------------------------------------------------
void shardString_stop(ShardString* s)
{
	s->active = 0;
}
//------------------------------------------------------------------------------------
static void shardString_restart(ShardString* s)
{
	memset(s->line, 0, sizeof(s->line));
	memset(s->stretch, 0, sizeof(s->stretch));
	s->exFilter.s1 = s->exFilter.s2 = 0.f;
	s->dampFilter.s1 = s->dampFilter.s2 = 0.f;
	s->dcX = s->dcY = 0.f;
	s->dispersion = s->bridge = 0.f;
	s->srcPhase = s->srcOut[0] = s->srcOut[1] = 0.f;
	s->quiet = 0;
	s->active = 1;
}
//------------------------------------------------------------------------------------
static inline float shardString_readLinear(const ShardString* s, const uint32_t pos, const float delay)
{
	const uint32_t n = (uint32_t)delay;
	const float frac = delay - (float)n;
	const float a = s->line[(pos + n) & (STRING_LINE_SIZE-1)];
	const float b = s->line[(pos + n + 1) & (STRING_LINE_SIZE-1)];
	return a + (b - a) * frac;
}
static inline float shardString_readHermite(const ShardString* s, const uint32_t pos, const float delay)
{
	const uint32_t n = (uint32_t)delay;
	const float f = delay - (float)n;
	const uint32_t t = pos + n;
	const float xm1 = s->line[(t - 1) & (STRING_LINE_SIZE-1)];
	const float x0 = s->line[t & (STRING_LINE_SIZE-1)];
	const float x1 = s->line[(t + 1) & (STRING_LINE_SIZE-1)];
	const float x2 = s->line[(t + 2) & (STRING_LINE_SIZE-1)];
	const float c = (x1 - xm1) * 0.5f;
	const float v = x0 - x1;
	const float w = c + v;
	const float a = w + v + (x2 - x0) * 0.5f;
	return (((a * f) - (w + a)) * f + c) * f + x0;
}
//------------------------------------------------------------------------------------
//the string itself: a delay line with a damping filter in the loop. amount < 0: curved bridge,
//> 0: dispersion (an all-pass and noise in the loop). in: exciter, the string is added to out
static void shardString_loop(ShardString* s, const float f0, float amount, float brightness, const float damping,
		const float* in, float* out)
{
	const uint8_t dispersive = amount > 0.f;
	if(!dispersive)
		amount = -amount;

	float delay = 1.f / f0;
	delay = delay < 4.f ? 4.f : delay > STRING_LINE_SIZE - 4.f ? STRING_LINE_SIZE - 4.f : delay;
	float srcRatio = delay * f0;
	float srcPhase = s->srcPhase;
	if(srcRatio >= 0.9999f)
	{
		srcPhase = 1.f;
		srcRatio = 1.f;
	}

	float cutoff = fminf(12.f + damping * damping * 60.f + brightness * 24.f, 84.f);
	float dampF = fminf(f0 * shard_ratio(cutoff), 0.499f);
	if(damping >= 0.95f)	//crossfade to infinite decay
	{
		const float x = 20.f * (damping - 0.95f);
		brightness += x * (1.f - brightness);
		dampF += x * (0.4999f - dampF);
		cutoff += x * (128.f - cutoff);
	}
	shardSvf_set(&s->dampFilter, shard_tanFast(dampF), 0.5f);

	//the phase shift of the damping filter shortens the delay
	const float compensation = 1.f - atanf(1.f / shard_ratio(cutoff)) * (1.f / SHARD_PI);
	const float delayStep = (delay * compensation - s->delay) * (1.f / N);

	const float stretchPoint = amount * (2.f - amount) * 0.225f;
	float correction = (160.f / REAL_FS) * delay;
	correction = correction < 1.f ? 1.f : correction > 2.1f ? 2.1f : correction;
	const float mainFactor = stretchPoint * (0.408f - stretchPoint * 0.308f) * correction;
	const float noiseSqrt = amount > 0.75f ? 4.f * (amount - 0.75f) : 0.f;
	const float noiseAmount = noiseSqrt * noiseSqrt * 0.1f;
	const float noiseFilter = 0.06f + 0.94f * brightness * brightness;
	const float bridgeCurving = amount * amount * 0.01f;
	const float apGain = -0.618f * amount / (0.15f + amount);
	const float dcPole = 1.f - 20.f / REAL_FS;

	ShardSvf damp = s->dampFilter;
	float currentDelay = s->delay;
	float dispersion = s->dispersion, bridge = s->bridge;
	float dcX = s->dcX, dcY = s->dcY;
	float out0 = s->srcOut[0], out1 = s->srcOut[1];
	uint32_t pos = s->pos, stretchPos = s->stretchPos;
	uint32_t noise = s->noise;

	for(uint32_t i=0;i<N;i++)
	{
		srcPhase += srcRatio;
		if(srcPhase > 1.f)
		{
			srcPhase -= 1.f;
			currentDelay += delayStep;
			float x;
			if(dispersive)
			{
				dispersion += noiseFilter * (shard_random(&noise) - 0.5f - dispersion);
				const float d = currentDelay * (1.f + dispersion * noiseAmount);
				const float apDelay = d * stretchPoint;
				const float mainDelay = d - d * mainFactor;
				if(apDelay >= 4.f && mainDelay >= 4.f)
				{
					x = shardString_readLinear(s, pos, mainDelay);
					const float read = s->stretch[(stretchPos + (uint32_t)apDelay) & (STRING_STRETCH_SIZE-1)];
					const float write = x + apGain * read;
					s->stretch[stretchPos] = write;
					stretchPos = (stretchPos - 1) & (STRING_STRETCH_SIZE-1);
					x = read - write * apGain;
				}
				else
					x = shardString_readHermite(s, pos, d);
			}
			else
			{
				x = shardString_readHermite(s, pos, currentDelay * (1.f - bridge * bridgeCurving));
				const float value = fabsf(x) - 0.025f;
				bridge = (fabsf(value) + value) * (x > 0.f ? 1.f : -1.5f);
			}

			x += in[i];
			x = x < -20.f ? -20.f : x > 20.f ? 20.f : x;
			dcY = dcY * dcPole + x - dcX;
			dcX = x;
			float band;
			x = shardSvf_calc(&damp, dcY, &band);
			s->line[pos] = x;
			pos = (pos - 1) & (STRING_LINE_SIZE-1);
			out1 = out0;
			out0 = x;
		}
		out[i] += out1 + (out0 - out1) * srcPhase;
	}

	s->dampFilter = damp;
	s->delay = currentDelay;
	s->dispersion = dispersion;
	s->bridge = bridge;
	s->dcX = dcX;
	s->dcY = dcY;
	s->srcPhase = srcPhase;
	s->srcOut[0] = out0;
	s->srcOut[1] = out1;
	s->pos = (uint16_t)pos;
	s->stretchPos = (uint16_t)stretchPos;
	s->noise = noise;
}
//------------------------------------------------------------------------------------
void shardString_render(ShardString* s, const uint8_t trigger, const float f0, float* out)
{
	if(trigger && !s->active)
		shardString_restart(s);
	if(!s->active)
	{
		memset(out, 0, N * sizeof(float));
		return;
	}

	//harder hits are brighter and longer
	const float knob = s->brightness * s->brightness;
	const float brightness = knob + 0.25f * s->accent * (1.f - knob);
	const float damping = s->damping + 0.25f * s->accent * (1.f - s->damping);

	//exciter: a noise burst of one period through a low-pass
	if(trigger)
	{
		const float cutoff = fminf(4.f * f0 * shard_ratio((brightness * (2.f - brightness) - 0.5f) * 72.f), 0.499f);
		s->burst = (uint32_t)(1.f / f0);
		shardSvf_set(&s->exFilter, shard_tanDirty(cutoff), 0.5f);
	}
	float ex[N];
	const uint32_t burst = s->burst < N ? s->burst : N;
	s->burst -= burst;
	for(uint32_t i=0;i<burst;i++)
	{
		ex[i] = 2.f * shard_random(&s->noise) - 1.f;
	}
	memset(&ex[burst], 0, (N - burst) * sizeof(float));
	shardSvf_lowpassBlock(&s->exFilter, ex);

	for(uint32_t i=0;i<N;i++)
	{
		out[i] = s->exciter * ex[i];
	}
	const float x = s->structure;
	const float amount = x < 0.24f ? (x - 0.24f) * 4.166f : x > 0.26f ? (x - 0.26f) * 1.35135f : 0.f;
	shardString_loop(s, f0, amount, brightness, damping, ex, out);

	float peak = 0.f;
	for(uint32_t i=0;i<N;i++)
	{
		peak = fmaxf(peak, fabsf(out[i]));
		out[i] = shard_softClip(out[i] * 2.f);
	}
	//silent for longer than the delay line: rest until the next trigger
	s->quiet = peak < SILENCE && !s->burst ? s->quiet + 1 : 0;
	if(s->quiet > STRING_LINE_SIZE/N + 2)
		s->active = 0;
}
//====================================================================================
// Particle
//====================================================================================
//the diffuser (a small reverb) needs 16 KB: there is one, for the first voice that wants it. The
//other particle voices are dry meanwhile
#define DIFFUSER_SIZE	8192
#define DIFFUSER_MASK	(DIFFUSER_SIZE-1)
INDTCMZ static int16_t diffuser_buffer[DIFFUSER_SIZE];
static struct
{
	uint8_t slotPlus1;		//the voice that uses it, 0: none
	uint32_t pos;
	float lp;
	float y0, y1;			//modulation: cosine by recurrence, a step every 32 samples
} diffuser;
#define DIFFUSER_LFO_COEF	(16.f * (0.25f - 0.0002f) * (1.f - 2.f * (0.25f - 0.0002f)))	//0.3 Hz

//------------------------------------------------------------------------------------
static uint8_t diffuser_claim(const uint8_t slot)
{
	if(diffuser.slotPlus1 == slot + 1)
		return 1;
	if(diffuser.slotPlus1)
		return 0;
	memset(diffuser_buffer, 0, sizeof(diffuser_buffer));
	diffuser.pos = 0;
	diffuser.lp = 0.f;
	diffuser.y0 = 0.5f;
	diffuser.y1 = DIFFUSER_LFO_COEF * 0.25f;
	diffuser.slotPlus1 = slot + 1;
	return 1;
}
static void diffuser_release(const uint8_t slot)
{
	if(diffuser.slotPlus1 == slot + 1)
		diffuser.slotPlus1 = 0;
}
//------------------------------------------------------------------------------------
static inline float diffuser_read(const uint32_t pos)
{
	return diffuser_buffer[pos & DIFFUSER_MASK] * (1.f / 4096.f);
}
static inline float diffuser_readInterpolated(const uint32_t pos, const float offset)
{
	const uint32_t n = (uint32_t)offset;
	const float a = diffuser_read(pos + n);
	return a + (diffuser_read(pos + n + 1) - a) * (offset - (float)n);
}
static inline void diffuser_write(const uint32_t pos, const float x)
{
	diffuser_buffer[pos & DIFFUSER_MASK] = (int16_t)__SSAT((int32_t)(x * 4096.f), 16);
}
//all-pass of the length at base
static inline float diffuser_allpass(const uint32_t base, const float read, const float x, const float gain)
{
	const float w = x + gain * read;
	diffuser_write(base, w);
	return read - gain * w;
}
//------------------------------------------------------------------------------------
static void diffuser_process(const float amount, const float feedback, float* buf)
{
	const float kap = 0.625f;
	uint32_t pos = diffuser.pos;
	float lp = diffuser.lp;
	for(uint32_t i=0;i<N;i++)
	{
		pos = (pos - 1) & DIFFUSER_MASK;
		if((pos & 31) == 0)
		{
			const float y = diffuser.y0;
			diffuser.y0 = DIFFUSER_LFO_COEF * y - diffuser.y1;
			diffuser.y1 = y;
		}
		const float lfo = diffuser.y1 + 0.5f;

		//4 all-passes, then a loop of a delay, a low-pass and 2 all-passes
		float x = buf[i];
		x = diffuser_allpass(pos, diffuser_read(pos + 125), x, kap);
		x = diffuser_allpass(pos + 127, diffuser_read(pos + 127 + 179), x, kap);
		x = diffuser_allpass(pos + 308, diffuser_read(pos + 308 + 268), x, kap);
		x = diffuser_allpass(pos + 578, diffuser_readInterpolated(pos + 578, 400.f + 43.f * lfo), x, kap);
		x += feedback * diffuser_readInterpolated(pos + 4688, 3070.f + 340.f * lfo);
		lp += 0.75f * (x - lp);
		x = diffuser_allpass(pos + 1023, diffuser_read(pos + 1023 + 1652), lp, -kap);
		x = diffuser_allpass(pos + 2677, diffuser_read(pos + 2677 + 2009), x, kap);
		diffuser_write(pos + 4688, x);
		buf[i] += amount * (2.f * x - buf[i]);
	}
	diffuser.pos = pos;
	diffuser.lp = lp;
}
//------------------------------------------------------------------------------------
void shardParticle_init(ShardParticle* p, const uint8_t slot)
{
	memset(p, 0, sizeof(*p));
	p->density = 0.5f;
	p->resonance = 0.5f;
	p->spread = 0.3f;
	p->noise = NOISE_SEED;
	p->slot = slot;
	for(uint32_t k=0;k<SHARD_NUM_PARTICLES;k++)
	{
		shardSvf_set(&p->filter[k], shard_tanDirty(0.01f), 100.f);
	}
	diffuser_release(slot);
}
//------------------------------------------------------------------------------------
void shardParticle_stop(ShardParticle* p)
{
	if(!p->active)
		return;
	p->active = 0;
	for(uint32_t k=0;k<SHARD_NUM_PARTICLES;k++)
	{
		p->filter[k].s1 = p->filter[k].s2 = 0.f;
	}
	p->post.s1 = p->post.s2 = 0.f;
	diffuser_release(p->slot);
}
//------------------------------------------------------------------------------------
void shardParticle_render(ShardParticle* p, const uint8_t trigger, const float f0, float* out)
{
	memset(out, 0, N * sizeof(float));
	if(trigger)
		p->active = 1;
	if(!p->active)
		return;

	const float densitySqrt = shard_noteF0(60.f + p->density * p->density * 72.f);
	const float density = densitySqrt * densitySqrt * (1.f / SHARD_NUM_PARTICLES);
	const float invDensity = 1.f / density;
	const float qSqrt = p->resonance >= 0.5f ? shard_ratio((p->resonance - 0.5f) * 120.f) : 1.f;
	const float q = 0.5f + qSqrt * qSqrt;
	const float invQ = 1.f / q;
	const float spread = 48.f * p->spread * p->spread;
	//gain of a grain, without its pitch
	const float gain = 0.5f / sqrtf(q * sqrtf(density));
	const uint32_t threshold = (uint32_t)(density * 4294967296.f);

	uint32_t noise = p->noise;
	for(uint32_t k=0;k<SHARD_NUM_PARTICLES;k++)
	{
		ShardSvf f = p->filter[k];
		float preGain = p->preGain[k];
		uint8_t newPitch = 1;	//one random pitch per block
		noise = noise * 1664525u + 1013904223u;
		uint32_t u = trigger ? threshold : noise;	//every particle starts with a grain
		for(uint32_t i=0;i<N;i++)
		{
			float x = 0.f;
			if(u <= threshold)
			{
				if(newPitch)
				{
					const float r = 2.f * shard_random(&noise) - 1.f;
					const float pitch = fminf(shard_ratio(spread * r) * f0, 0.25f);
					preGain = gain / sqrtf(pitch);
					f.g = shard_tanDirty(pitch);
					f.r = invQ;
					f.h = 1.f / (1.f + invQ * f.g + f.g * f.g);
					newPitch = 0;
				}
				x = preGain * invDensity * (1.f / 4294967296.f) * (float)u;
			}
			float band;
			shardSvf_calc(&f, x, &band);
			out[i] += band;
			noise = noise * 1664525u + 1013904223u;
			u = noise;
		}
		p->filter[k] = f;
		p->preGain[k] = preGain;
	}
	p->noise = noise;

	shardSvf_set(&p->post, shard_tanDirty(fminf(f0, 0.49f)), 0.5f);
	shardSvf_lowpassBlock(&p->post, out);

	const float x = 1.f - 2.f * p->resonance;
	const float diffusion = x > 0.f ? x*x : 0.f;
	if(diffusion > 0.f)
	{
		if(diffuser_claim(p->slot))
			diffuser_process(0.8f * diffusion * diffusion, 0.5f * diffusion + 0.25f, out);
	}
	else
		diffuser_release(p->slot);

	for(uint32_t i=0;i<N;i++)
	{
		out[i] = shard_softClip(out[i] * 2.f);
	}
}
//====================================================================================
// TRX-BD
//====================================================================================
//time in s -> factor per sample that falls by 60 dB in it
static float shard_decayCoef(const float t)
{
	return expf(-6.9077553f / (t * REAL_FS));
}
//sin(2 pi x) for x in [0:1)
static inline float shard_sine(const float x)
{
	float t = 0.5f - x;		//sin(2 pi x) = sin(2 pi (0.5 - x))
	if(t > 0.25f)
		t = 0.5f - t;
	else if(t < -0.25f)
		t = -0.5f - t;
	const float z = t*t;
	return t * (6.2831853f + z * (-41.3417022f + z * (81.6052493f + z * (-76.7058597f + z * 42.0586939f))));
}
//2^x for x in [0:8), error < 1 cent/1000
static inline float shard_exp2(const float x)
{
	const uint32_t n = (uint32_t)x;
	const float f = x - (float)n;
	const float p = 1.f + f * (0.693147181f + f * (0.240226507f + f * (0.0555041087f + f * (0.00961812911f + f * 0.00150409f))));
	return p * (float)(1u << n);
}
//------------------------------------------------------------------------------------
void shardBassDrum_init(ShardBassDrum* b)
{
	memset(b, 0, sizeof(*b));
	b->sweep = 0.4f;
	b->sweepDecay = 0.3f;
	b->decay = 0.5f;
	b->click = 0.3f;
	b->drive = 0.15f;
	b->noise = NOISE_SEED;
	b->dirty = 1;
}
//------------------------------------------------------------------------------------
void shardBassDrum_render(ShardBassDrum* b, const uint8_t trigger, const float f0, float* out)
{
	if(trigger)
	{
		b->phase = 0.f;
		b->amp = 0.6f + 0.4f * b->accent;
		b->pitch = 1.f;
		b->clickEnv = 1.f;
		b->holdLeft = (uint32_t)(b->hold * b->hold * 0.12f * REAL_FS);
		b->active = 1;
	}
	if(!b->active)
	{
		memset(out, 0, N * sizeof(float));
		return;
	}
	if(b->dirty)
	{
		b->dirty = 0;
		b->pitchCoef = shard_decayCoef(0.002f * powf(125.f, b->sweepDecay));
		b->ampCoef = shard_decayCoef(0.04f * powf(75.f, b->decay));
		b->driveGain = 1.f + b->drive * b->drive * 12.f;
		b->driveNorm = 1.f / shard_softClip(b->driveGain);
	}

	const float clickCoef = 0.9616313f;		//4 ms
	const float sweep = b->sweep * 5.f;		//octaves
	const float click = b->click * 1.5f;
	float phase = b->phase, amp = b->amp, pitch = b->pitch, clickEnv = b->clickEnv, clickLp = b->clickLp;
	uint32_t noise = b->noise, hold = b->holdLeft;
	for(uint32_t i=0;i<N;i++)
	{
		pitch *= b->pitchCoef;
		phase += fminf(f0 * shard_exp2(sweep * pitch), 0.45f);
		if(phase >= 1.f)
			phase -= 1.f;
		if(hold)
			hold--;
		else
			amp *= b->ampCoef;
		float x = shard_sine(phase) * amp;
		//click: high-passed noise burst
		clickEnv *= clickCoef;
		const float n = (2.f * shard_random(&noise) - 1.f) * clickEnv;
		clickLp += 0.3f * (n - clickLp);
		x += click * (n - clickLp);
		out[i] = shard_softClip(x * b->driveGain) * b->driveNorm;
	}
	//(no denormals: they stay at 0)
	b->phase = phase;
	b->amp = amp;
	b->pitch = pitch < 1e-9f ? 0.f : pitch;
	b->clickEnv = clickEnv < 1e-9f ? 0.f : clickEnv;
	b->clickLp = fabsf(clickLp) < 1e-9f ? 0.f : clickLp;
	b->noise = noise;
	b->holdLeft = hold;
	if(amp < SILENCE && clickEnv < SILENCE)
		b->active = 0;
}
