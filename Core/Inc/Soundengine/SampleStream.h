/*
 * SampleStream.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * The card's side of the engine "stream": the list of WAV files in the folder "streams" and the
 * stream of the one file that plays. The main loop reads it by DMA into a ring of sectors, the
 * voice (DSPAudio/SampleSource.h) takes them out when it is rendered. The start of the file is not in
 * the ring but in the voice, so that a hit never waits for the card.
 */
#ifndef SAMPLESTREAM_H_
#define SAMPLESTREAM_H_

#include <stdint.h>
#include "Soundengine/WavFile.h"

#define SAMPLE_SECTOR			512
#define SAMPLE_HEAD_SECTORS		5		//in the voice: 29 ms mono, 14 ms stereo (16 bit)
#define SAMPLE_RING_SECTORS		16		//power of 2. 92 ms mono, 46 ms stereo

typedef struct
{
	//the file, set while nothing plays
	uint32_t numFrames;
	uint32_t numSectors;		//from the one with the first frame to the one with the last
	uint16_t firstByte;			//of the first frame in its sector
	uint8_t channels;
	uint8_t sampleBytes;		//2 or 3
	float rate;					//Hz

	//The sectors behind the head in the order they are played (a loop goes on with the first one
	//again): the main loop counts those it has written, the voice those it doesn't need any more.
	//The voice starts over with a new generation, the ring is valid when the main loop has caught up
	volatile uint32_t generation;
	volatile uint32_t consumed;
	volatile uint32_t ready;
	volatile uint32_t written;
	volatile uint8_t loop;
} SampleStream;

extern SampleStream sampleStream;
extern uint8_t sampleStream_ring[SAMPLE_RING_SECTORS * SAMPLE_SECTOR];

typedef struct
{
	uint32_t waitPeakUs;		//longest time from the start of a read until its data is there
	uint32_t lowest;			//fewest sectors in the ring while playing
	uint32_t gaps;				//times the voice had no data
	uint32_t errors;
} SampleStreamStats;
extern volatile SampleStreamStats sampleStream_stats;
void sampleStream_resetStats(void);

/** the card is mounted: list its files */
void sampleStream_scan(void);
/** Ends the stream. Until the next sampleStream_scan its list and ring are free for something else (loading samples) */
WavName* sampleStream_lend(void);
/** main loop: loads the file the voice wants and keeps the ring full. Never waits for the card while a file plays */
void sampleStream_task(void);
/** before any other access to the card: ends the read that is running and fills up the ring */
void sampleStream_yieldCard(void);
/** a sample is playing: no autosave now */
uint8_t sampleStream_isPlaying(void);
/** the voice slot that plays samples: only one can, the first with this engine. NUM_VOICE_SLOTS: none */
uint8_t sampleStream_slot(void);
/** file name without ".WAV", or why it can't be played (up to 10 characters) */
void sampleStream_name(const uint8_t number, char* buf);

#endif /* SAMPLESTREAM_H_ */
