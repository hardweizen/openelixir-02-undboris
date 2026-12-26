/*
 * SampleSource.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * Sound source of the engine "stream": plays a WAV file from the card, see SampleStream.h.
 */
#ifndef SAMPLESOURCE_H_
#define SAMPLESOURCE_H_

#include <stdint.h>
#include "Soundengine/SampleStream.h"

enum SampleTrigger { SAMPLE_TRIGGER_NEW, SAMPLE_TRIGGER_RUN, NUM_SAMPLE_TRIGGERS };

//role parameters (slot_rolePar): part of the kit format
#define SAMPLE_ROLE_NUMBER	1
#define SAMPLE_ROLE_LOOP	2
#define SAMPLE_ROLE_TRIGGER	3

#define SAMPLE_NONE			0xff

typedef struct
{
	volatile uint8_t number;	//settings
	volatile uint8_t run;		//enum SampleTrigger
	volatile uint8_t loop;
	volatile uint8_t wanted;	//the file of the last hit
	volatile uint8_t loaded;	//the file head and sampleStream belong to, SAMPLE_NONE
	volatile uint8_t failed;	//this one can't be played, SAMPLE_NONE
	volatile uint8_t playing;
	volatile uint8_t waiting;	//hit, but the file isn't there yet: blocks until it is given up
	volatile uint8_t stop;		//fade out
	uint8_t starved;			//no data in the last block
	uint32_t frame;				//the next one to read
	uint32_t base;				//count of the first sector behind the head in this pass of a loop
	float phase;				//between history[][1] and [2]
	float history[2][4];		//of each channel
	//the right channel's share of the voice
	float filter[4];			//s1, s2, a, b
	float declick, lastOut;
	int16_t heldRight;			//sample rate reduction: its last sample
	uint8_t head[SAMPLE_HEAD_SECTORS * SAMPLE_SECTOR] __attribute__((aligned(4)));
} SampleSource;

void sampleSource_init(SampleSource* s);
/** this slot has got the engine: the others with it fall silent, the stream belongs to one voice */
void sampleSource_takeOver(const uint8_t slot);
/** a setting (SAMPLE_ROLE_...) as it is stored in the kit */
void sampleSource_setRole(SampleSource* s, const uint8_t role, const uint8_t value);
/** a hit: returns 0 if it doesn't start the sample (velocity 0 stops it, "run" lets it go on) */
uint8_t sampleSource_trigger(SampleSource* s, const uint8_t vel);
/** the amp envelope has closed */
void sampleSource_rest(SampleSource* s);
/** one block. speed: 1 = as recorded. right: only for a stereo file, NULL mixes it to mono. returns 0 when nothing plays any more */
uint8_t sampleSource_render(SampleSource* s, const uint8_t strike, const float speed, float* left, float* right);

/** stops the stream or the looped sample of a track (muted) / of all tracks (sequencer stopped) with a short fade */
void sampleSource_stopTrack(const uint8_t track);
void sampleSource_stopAll(void);

#endif /* SAMPLESOURCE_H_ */
