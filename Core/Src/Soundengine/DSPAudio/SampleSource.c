/*
 * SampleSource.c
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */
#include "Soundengine/DSPAudio/SampleSource.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/config.h"
#include <string.h>

#define SAMPLE_BLOCK		OUTPUT_DMA_SIZE
#define SAMPLE_MAX_STEP		4.f		//frames per output sample: two octaves up
#define SAMPLE_WAIT_BLOCKS	138		//0.2 s to load a file after a hit
#define SAMPLE_FADE_BLOCKS	4		//5.8 ms
#define SAMPLE_RUN_REST		0.1f	//s. "run": this close to its end a step starts it again, else a loop as long as
									//the pattern would leave out every second pass

//------------------------------------------------------------------------------------
void sampleSource_init(SampleSource* s)
{
	s->loaded = s->failed = s->wanted = SAMPLE_NONE;
}
//------------------------------------------------------------------------------------
void sampleSource_takeOver(const uint8_t slot)
{
	for(uint8_t i=0;i<NUM_VOICE_SLOTS;i++)
	{
		if(i == slot || voiceSlots[i].engine != ENGINE_STREAM)
			continue;
		SampleSource* s = &voiceSlots[i].u.shard.e.sample;
		s->playing = s->waiting = 0;
		s->loaded = SAMPLE_NONE;
	}
}
//------------------------------------------------------------------------------------
void sampleSource_setRole(SampleSource* s, const uint8_t role, const uint8_t value)
{
	switch(role)
	{
	case SAMPLE_ROLE_NUMBER:	s->number = value < NUM_SAMPLES ? value : NUM_SAMPLES-1;	break;
	case SAMPLE_ROLE_LOOP:		s->loop = value != 0;		break;
	case SAMPLE_ROLE_TRIGGER:	s->run = value != 0;		break;
	default:												break;
	}
}
//------------------------------------------------------------------------------------
//the ring starts over behind the head
static void sampleSource_rewind(void)
{
	sampleStream.consumed = 0;
	sampleStream.generation++;
}
static void sampleSource_end(SampleSource* s)
{
	s->playing = 0;
	s->stop = 0;
	sampleSource_rewind();	//the main loop fills it for the next hit
}
//------------------------------------------------------------------------------------
uint8_t sampleSource_trigger(SampleSource* s, const uint8_t vel)
{
	if(vel == 0)
	{
		s->stop = 1;
		return 0;
	}
	if(s->run && s->playing && !s->stop && s->number == s->loaded
			&& (s->loop || s->frame + (uint32_t)(SAMPLE_RUN_REST * sampleStream.rate) < sampleStream.numFrames))
		return 0;
	s->wanted = s->number;
	s->stop = 0;
	return 1;
}
//------------------------------------------------------------------------------------
void sampleSource_rest(SampleSource* s)
{
	s->waiting = 0;
	if(s->playing)
		sampleSource_end(s);
}
//------------------------------------------------------------------------------------
//The next frame: returns how many follow it there without a break, 0 if they aren't there yet. copy: for a frame on
//both sides of a border, 6 bytes
static uint32_t sampleSource_find(SampleSource* s, const uint8_t** data, uint8_t* copy)
{
	static const uint8_t silence[6];
	const uint32_t numFrames = sampleStream.numFrames;
	if(s->frame >= numFrames)
	{
		if(!s->loop)
		{
			*data = silence;
			return 1;
		}
		s->frame = 0;
		if(sampleStream.numSectors > SAMPLE_HEAD_SECTORS)
		{
			s->base += sampleStream.numSectors - SAMPLE_HEAD_SECTORS;
			sampleStream.consumed = s->base;
		}
	}
	const uint32_t headSize = SAMPLE_HEAD_SECTORS * SAMPLE_SECTOR;
	const uint32_t size = sampleStream.sampleBytes * sampleStream.channels;
	const uint32_t pos = sampleStream.firstByte + s->frame * size;
	uint32_t num;
	if(pos + size <= headSize)
	{
		*data = &s->head[pos];
		num = (headSize - pos) / size;
	}
	else
	{
		const uint32_t last = s->base + (pos + size - 1) / SAMPLE_SECTOR - SAMPLE_HEAD_SECTORS;
		if(sampleStream.ready != sampleStream.generation || (int32_t)(sampleStream.written - last) <= 0)
			return 0;
		const uint32_t first = s->base + pos / SAMPLE_SECTOR - SAMPLE_HEAD_SECTORS;
		if(pos >= headSize)
			sampleStream.consumed = first;
		if(first == last)
		{
			*data = &sampleStream_ring[first % SAMPLE_RING_SECTORS * SAMPLE_SECTOR + pos % SAMPLE_SECTOR];
			num = (SAMPLE_SECTOR - pos % SAMPLE_SECTOR) / size;
		}
		else
		{
			for(uint32_t i=0;i<size;i++)
			{
				const uint32_t p = pos + i;
				copy[i] = p < headSize ? s->head[p] :
						sampleStream_ring[(s->base + p / SAMPLE_SECTOR - SAMPLE_HEAD_SECTORS) % SAMPLE_RING_SECTORS * SAMPLE_SECTOR + p % SAMPLE_SECTOR];
			}
			*data = copy;
			num = 1;
		}
	}
	return num < numFrames - s->frame ? num : numFrames - s->frame;
}
static inline float sampleSource_value(const uint8_t* p, const uint8_t sampleBytes)
{
	if(sampleBytes == 2)
	{
		int16_t x;
		memcpy(&x, p, 2);
		return x * (1.f / 32768.f);
	}
	return (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) * (1.f / 2147483648.f);
}
//------------------------------------------------------------------------------------
//the next frames into one block, cubic (Hermite) between the frames b and c. returns 0 if the card is late: goes on from
//there in the next block. Inlined for each format
static inline __attribute__((always_inline)) uint8_t sampleSource_play(SampleSource* s, const float step, float gain, const float gainStep,
		float* left, float* right, const uint8_t channels, const uint8_t bytes)
{
	float h[2][4];
	memcpy(h, s->history, sizeof(h));
	float t = s->phase;
	const uint8_t* data = NULL;
	uint8_t copy[6];
	uint32_t num = 0;
	uint8_t inTime = 1;
	for(uint32_t i=0;i<SAMPLE_BLOCK;i++)
	{
		while(t >= 1.f)
		{
			if(num == 0)
			{
				num = sampleSource_find(s, &data, copy);
				if(num == 0)
				{
					inTime = 0;
					goto late;
				}
			}
			for(uint32_t c=0;c<channels;c++)
			{
				h[c][0] = h[c][1];
				h[c][1] = h[c][2];
				h[c][2] = h[c][3];
				h[c][3] = sampleSource_value(data + c * bytes, bytes);
			}
			data += channels * bytes;
			num--;
			s->frame++;
			t -= 1.f;
		}
		gain += gainStep;
		float y[2];
		for(uint32_t c=0;c<channels;c++)
		{
			const float slope = (h[c][2] - h[c][0]) * 0.5f;
			const float v = h[c][1] - h[c][2];
			const float w = slope + v;
			const float x = w + v + (h[c][3] - h[c][1]) * 0.5f;
			y[c] = (((x * t) - (w + x)) * t + slope) * t + h[c][1];
		}
		if(channels == 1)
			left[i] = gain * y[0];
		else if(right)
		{
			left[i] = gain * y[0];
			right[i] = gain * y[1];
		}
		else
			left[i] = gain * 0.5f * (y[0] + y[1]);
		t += step;
	}
late:
	s->phase = t;
	memcpy(s->history, h, sizeof(h));
	return inTime;
}
//------------------------------------------------------------------------------------
static void sampleSource_start(SampleSource* s)
{
	if(s->playing || sampleStream.consumed != 0)
		sampleSource_rewind();
	s->stop = 0;
	s->starved = 0;
	s->frame = 0;
	s->base = 0;
	s->phase = 3.f;			//the first three frames come first (in the head)
	memset(s->history, 0, sizeof(s->history));
	s->playing = 1;
}
//------------------------------------------------------------------------------------
uint8_t sampleSource_render(SampleSource* s, const uint8_t strike, const float speed, float* left, float* right)
{
	memset(left, 0, SAMPLE_BLOCK * sizeof(float));
	if(right)
		memset(right, 0, SAMPLE_BLOCK * sizeof(float));

	if(strike)
		s->waiting = SAMPLE_WAIT_BLOCKS;
	if(s->waiting)
	{
		if(s->stop || s->failed == s->wanted)
			s->waiting = 0;
		else if(s->loaded == s->wanted)
		{
			s->waiting = 0;
			sampleSource_start(s);
		}
		else
		{
			//another file than the one that plays
			if(s->playing)
				sampleSource_end(s);
			s->waiting--;
			return s->waiting != 0;
		}
	}
	if(!s->playing)
	{
		s->stop = 0;
		return 0;
	}
	sampleStream.loop = s->loop;

	float step = speed * sampleStream.rate * (1.f / REAL_FS);
	if(!(step < SAMPLE_MAX_STEP)) step = SAMPLE_MAX_STEP;
	float gain = 1.f, gainStep = 0.f;
	if(s->stop)
	{
		gain = 1.f - (s->stop - 1) * (1.f / SAMPLE_FADE_BLOCKS);
		gainStep = -1.f / (SAMPLE_FADE_BLOCKS * SAMPLE_BLOCK);
	}
	uint8_t inTime;
	if(sampleStream.sampleBytes == 2)
		inTime = sampleStream.channels == 2 ? sampleSource_play(s, step, gain, gainStep, left, right, 2, 2) :
				sampleSource_play(s, step, gain, gainStep, left, right, 1, 2);
	else
		inTime = sampleStream.channels == 2 ? sampleSource_play(s, step, gain, gainStep, left, right, 2, 3) :
				sampleSource_play(s, step, gain, gainStep, left, right, 1, 3);
	const uint8_t starved = !inTime;
	if(starved && !s->starved)
		sampleStream_stats.gaps++;
	s->starved = starved;

	//how close it was, except where the file ends
	const uint32_t sector = (sampleStream.firstByte + s->frame * sampleStream.sampleBytes * sampleStream.channels) / SAMPLE_SECTOR;
	if(sector >= SAMPLE_HEAD_SECTORS && (s->loop ? sampleStream.numSectors > 2*SAMPLE_RING_SECTORS : sector + SAMPLE_RING_SECTORS < sampleStream.numSectors))
	{
		const uint32_t filled = sampleStream.ready == sampleStream.generation ? sampleStream.written - sampleStream.consumed : 0;
		if(filled < sampleStream_stats.lowest)
			sampleStream_stats.lowest = filled;
	}

	if((s->stop && ++s->stop > SAMPLE_FADE_BLOCKS) || s->frame >= sampleStream.numFrames + 3)
		sampleSource_end(s);
	return s->playing;
}
//------------------------------------------------------------------------------------
void sampleSource_stopTrack(const uint8_t track)
{
	const uint8_t slot = track < NUM_VOICE_SLOTS ? track : NUM_VOICE_SLOTS-1;
	if(voiceSlots[slot].engine == ENGINE_SAMPLE)
	{
		//one that plays once ends by itself
		SamplerSource* const sampler = &voiceSlots[slot].u.shard.e.sampler;
		if(sampler->loop != SAMPLER_ONCE)
			sampler_stop(sampler);
		return;
	}
	if(voiceSlots[slot].engine != ENGINE_STREAM)
		return;
	SampleSource* s = &voiceSlots[slot].u.shard.e.sample;
	if(!s->stop)
		s->stop = 1;
}
void sampleSource_stopAll(void)
{
	for(uint8_t i=0;i<NUM_VOICE_SLOTS;i++)
		sampleSource_stopTrack(i);
}
