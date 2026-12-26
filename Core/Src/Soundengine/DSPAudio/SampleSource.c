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
//size bytes at a position of the file (from its first sector), NULL if they aren't there yet
static const uint8_t* sampleSource_bytes(SampleSource* s, const uint32_t pos, const uint32_t size, uint8_t* copy)
{
	const uint32_t headSize = SAMPLE_HEAD_SECTORS * SAMPLE_SECTOR;
	if(pos + size <= headSize)
		return &s->head[pos];
	const uint32_t last = s->base + (pos + size - 1) / SAMPLE_SECTOR - SAMPLE_HEAD_SECTORS;
	if(sampleStream.ready != sampleStream.generation || (int32_t)(sampleStream.written - last) <= 0)
		return NULL;
	if(pos >= headSize)
	{
		const uint32_t first = s->base + pos / SAMPLE_SECTOR - SAMPLE_HEAD_SECTORS;
		sampleStream.consumed = first;
		if(first == last)
			return &sampleStream_ring[first % SAMPLE_RING_SECTORS * SAMPLE_SECTOR + pos % SAMPLE_SECTOR];
	}
	//a frame on both sides of a border
	for(uint32_t i=0;i<size;i++)
	{
		const uint32_t p = pos + i;
		copy[i] = p < headSize ? s->head[p] :
				sampleStream_ring[(s->base + p / SAMPLE_SECTOR - SAMPLE_HEAD_SECTORS) % SAMPLE_RING_SECTORS * SAMPLE_SECTOR + p % SAMPLE_SECTOR];
	}
	return copy;
}
static float sampleSource_value(const uint8_t* p, const uint8_t sampleBytes)
{
	if(sampleBytes == 2)
		return (int16_t)(p[0] | p[1] << 8) * (1.f / 32768.f);
	return (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) * (1.f / 2147483648.f);
}
//the next frame into the history; 0 if it isn't there yet
static uint8_t sampleSource_next(SampleSource* s)
{
	const uint32_t numFrames = sampleStream.numFrames;
	float left = 0.f, right = 0.f;
	if(s->frame >= numFrames && s->loop)
	{
		s->frame = 0;
		if(sampleStream.numSectors > SAMPLE_HEAD_SECTORS)
		{
			s->base += sampleStream.numSectors - SAMPLE_HEAD_SECTORS;
			sampleStream.consumed = s->base;
		}
	}
	if(s->frame < numFrames)
	{
		const uint8_t bytes = sampleStream.sampleBytes;
		const uint8_t size = bytes * sampleStream.channels;
		uint8_t copy[6];
		const uint8_t* p = sampleSource_bytes(s, sampleStream.firstByte + s->frame * size, size, copy);
		if(!p)
			return 0;
		left = sampleSource_value(p, bytes);
		right = sampleStream.channels == 2 ? sampleSource_value(p + bytes, bytes) : left;
	}
	s->frame++;		//(behind the end: silence)
	for(uint8_t i=0;i<3;i++)
	{
		s->history[i][0] = s->history[i+1][0];
		s->history[i][1] = s->history[i+1][1];
	}
	s->history[3][0] = left;
	s->history[3][1] = right;
	return 1;
}
//cubic (Hermite) between [1] and [2]
static float sampleSource_interpolate(SampleSource* s, const uint8_t channel)
{
	const float a = s->history[0][channel], b = s->history[1][channel], c = s->history[2][channel], d = s->history[3][channel];
	const float t = s->phase;
	const float slope = (c - a) * 0.5f;
	const float v = b - c;
	const float w = slope + v;
	const float x = w + v + (d - b) * 0.5f;
	return (((x * t) - (w + x)) * t + slope) * t + b;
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
	s->phase = 0.f;
	memset(s->history, 0, sizeof(s->history));
	for(uint8_t i=0;i<3;i++)
		sampleSource_next(s);	//(in the head)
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
	uint8_t starved = 0;
	for(uint32_t i=0;i<SAMPLE_BLOCK;i++)
	{
		while(s->phase >= 1.f && !starved)
		{
			if(sampleSource_next(s))
				s->phase -= 1.f;
			else
				starved = 1;
		}
		if(starved)
			break;		//goes on from here when the card has caught up
		gain += gainStep;
		const float l = sampleSource_interpolate(s, 0);
		if(right)
		{
			left[i] = gain * l;
			right[i] = gain * sampleSource_interpolate(s, 1);
		}
		else
			left[i] = gain * (sampleStream.channels == 2 ? 0.5f * (l + sampleSource_interpolate(s, 1)) : l);
		s->phase += step;
	}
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
