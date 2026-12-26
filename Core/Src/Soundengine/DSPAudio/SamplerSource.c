/*
 * SamplerSource.c
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */
#include "Soundengine/DSPAudio/SamplerSource.h"
#include "Soundengine/SampleMemory.h"
#include "Soundengine/config.h"
#include "stm32f7xx_hal.h"
#include <string.h>

#define SAMPLER_BLOCK		OUTPUT_DMA_SIZE
#define SAMPLER_FADE_BLOCKS	4			//5.8 ms
#define SAMPLER_TAIL		0.93f		//per sample, like a cut off hit (ShardVoice.c)
#define SAMPLER_SCALE		(1.f / 32768.f)

//------------------------------------------------------------------------------------
void sampler_setRole(SamplerSource* s, const uint8_t role, const uint8_t value, const float flt)
{
	const float share = flt < 0.f ? 0.f : flt > 1.f ? 1.f : flt;
	switch(role)
	{
	case SAMPLER_ROLE_NUMBER:	s->number = value < NUM_SAMPLES ? value : NUM_SAMPLES-1;					break;
	case SAMPLER_ROLE_LOOP:		s->loop = value < NUM_SAMPLER_LOOPS ? value : NUM_SAMPLER_LOOPS-1;			break;
	case SAMPLER_ROLE_START:	s->start = share;															break;
	case SAMPLER_ROLE_END:		s->end = share;																break;
	case SAMPLER_ROLE_LENGTH:	s->length = value < NUM_SAMPLER_LENGTHS ? value : NUM_SAMPLER_LENGTHS-1;	break;
	default:																								break;
	}
}
//------------------------------------------------------------------------------------
void sampler_stop(SamplerSource* s)
{
	if(!s->stop)
		s->stop = 1;
}
void sampler_rest(SamplerSource* s)
{
	s->playing = 0;
	s->stop = 0;
}
void sampler_forget(SamplerSource* s)
{
	sampler_rest(s);
	s->table[0].data = s->table[1].data = NULL;
}
//------------------------------------------------------------------------------------
void sampler_range(const float start, const float end, const uint32_t numFrames, uint32_t* from, uint32_t* to)
{
	//(the last step of start still leaves something)
	*from = (uint32_t)(start * (127.f / 128.f) * numFrames);
	*to = (uint32_t)(end * numFrames);
	if(*from > numFrames - SAMPLE_MIN_FRAMES) *from = numFrames - SAMPLE_MIN_FRAMES;
	if(*to < *from + SAMPLE_MIN_FRAMES) *to = *from + SAMPLE_MIN_FRAMES;
	if(*to > numFrames) *to = numFrames;
}
//------------------------------------------------------------------------------------
//cubic (Hermite) between b and c
static inline float sampler_cubic(const float a, const float b, const float c, const float d, const float t)
{
	const float slope = (c - a) * 0.5f;
	const float v = b - c;
	const float w = slope + v;
	const float x = w + v + (d - b) * 0.5f;
	return (((x * t) - (w + x)) * t + slope) * t + b;
}
//------------------------------------------------------------------------------------
//a frame near the border of the part that plays: a loop goes on at its other end
static float sampler_frame(const SamplerSource* s, int32_t i, const int32_t from, const uint8_t loop)
{
	const int32_t to = (int32_t)s->to;
	if(loop && i >= to)
		i = from + i - to;
	else if(s->looped && i < from)
		i = to + i - from;
	return i >= 0 && i < (int32_t)s->numFrames ? s->data[i] : 0.f;
}
static void sampler_play(SamplerSource* s, const uint8_t strike, const float step, float gain, const float gainStep, float* out)
{
	uint32_t from, to;
	sampler_range(s->start, s->end, s->numFrames, &from, &to);
	if(strike)
	{
		s->pos = from;
		s->to = to;
	}
	else if(to > s->pos)	//else this pass still goes to the old end
		s->to = to;
	const uint8_t loop = s->loop != SAMPLER_ONCE;

	const int16_t* const x = s->data;
	uint32_t pos = s->pos;
	float t = s->phase;
	for(uint32_t i=0;i<SAMPLER_BLOCK;i++)
	{
		gain += gainStep;
		if(pos >= s->to)
		{
			if(!loop)
			{
				for(;i<SAMPLER_BLOCK;i++)
				{
					s->tail *= SAMPLER_TAIL;
					out[i] = s->tail * gain;
				}
				if(s->tail < 0.0005f && s->tail > -0.0005f)
					s->playing = 0;
				break;
			}
			pos = from + (pos - s->to) % (to - from);
			s->to = to;
			s->looped = 1;
		}
		float y;
		if(pos > from && pos + 2 < s->to)
			y = sampler_cubic(x[pos-1], x[pos], x[pos+1], x[pos+2], t);
		else
		{
			const int32_t p = (int32_t)pos;
			y = sampler_cubic(sampler_frame(s, p-1, from, loop), sampler_frame(s, p, from, loop),
					sampler_frame(s, p+1, from, loop), sampler_frame(s, p+2, from, loop), t);
		}
		y *= SAMPLER_SCALE;
		s->tail = y;
		out[i] = y * gain;
		t += step;
		const uint32_t frames = (uint32_t)t;
		pos += frames;
		t -= frames;
	}
	s->pos = pos;
	s->phase = t;
}
//------------------------------------------------------------------------------------
//The window as one cycle without DC. It starts with what follows its end and blends from there into its own start, so
//the cycle closes without a jump
static inline float sampler_windowFrame(const int16_t* x, const uint32_t i, const uint32_t length, const uint32_t blend, const float blendStep)
{
	if(i >= blend)
		return x[i];
	const float share = (i + 0.5f) * blendStep;
	return share * x[i] + (1.f - share) * x[length + i];
}
static void sampler_buildTable(SamplerTable* t, const uint32_t blend)
{
	const int16_t* const x = &t->data[t->from];
	const uint32_t length = t->length, size = t->size;
	const float blendStep = blend ? 1.f / blend : 0.f;
	float total = 0.f;
	if(length % size == 0)
	{
		//whole frames in each point
		const uint32_t num = length / size;
		const float scale = 1.f / num;
		for(uint32_t n=0;n<size;n++)
		{
			const uint32_t first = n * num;
			float y;
			if(first < blend)
			{
				y = 0.f;
				for(uint32_t i=first;i<first+num;i++)
					y += sampler_windowFrame(x, i, length, blend, blendStep);
			}
			else
			{
				int32_t sum = 0;
				for(uint32_t i=first;i<first+num;i++)
					sum += x[i];
				y = sum;
			}
			y *= scale;
			total += y;
			t->points[n] = (int16_t)y;
		}
	}
	else
	{
		const float width = (float)size / length;	//< 1: of a frame in points
		float sum = 0.f, filled = 0.f;
		uint32_t n = 0;
		for(uint32_t i=0;i<length;i++)
		{
			const float y = sampler_windowFrame(x, i, length, blend, blendStep);
			filled += width;
			if(filled < 1.f || n >= size - 1)
				sum += y * width;
			else
			{
				//the rest of the frame belongs to the next point
				filled -= 1.f;
				sum += y * (width - filled);
				total += sum;
				t->points[n++] = (int16_t)sum;
				sum = y * filled;
			}
		}
		total += sum;
		t->points[n] = (int16_t)sum;
	}
	const int32_t dc = (int32_t)(total / size);
	for(uint32_t i=0;i<size;i++)
		t->points[i] = (int16_t)__SSAT(t->points[i] - dc, 16);
}
//------------------------------------------------------------------------------------
static inline float sampler_tableValue(const SamplerTable* t, const float phase)
{
	const uint32_t mask = t->size - 1u;
	const float p = phase * t->size;
	const uint32_t i = (uint32_t)p;
	return sampler_cubic(t->points[(i - 1) & mask], t->points[i & mask], t->points[(i + 1) & mask], t->points[(i + 2) & mask], p - i);
}
static void sampler_playWave(SamplerSource* s, const uint8_t strike, const float f0, float gain, const float gainStep, float* out)
{
	//the window
	uint32_t length = 256u << s->length;
	if(length > s->numFrames)
		length = s->numFrames;		//a single cycle
	uint32_t blend = length / 8;
	if(blend > s->numFrames - length)
		blend = s->numFrames - length;
	const uint32_t from = (uint32_t)(s->start * (s->numFrames - length - blend));
	uint32_t size = SAMPLER_TABLE_SIZE;
	while(size > 4 && (size * f0 > 1.f || size > length))
		size >>= 1;

	if(strike)
		s->fade = 0.f;
	SamplerTable* const now = &s->table[s->current];
	if(s->fade == 0.f && (now->size != size || now->from != from || now->length != length || now->data != s->data))
	{
		SamplerTable* const t = strike ? now : &s->table[!s->current];
		t->data = s->data;
		t->from = from;
		t->length = (uint16_t)length;
		t->size = (uint16_t)size;
		sampler_buildTable(t, blend);
		if(t != now)
			s->fade = 0.0001f;
	}

	float phase = s->phase, fade = s->fade;
	const float fadeStep = f0 < 1.f / SAMPLER_BLOCK ? f0 : 1.f / SAMPLER_BLOCK;
	const SamplerTable* const next = &s->table[!s->current];
	for(uint32_t i=0;i<SAMPLER_BLOCK;i++)
	{
		gain += gainStep;
		float y = sampler_tableValue(now, phase);
		if(fade > 0.f)
		{
			y += fade * (sampler_tableValue(next, phase) - y);
			fade = fade + fadeStep < 1.f ? fade + fadeStep : 1.f;
		}
		out[i] = y * (SAMPLER_SCALE * gain);
		phase += f0;
		if(phase >= 1.f) phase -= 1.f;
	}
	if(fade >= 1.f)
	{
		s->current = !s->current;
		fade = 0.f;
	}
	s->fade = fade;
	s->phase = phase;
}
//------------------------------------------------------------------------------------
uint8_t sampler_render(SamplerSource* s, const uint8_t strike, const float f0, const float speed, float* out)
{
	if(strike)
	{
		FlashSample sample;
		s->stop = 0;
		s->playing = sampleMemory_get(s->number, &sample);
		if(s->playing)
		{
			s->data = sample.data;
			s->numFrames = sample.numFrames;
			s->rate = sample.rate;
			s->phase = 0.f;
			s->tail = 0.f;
			s->looped = 0;
			s->wave = s->loop == SAMPLER_WAVE;
		}
	}
	if(!s->playing)
	{
		s->stop = 0;
		memset(out, 0, SAMPLER_BLOCK * sizeof(float));
		return 0;
	}
	float gain = 1.f, gainStep = 0.f;
	if(s->stop)
	{
		gain = 1.f - (s->stop - 1) * (1.f / SAMPLER_FADE_BLOCKS);
		gainStep = -1.f / (SAMPLER_FADE_BLOCKS * SAMPLER_BLOCK);
	}
	if(s->wave)
		sampler_playWave(s, strike, f0, gain, gainStep, out);
	else
		sampler_play(s, strike, speed * s->rate * (1.f / REAL_FS), gain, gainStep, out);
	if(s->stop && ++s->stop > SAMPLER_FADE_BLOCKS)
		sampler_rest(s);
	return s->playing;
}
