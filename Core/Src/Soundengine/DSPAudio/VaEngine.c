/*
 * VaEngine.c
 *
 * SPDX-License-Identifier: GPL-3.0-only AND MIT
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * The oscillator is ported from Mutable Instruments Plaits and stmlib (variable_shape_oscillator.h,
 * polyblep.h, virtual_analog_vcf_engine.cc):
 *
 * Copyright 2016-2021 Emilie Gillet.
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
#include "Soundengine/DSPAudio/VaEngine.h"
#include "Soundengine/config.h"
#include <math.h>
#include <string.h>

#define N				VA_BLOCK_SIZE
#define STEPS			(N / VA_CONTROL)
#define VA_START_PHASE	0.5f		//the saw's zero crossing
#define VA_MAX_FREQ		0.25f

//------------------------------------------------------------------------------------
//band-limited edges: what a step t samples ago adds to the sample before and after it
static inline float va_thisBlep(const float t)
{
	return 0.5f * t*t;
}
static inline float va_nextBlep(const float t)
{
	const float u = 1.f - t;
	return -0.5f * u*u;
}
static inline float va_nextIntegratedBlep(const float t)
{
	const float t1 = 0.5f * t;
	const float t2 = t1*t1;
	return 0.1875f - t1 + 1.5f * t2 - t2*t2;
}
static inline float va_thisIntegratedBlep(const float t)
{
	return va_nextIntegratedBlep(1.f - t);
}
//------------------------------------------------------------------------------------
float vaSource_detuneCents(const float setting)
{
	return setting * setting * (100.f / (127.f * 127.f));
}
float vaSource_envTime(const float setting)
{
	return 0.01f * powf(500.f, setting * (1.f / 127.f));
}
float vaSource_envOctaves(const float setting)
{
	return setting * (7.f / 127.f);
}
float vaSource_glideTime(const float setting)
{
	return setting < 1.f ? 0.f : 0.01f * powf(200.f, setting * (1.f / 127.f));
}
float vaSource_pulseWidth(const float setting)
{
	return 0.5f + setting * (0.47f / 127.f);
}
//------------------------------------------------------------------------------------
void vaSource_init(VaSource* s)
{
	memset(s, 0, sizeof(*s));
	s->pw = 0.5f;
	s->subSign = 1.f;
	s->detuneRatio = 1.f;
	s->dirty = 1;
}
//------------------------------------------------------------------------------------
float vaSource_glide(VaSource* s, const float freq)
{
	const float way = s->pitch / freq;
	if(s->glide < 1.f || s->pitch <= 0.f || (way > 0.9999f && way < 1.0001f))
		s->pitch = freq;
	else
		s->pitch = freq * exp2f(log2f(way) * s->glideCoef);
	return s->pitch;
}
//------------------------------------------------------------------------------------
float vaSource_filterStep(VaSource* s)
{
	if(s->env <= 0.f)
		return 1.f;
	const float factor = exp2f(vaSource_envOctaves(s->envAmount) * s->env);
	s->env = s->env < 0.001f ? 0.f : s->env * s->envCoef;
	return factor;
}
//------------------------------------------------------------------------------------
typedef struct
{
	float square, squareStep;		//share of the pulse, the rest is saw
	float triangle, triangleStep;	//share of the triangle
	float gain, gainStep;
	float offset, offsetStep;		//its mean value * gain
	float pw, pwStep;				//per VA_CONTROL samples
} VaShape;
//------------------------------------------------------------------------------------
//add an oscillator to the output. With sub it also plays the square an octave below, which turns over
//at every start of a cycle
static inline __attribute__((always_inline)) void va_render(VaOsc* o, const VaShape* shape, const float f, float* out,
		VaSource* sub, float subGain, const float subStep, const uint8_t hasTriangle)
{
	float phase = o->phase, next = o->next;
	uint8_t high = o->high;
	float square = shape->square, triangle = shape->triangle, gain = shape->gain, offset = shape->offset, pw = shape->pw;
	float subNext = sub ? sub->subNext : 0.f, subSign = sub ? sub->subSign : 0.f;
	const float invF = 1.f / f;
	for(uint32_t block=0;block<N;block+=VA_CONTROL)
	{
		pw += shape->pwStep;
		const float edge = pw > 1.f - 2.f * f ? 1.f - 2.f * f : pw;		//(f <= 1/4: at least 1/2)
		const float slopeUp = hasTriangle ? 1.f / edge : 0.f, slopeDown = hasTriangle ? 1.f / (1.f - edge) : 0.f;
		const float corner = (slopeUp + slopeDown) * f;
		for(uint32_t i=0;i<VA_CONTROL;i++)
		{
			float x = next, subX = subNext;
			next = subNext = 0.f;
			square += shape->squareStep;
			triangle += shape->triangleStep;
			gain += shape->gainStep;
			offset += shape->offsetStep;
			phase += f;
			if(!high && phase >= edge)
			{
				float t = (phase - edge) * invF;
				if(t > 1.f) t = 1.f;	//the edge has moved
				x += square * va_thisBlep(t);
				next += square * va_nextBlep(t);
				if(hasTriangle)
				{
					x -= corner * triangle * va_thisIntegratedBlep(t);
					next -= corner * triangle * va_nextIntegratedBlep(t);
				}
				high = 1;
			}
			if(phase >= 1.f)
			{
				phase -= 1.f;
				const float t = phase * invF;
				const float jump = 1.f - triangle;
				x -= jump * va_thisBlep(t);
				next -= jump * va_nextBlep(t);
				if(hasTriangle)
				{
					x += corner * triangle * va_thisIntegratedBlep(t);
					next += corner * triangle * va_nextIntegratedBlep(t);
				}
				high = 0;
				if(sub)
				{
					subSign = -subSign;
					subX += 2.f * subSign * va_thisBlep(t);
					subNext = 2.f * subSign * va_nextBlep(t);
				}
			}
			//saw, pulse and triangle in [0:1]
			float y = phase * (1.f - square - triangle);
			if(high)
				y += square;
			if(hasTriangle)
				y += triangle * (phase < edge ? phase * slopeUp : 1.f - (phase - edge) * slopeDown);
			next += y;
			float sum = x * gain - offset;
			if(sub)
			{
				subNext += subSign;
				subGain += subStep;
				sum += subX * subGain;
			}
			*out++ += sum;
		}
	}
	o->phase = phase;
	o->next = next;
	o->high = high;
	if(sub)
	{
		sub->subNext = subNext;
		sub->subSign = subSign;
	}
}
//------------------------------------------------------------------------------------
static void va_startOsc(VaOsc* o, const float pw, const float square, const float triangle)
{
	o->phase = VA_START_PHASE;
	o->high = o->phase >= pw;
	o->next = o->phase * (1.f - square - triangle) + (o->high ? square : 0.f) + triangle * o->phase / pw;
}
//------------------------------------------------------------------------------------
//peak level of each source, so that all together stay within 1
static inline float va_level(const float osc2Level, const float subLevel)
{
	return 0.8f / (1.f + 0.7f * (osc2Level + subLevel));
}
//------------------------------------------------------------------------------------
//the waves go from 0 to 1. Without its mean a narrow pulse has a larger half wave
static inline float va_gain(const float level, const float pw, const float square)
{
	return 2.f * level / (1.f + square * (2.f * pw - 1.f));
}
//------------------------------------------------------------------------------------
static inline float va_mean(const float pw, const float square)
{
	return 0.5f + square * (0.5f - pw);
}
//------------------------------------------------------------------------------------
void vaSource_render(VaSource* s, const uint8_t strike, const uint8_t fresh, float f0, float* out)
{
	if(s->dirty)
	{
		s->dirty = 0;
		s->detuneRatio = exp2f(vaSource_detuneCents(s->detune) * (0.5f / 1200.f));
		s->envCoef = expf(-6.9078f * VA_CONTROL / (vaSource_envTime(s->envDecay) * REAL_FS));
		s->glideCoef = s->glide < 1.f ? 0.f : expf(-4.6052f * N / (vaSource_glideTime(s->glide) * REAL_FS));
	}
	if(strike)
		s->env = s->envAmount > 0.f ? 1.f : 0.f;

	//half of the detuning up, half down
	const float f1 = fminf(f0 / s->detuneRatio, VA_MAX_FREQ), f2 = fminf(f0 * s->detuneRatio, VA_MAX_FREQ);
	const float pw = fminf(vaSource_pulseWidth(s->width), 1.f - 2.f * f2);
	const float square = s->shape <= 64.f ? 0.f : (s->shape - 64.f) * (1.f / 63.f);
	const float triangle = s->shape >= 64.f ? 0.f : 1.f - s->shape * (1.f / 64.f);
	const float osc2Level = s->detune > 0.f ? 1.f : 0.f;
	const float subLevel = s->sub * (1.f / 127.f);
	if(fresh)
	{
		s->pw = pw;
		s->square = square;
		s->triangle = triangle;
		s->osc2Level = osc2Level;
		s->subLevel = subLevel;
		va_startOsc(&s->osc1, pw, square, triangle);
		s->osc2 = s->osc1;
		s->subSign = s->subNext = 1.f;
	}

	const float level0 = va_level(s->osc2Level, s->subLevel), level1 = va_level(osc2Level, subLevel);
	const float gain0 = va_gain(level0, s->pw, s->square), gain1 = va_gain(level1, pw, square);
	const float offset0 = gain0 * va_mean(s->pw, s->square), offset1 = gain1 * va_mean(pw, square);
	const float step = 1.f / N;
	VaShape shape = { s->square, (square - s->square) * step, s->triangle, (triangle - s->triangle) * step,
			gain0, (gain1 - gain0) * step, offset0, (offset1 - offset0) * step, s->pw, (pw - s->pw) * (1.f / STEPS) };
	const uint8_t hasTriangle = triangle > 0.f || s->triangle > 0.f;
	const uint8_t hasOsc2 = osc2Level > 0.f || s->osc2Level > 0.f;
	const float sub0 = level0 * s->subLevel, subStep = (level1 * subLevel - sub0) * step;

	memset(out, 0, N * sizeof(float));
	if(hasTriangle)
		va_render(&s->osc1, &shape, f1, out, s, sub0, subStep, 1);
	else
		va_render(&s->osc1, &shape, f1, out, s, sub0, subStep, 0);
	if(hasOsc2)
	{
		//fades in and out when the detuning is turned from or to 0
		shape.gain = gain0 * s->osc2Level;
		shape.gainStep = (gain1 * osc2Level - shape.gain) * step;
		shape.offset = offset0 * s->osc2Level;
		shape.offsetStep = (offset1 * osc2Level - shape.offset) * step;
		if(hasTriangle)
			va_render(&s->osc2, &shape, f2, out, NULL, 0.f, 0.f, 1);
		else
			va_render(&s->osc2, &shape, f2, out, NULL, 0.f, 0.f, 0);
	}
	s->pw = pw;
	s->square = square;
	s->triangle = triangle;
	s->osc2Level = osc2Level;
	s->subLevel = subLevel;
}
