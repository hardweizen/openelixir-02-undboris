/*
 * WavetableSource.c
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */
#include "Soundengine/DSPAudio/WavetableSource.h"
#include "Soundengine/SampleMemory.h"
#include "Soundengine/config.h"
#include "stm32f7xx_hal.h"
#include <string.h>

#define WAVETABLE_BLOCK		OUTPUT_DMA_SIZE
#define WAVETABLE_FADE_BLOCKS	4			//5.8 ms
#define WAVETABLE_GLIDE		0.1f		//per block: about 15 ms
#define WAVETABLE_MIX_BLOCKS	16			//from one window to the next: at least 23 ms
#define WAVETABLE_SCALE		(1.f / 32768.f)

//------------------------------------------------------------------------------------
void wavetable_setRole(WavetableSource* s, const uint8_t role, const uint8_t value, const float flt)
{
	const float share = flt < 0.f ? 0.f : flt > 1.f ? 1.f : flt;
	switch(role)
	{
	case WAVETABLE_ROLE_NUMBER:	s->number = value < NUM_SAMPLES ? value : NUM_SAMPLES-1;					break;
	case WAVETABLE_ROLE_POSITION:	s->position = share;														break;
	case WAVETABLE_ROLE_LENGTH:	s->length = value < NUM_WAVETABLE_LENGTHS ? value : NUM_WAVETABLE_LENGTHS-1;	break;
	default:																								break;
	}
}
//------------------------------------------------------------------------------------
void wavetable_stop(WavetableSource* s)
{
	if(!s->stop)
		s->stop = 1;
}
void wavetable_rest(WavetableSource* s)
{
	s->playing = 0;
	s->stop = 0;
}
void wavetable_forget(WavetableSource* s)
{
	wavetable_rest(s);
	s->table[0].data = s->table[1].data = NULL;
}
//------------------------------------------------------------------------------------
//cubic (Hermite) between b and c
static inline float wavetable_cubic(const float a, const float b, const float c, const float d, const float t)
{
	const float slope = (c - a) * 0.5f;
	const float v = b - c;
	const float w = slope + v;
	const float x = w + v + (d - b) * 0.5f;
	return (((x * t) - (w + x)) * t + slope) * t + b;
}
//------------------------------------------------------------------------------------
//The window as one cycle without DC. It starts with what follows its end and blends from there into its own start, so
//the cycle closes without a jump
static inline float wavetable_windowFrame(const int16_t* x, const uint32_t i, const uint32_t length, const uint32_t blend, const float blendStep)
{
	if(i >= blend)
		return x[i];
	const float share = (i + 0.5f) * blendStep;
	return share * x[i] + (1.f - share) * x[length + i];
}
static void wavetable_buildTable(WavetableTable* t, const uint32_t blend)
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
					y += wavetable_windowFrame(x, i, length, blend, blendStep);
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
			const float y = wavetable_windowFrame(x, i, length, blend, blendStep);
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
static inline float wavetable_tableValue(const WavetableTable* t, const float phase)
{
	const uint32_t mask = t->size - 1u;
	const float p = (phase + t->turn) * t->size + (t->size - 0.5f);	//a point is the middle of its frames
	const uint32_t i = (uint32_t)p;
	return wavetable_cubic(t->points[(i - 1) & mask], t->points[i & mask], t->points[(i + 1) & mask], t->points[(i + 2) & mask], p - i);
}
//------------------------------------------------------------------------------------
//turns a table to where it resembles the other one most: else their mix would lose the parts that are out of phase
#define ALIGN_SIZE	64
static void wavetable_shrink(const WavetableTable* t, int32_t* to, const uint32_t size)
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
static void wavetable_align(WavetableTable* t, const WavetableTable* to)
{
	int32_t a[ALIGN_SIZE], b[2*ALIGN_SIZE];
	uint32_t size = ALIGN_SIZE;
	if(size > t->size) size = t->size;
	if(size > to->size) size = to->size;
	wavetable_shrink(to, a, size);
	wavetable_shrink(t, b, size);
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
} WavetableWindows;

