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
	case WAVETABLE_ROLE_NUMBER:	s->number = value < NUM_WAVETABLES ? value : NUM_WAVETABLES-1;					break;
	case WAVETABLE_ROLE_POSITION:	s->position = share;														break;
	case WAVETABLE_ROLE_LENGTH:	s->length = value < NUM_WAVETABLE_LENGTHS ? value : NUM_WAVETABLE_LENGTHS-1;	break;
	case WAVETABLE_ROLE_SUB:	s->sub = share;																break;
	case WAVETABLE_ROLE_SHAPE:	s->shape = value < NUM_WAVETABLE_SHAPES ? value : NUM_WAVETABLE_SHAPES-1;	break;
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
//The sub octave: its share grows at the expense of the wavetable, so the sum stays within the range
#define SUB_PEAK		0.15f		//of the triangle, a cycle
#define SUB_BIAS		0.15f
#define SUB_DC			0.11194f	//of the clipped triangle
typedef struct
{
	float phase;
	float gain, gainStep;
	float mix, mixStep;
} WavetableSub;

//rises fast and falls slowly, from 0 at the phase 0
static inline float wavetable_triangle(const float phase)
{
	if(phase < SUB_PEAK)
		return phase * (1.f / SUB_PEAK);
	if(phase < 1.f - SUB_PEAK)
		return 1.f - (phase - SUB_PEAK) * (1.f / (0.5f - SUB_PEAK));
	return (phase - 1.f) * (1.f / SUB_PEAK);
}
//soft clipping, reaches 1 at 1.5
static inline float wavetable_clip(const float x)
{
	return x - (4.f / 27.f) * x * x * x;
}
static void wavetable_addSub(WavetableSource* s, const WavetableSub* sub, const float f, float* restrict out)
{
	const float level = s->lastSub, levelStep = (s->sub - level) * (1.f / WAVETABLE_BLOCK);
	const float norm = 1.f / (1.f + level), normStep = (1.f / (1.f + s->sub) - norm) * (1.f / WAVETABLE_BLOCK);
	const uint8_t oneTable = sub->mixStep == 0.f && (sub->mix == 0.f || sub->mix == 1.f);
	const WavetableTable* const t = &s->table[oneTable && sub->mix == 1.f];
	uint8_t shape = level > 0.f ? s->subShape : s->shape;
	float phase = sub->phase;
	for(uint32_t i=0;i<WAVETABLE_BLOCK;i++)
	{
		float y;
		if(shape == WAVETABLE_SHAPE_WAVE)
		{
			y = wavetable_tableValue(t, phase + s->origin);
			if(!oneTable)
				y += (sub->mix + sub->mixStep * i) * (wavetable_tableValue(&s->table[1], phase + s->origin) - y);
			y *= WAVETABLE_SCALE;
		}
		else
		{
			y = wavetable_triangle(phase);
			if(shape == WAVETABLE_SHAPE_TRIANGLE)
				y = wavetable_clip(1.3f * y + SUB_BIAS) - SUB_DC;
			else
			{
				y *= 4.f;
				y = wavetable_clip(y > 1.5f ? 1.5f : y < -1.5f ? -1.5f : y);
			}
		}
		const float gain = sub->gain + sub->gainStep * (i + 1);
		out[i] = (out[i] + (level + levelStep * i) * gain * y) * (norm + normStep * i);
		phase += f;
		if(phase >= 1.f)
		{
			phase -= 1.f;
			shape = s->shape;		//changes at the start of a cycle, where all are near 0
		}
	}
	s->lastSub = s->sub;
	s->subShape = shape;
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
		s->phase = 0.f;
		s->origin = t->turn > 0.f ? 1.f - t->turn : 0.f;	//always from the start of the window
		s->lastSub = s->sub;
		s->subShape = s->shape;
		s->mix = mix = i;
	}
	else
		mix = wavetable_moveWave(s, &w, size, f0);

	//to the new mix, over one cycle at least
	const float most = f0 < 1.f / (WAVETABLE_MIX_BLOCKS * WAVETABLE_BLOCK) ? f0 * WAVETABLE_BLOCK : 1.f / WAVETABLE_MIX_BLOCKS;
	if(mix > s->mix + most) mix = s->mix + most;
	if(mix < s->mix - most) mix = s->mix - most;
	const float mixStep = (mix - s->mix) * (1.f / WAVETABLE_BLOCK);
	WavetableSub sub = { .phase = s->phase, .gain = gain, .gainStep = gainStep, .mix = s->mix, .mixStep = mixStep };
	float phase = 2.f * s->phase + s->origin;	//(up to 3: the tables go round)
	if(mix == s->mix && (mix == 0.f || mix == 1.f))
	{
		const WavetableTable* const t = &s->table[mix == 1.f];
		for(uint32_t i=0;i<WAVETABLE_BLOCK;i++)
		{
			gain += gainStep;
			out[i] = wavetable_tableValue(t, phase) * (WAVETABLE_SCALE * gain);
			phase += f0;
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
		}
	}
	if(s->sub > 0.f || s->lastSub > 0.f)
		wavetable_addSub(s, &sub, 0.5f * f0, out);
	s->mix = mix;
	s->phase += (0.5f * WAVETABLE_BLOCK) * f0;
	s->phase -= (int32_t)s->phase;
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
