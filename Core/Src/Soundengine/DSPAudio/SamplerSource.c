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
#define SAMPLER_GLIDE		0.1f		//per block: about 15 ms
#define SAMPLER_MIX_BLOCKS	16			//from one window to the next: at least 23 ms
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
	const float p = (phase + t->turn) * t->size + (t->size - 0.5f);	//a point is the middle of its frames
	const uint32_t i = (uint32_t)p;
	return sampler_cubic(t->points[(i - 1) & mask], t->points[i & mask], t->points[(i + 1) & mask], t->points[(i + 2) & mask], p - i);
}
//------------------------------------------------------------------------------------
//turns a table to where it resembles the other one most: else their mix would lose the parts that are out of phase
#define ALIGN_SIZE	64
static void sampler_shrink(const SamplerTable* t, int32_t* to, const uint32_t size)
{
	const uint32_t num = t->size / size;
	const int16_t* x = t->points;
	for(uint32_t n=0;n<size;n++)
	{
		int32_t sum = 0;
		for(uint32_t i=0;i<num;i++)
			sum += *x++;
		to[n] = sum / (int32_t)(8 * num);		//so that ALIGN_SIZE products fit
	}
}
static void sampler_align(SamplerTable* t, const SamplerTable* to)
{
	int32_t a[ALIGN_SIZE], b[2*ALIGN_SIZE];
	uint32_t size = ALIGN_SIZE;
	if(size > t->size) size = t->size;
	if(size > to->size) size = to->size;
	sampler_shrink(to, a, size);
	sampler_shrink(t, b, size);
	memcpy(&b[size], b, size * sizeof(b[0]));
	int32_t like[ALIGN_SIZE];
	uint32_t best = 0;
	for(uint32_t lag=0;lag<size;lag++)
	{
		int32_t sum = 0;
		for(uint32_t i=0;i<size;i+=4)
			sum += a[i] * b[lag+i] + a[i+1] * b[lag+i+1] + a[i+2] * b[lag+i+2] + a[i+3] * b[lag+i+3];
		like[lag] = sum;
		if(sum > like[best])
			best = lag;
	}
	//the top of a parabola through the best one and its neighbours
	const float before = like[(best + size - 1) % size], behind = like[(best + 1) % size];
	const float bend = before - 2.f * like[best] + behind;
	const float turn = to->turn + (best + (bend < 0.f ? 0.5f * (before - behind) / bend : 0.f)) / size;
	t->turn = turn - (int32_t)turn;
	if(t->turn < 0.f) t->turn += 1.f;
	t->aligned = 1;
}
//------------------------------------------------------------------------------------
typedef struct
{
	const int16_t* data;
	uint32_t length, blend, span;	//span: frames between the first and the last window
	uint32_t num;
} SamplerWindows;