static uint32_t wavetable_windowStart(const WavetableWindows* w, const uint32_t number)
{
	return w->num > 1 ? number * w->span / (w->num - 1) : 0;
}
static uint8_t wavetable_holds(const WavetableTable* t, const WavetableWindows* w, const uint32_t number)
{
	return t->data == w->data && t->length == w->length && t->from == wavetable_windowStart(w, number);
}
static void wavetable_fill(WavetableTable* t, const WavetableWindows* w, const uint32_t number, const uint32_t size)
{
	t->data = w->data;
	t->length = (uint16_t)w->length;
	t->from = wavetable_windowStart(w, number);
	t->size = (uint16_t)size;
	t->aligned = 0;
	wavetable_buildTable(t, w->blend);
}
//too many points alias, too few are dull. In between it stays as it is, so that vibrato doesn't swap tables all the time
static uint8_t wavetable_sizeFits(const WavetableTable* t, const uint32_t size, const float f0)
{
	return t->size == size || (t->size == size/2 && size * f0 > 0.9f);
}
//One step per block towards the place, at most one table is built or turned. returns the share of the second table to
//move to
static float wavetable_moveWave(WavetableSource* s, const WavetableWindows* w, const uint32_t size, const float f0)
{
	WavetableTable* const t = s->table;
	uint32_t low = (uint32_t)s->place;
	if(low + 1 >= w->num)
		low = w->num > 1 ? w->num - 2 : 0;
	const uint32_t high = w->num > 1 ? low + 1 : 0;
	const float share = s->place - low;

	const uint8_t loud = s->mix > 0.5f;
	for(uint8_t i=0;i<2;i++)
	{
		//the note has moved
		WavetableTable* const x = &t[i ? !loud : loud];
		if(!x->data || wavetable_sizeFits(x, size, f0))
			continue;
		x->size = (uint16_t)size;
		wavetable_buildTable(x, w->blend);
		return s->mix;
	}
	for(uint8_t i=0;i<2;i++)
	{
		//both hold what they should
		if(t[!i].aligned && t[i].aligned && wavetable_holds(&t[i], w, low) && wavetable_holds(&t[!i], w, high))
			return i ? 1.f - share : share;
	}
	//only one of them, or none: it has to play alone before the other one can change
	uint8_t keep = loud, other = share < 0.5f ? 0 : 1;	//to build: 0 low, 1 high
	for(uint8_t i=0;i<2;i++)
	{
		const uint8_t x = i ? !loud : loud;
		if(!t[x].aligned)
			continue;
		const uint8_t isLow = wavetable_holds(&t[x], w, low);
		if(isLow || wavetable_holds(&t[x], w, high))
		{
			keep = x;
			other = isLow;
			break;
		}
	}
	if(s->mix == keep && w->num > 1)
	{
		const uint32_t number = other ? high : low;
		if(!wavetable_holds(&t[!keep], w, number))
			wavetable_fill(&t[!keep], w, number, size);
		else if(!t[!keep].aligned)
		{
			//those of a ready-made wavetable are meant to be in phase
			if(s->cycle)
			{
				t[!keep].turn = t[keep].turn;
				t[!keep].aligned = 1;
			}
			else
				wavetable_align(&t[!keep], &t[keep]);
		}
	}
	return keep;
}
//------------------------------------------------------------------------------------
static void wavetable_play(WavetableSource* s, const uint8_t strike, const float f0, float gain, const float gainStep, float* out)
{
	WavetableWindows w = { .data = s->data, .length = s->cycle ? s->cycle : 256u << s->length };
	if(w.length > s->numFrames)
		w.length = s->numFrames;		//a single cycle
	w.blend = s->cycle ? 0 : w.length / 8;	//(the cycles of a ready-made wavetable are closed)
	if(w.blend > s->numFrames - w.length)
		w.blend = s->numFrames - w.length;
	w.span = s->numFrames - w.length - w.blend;
	w.num = 1 + (w.span + w.length - 1) / w.length;
	uint32_t size = WAVETABLE_TABLE_SIZE;
	while(size > 4 && (size * f0 > 1.f || size > w.length))
		size >>= 1;

	const float goal = s->position * (w.num - 1);
	const float way = goal - s->place;
	if(strike || (way < 0.001f && way > -0.001f) || s->place > w.num - 1)
		s->place = goal;
	else
		s->place += WAVETABLE_GLIDE * way;
	float mix;
	if(strike)
	{
		//the nearest window alone, the other one follows
		const uint32_t number = (uint32_t)(goal + 0.5f);
		const uint8_t i = wavetable_holds(&s->table[1], &w, number);
		WavetableTable* const t = &s->table[i];
		if(!wavetable_holds(t, &w, number) || t->size != size)
		{
			wavetable_fill(t, &w, number, size);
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
		mix = wavetable_moveWave(s, &w, size, f0);

	//to the new mix, over one cycle at least
	const float most = f0 < 1.f / (WAVETABLE_MIX_BLOCKS * WAVETABLE_BLOCK) ? f0 * WAVETABLE_BLOCK : 1.f / WAVETABLE_MIX_BLOCKS;
	if(mix > s->mix + most) mix = s->mix + most;
	if(mix < s->mix - most) mix = s->mix - most;
	const float mixStep = (mix - s->mix) * (1.f / WAVETABLE_BLOCK);
	float phase = s->phase;
	if(mix == s->mix && (mix == 0.f || mix == 1.f))
	{
		const WavetableTable* const t = &s->table[mix == 1.f];
		for(uint32_t i=0;i<WAVETABLE_BLOCK;i++)
		{
			gain += gainStep;
			out[i] = wavetable_tableValue(t, phase) * (WAVETABLE_SCALE * gain);
			phase += f0;
			if(phase >= 1.f) phase -= 1.f;
		}
	}
	else
	{
		float share = s->mix;
		for(uint32_t i=0;i<WAVETABLE_BLOCK;i++)
		{
			gain += gainStep;
			share += mixStep;
			const float y = wavetable_tableValue(&s->table[0], phase);
			out[i] = (y + share * (wavetable_tableValue(&s->table[1], phase) - y)) * (WAVETABLE_SCALE * gain);
			phase += f0;
			if(phase >= 1.f) phase -= 1.f;
		}
	}
	s->mix = mix;
	s->phase = phase;
}
//------------------------------------------------------------------------------------
uint8_t wavetable_render(WavetableSource* s, const uint8_t strike, const float f0, float* out)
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
			s->cycle = sample.cycle;
		}
	}
	if(!s->playing)
	{
		s->stop = 0;
		memset(out, 0, WAVETABLE_BLOCK * sizeof(float));
		return 0;
	}
	float gain = 1.f, gainStep = 0.f;
	if(s->stop)
	{
		gain = 1.f - (s->stop - 1) * (1.f / WAVETABLE_FADE_BLOCKS);
		gainStep = -1.f / (WAVETABLE_FADE_BLOCKS * WAVETABLE_BLOCK);
	}
	wavetable_play(s, strike, f0, gain, gainStep, out);
	if(s->stop && ++s->stop > WAVETABLE_FADE_BLOCKS)
		wavetable_rest(s);
	return s->playing;
}