static uint32_t sampler_windowStart(const SamplerWindows* w, const uint32_t number)
{
	return w->num > 1 ? number * w->span / (w->num - 1) : 0;
}
static uint8_t sampler_holds(const SamplerTable* t, const SamplerWindows* w, const uint32_t number)
{
	return t->data == w->data && t->length == w->length && t->from == sampler_windowStart(w, number);
}
static void sampler_fill(SamplerTable* t, const SamplerWindows* w, const uint32_t number, const uint32_t size)
{
	t->data = w->data;
	t->length = (uint16_t)w->length;
	t->from = sampler_windowStart(w, number);
	t->size = (uint16_t)size;
	t->aligned = 0;
	sampler_buildTable(t, w->blend);
}
//too many points alias, too few are dull. In between it stays as it is, so that vibrato doesn't swap tables all the time
static uint8_t sampler_sizeFits(const SamplerTable* t, const uint32_t size, const float f0)
{
	return t->size == size || (t->size == size/2 && size * f0 > 0.9f);
}
//One step per block towards the place, at most one table is built or turned. returns the share of the second table to
//move to
static float sampler_moveWave(SamplerSource* s, const SamplerWindows* w, const uint32_t size, const float f0)
{
	SamplerTable* const t = s->table;
	uint32_t low = (uint32_t)s->place;
	if(low + 1 >= w->num)
		low = w->num > 1 ? w->num - 2 : 0;
	const uint32_t high = w->num > 1 ? low + 1 : 0;
	const float share = s->place - low;

	const uint8_t loud = s->mix > 0.5f;
	for(uint8_t i=0;i<2;i++)
	{
		//the note has moved
		SamplerTable* const x = &t[i ? !loud : loud];
		if(!x->data || sampler_sizeFits(x, size, f0))
			continue;
		x->size = (uint16_t)size;
		sampler_buildTable(x, w->blend);
		return s->mix;
	}
	for(uint8_t i=0;i<2;i++)
	{
		//both hold what they should
		if(t[!i].aligned && t[i].aligned && sampler_holds(&t[i], w, low) && sampler_holds(&t[!i], w, high))
			return i ? 1.f - share : share;
	}
	//only one of them, or none: it has to play alone before the other one can change
	uint8_t keep = loud, other = share < 0.5f ? 0 : 1;	//to build: 0 low, 1 high
	for(uint8_t i=0;i<2;i++)
	{
		const uint8_t x = i ? !loud : loud;
		if(!t[x].aligned)
			continue;
		const uint8_t isLow = sampler_holds(&t[x], w, low);
		if(isLow || sampler_holds(&t[x], w, high))
		{
			keep = x;
			other = isLow;
			break;
		}
	}
	if(s->mix == keep && w->num > 1)
	{
		const uint32_t number = other ? high : low;
		if(!sampler_holds(&t[!keep], w, number))
			sampler_fill(&t[!keep], w, number, size);
		else if(!t[!keep].aligned)
			sampler_align(&t[!keep], &t[keep]);
	}
	return keep;
}
//------------------------------------------------------------------------------------
static void sampler_playWave(SamplerSource* s, const uint8_t strike, const float f0, float gain, const float gainStep, float* out)
{
	SamplerWindows w = { .data = s->data, .length = 256u << s->length };
	if(w.length > s->numFrames)
		w.length = s->numFrames;		//a single cycle
	w.blend = w.length / 8;
	if(w.blend > s->numFrames - w.length)
		w.blend = s->numFrames - w.length;
	w.span = s->numFrames - w.length - w.blend;
	w.num = 1 + (w.span + w.length - 1) / w.length;
	uint32_t size = SAMPLER_TABLE_SIZE;
	while(size > 4 && (size * f0 > 1.f || size > w.length))
		size >>= 1;

	const float goal = s->start * (w.num - 1);
	const float way = goal - s->place;
	if(strike || (way < 0.001f && way > -0.001f) || s->place > w.num - 1)
		s->place = goal;
	else
		s->place += SAMPLER_GLIDE * way;
	float mix;
	if(strike)
	{
		//the nearest window alone, the other one follows
		const uint32_t number = (uint32_t)(goal + 0.5f);
		const uint8_t i = sampler_holds(&s->table[1], &w, number);
		SamplerTable* const t = &s->table[i];
		if(!sampler_holds(t, &w, number) || t->size != size)
		{
			sampler_fill(t, &w, number, size);
			t->turn = 0.f;
			s->table[!i].aligned = 0;
		}
		t->aligned = 1;
		if(!s->table[!i].data)
			s->table[!i].size = (uint16_t)size;
		s->phase = t->turn > 0.f ? 1.f - t->turn : 0.f;		//always from the start of the window
		s->mix = mix = i;
	}
	else
		mix = sampler_moveWave(s, &w, size, f0);

	//to the new mix, over one cycle at least
	const float most = f0 < 1.f / (SAMPLER_MIX_BLOCKS * SAMPLER_BLOCK) ? f0 * SAMPLER_BLOCK : 1.f / SAMPLER_MIX_BLOCKS;
	if(mix > s->mix + most) mix = s->mix + most;
	if(mix < s->mix - most) mix = s->mix - most;
	const float mixStep = (mix - s->mix) * (1.f / SAMPLER_BLOCK);
	float phase = s->phase;
	if(mix == s->mix && (mix == 0.f || mix == 1.f))
	{
		const SamplerTable* const t = &s->table[mix == 1.f];
		for(uint32_t i=0;i<SAMPLER_BLOCK;i++)
		{
			gain += gainStep;
			out[i] = sampler_tableValue(t, phase) * (SAMPLER_SCALE * gain);
			phase += f0;
			if(phase >= 1.f) phase -= 1.f;
		}
	}
	else
	{
		float share = s->mix;
		for(uint32_t i=0;i<SAMPLER_BLOCK;i++)
		{
			gain += gainStep;
			share += mixStep;
			const float y = sampler_tableValue(&s->table[0], phase);
			out[i] = (y + share * (sampler_tableValue(&s->table[1], phase) - y)) * (SAMPLER_SCALE * gain);
			phase += f0;
			if(phase >= 1.f) phase -= 1.f;
		}
	}
	s->mix = mix;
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
