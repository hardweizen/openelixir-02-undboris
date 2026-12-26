/*
 * SamplerSource.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * Sound source of the engine "sample": plays a short sample from the flash (SampleMemory.h), once,
 * looped, or a small window of it as a wavetable.
 *
 * Wavetable: one window is one cycle of the played note. It is averaged down to a table of about as many
 * points as the cycle has output samples, so high notes don't alias. The sample is divided into such windows
 * side by side, and a place between two of them is a mix of both, each turned in phase to fit the other. So
 * the sound moves smoothly through the sample, however long it is.
 */
#ifndef SAMPLERSOURCE_H_
#define SAMPLERSOURCE_H_

#include <stdint.h>

enum SamplerLoop { SAMPLER_ONCE, SAMPLER_LOOP, SAMPLER_WAVE, NUM_SAMPLER_LOOPS };

//role parameters (slot_rolePar): part of the kit format
#define SAMPLER_ROLE_NUMBER	1
#define SAMPLER_ROLE_LOOP	2
#define SAMPLER_ROLE_START	3
#define SAMPLER_ROLE_END	4
#define SAMPLER_ROLE_LENGTH	5

#define NUM_SAMPLER_LENGTHS	4		//256 << value samples
#define SAMPLER_TABLE_SIZE	512		//power of 2

typedef struct
{
	const int16_t* data;		//of the sample
	uint32_t from;				//the window in it
	uint16_t length;
	uint16_t size;				//points in use, power of 2
	uint8_t aligned;			//turn fits the other table
	float turn;					//offset in phase, 0..1
	int16_t points[SAMPLER_TABLE_SIZE];
} SamplerTable;

typedef struct
{
	//settings
	volatile float start, end;	//0..1
	volatile uint8_t number;
	volatile uint8_t loop;		//enum SamplerLoop
	volatile uint8_t length;
	volatile uint8_t stop;		//fade out

	uint8_t playing;
	uint8_t wave;				//started as a wavetable
	uint8_t looped;				//past the end at least once
	const int16_t* data;
	uint32_t numFrames;
	float rate;
	uint32_t pos, to;			//frames
	float phase;				//between pos and pos + 1; of the wavetable: in cycles
	float tail;					//the last value fades out behind the end
	float mix;					//share of the second table
	float place;				//in windows
	SamplerTable table[2];
} SamplerSource;

/** a setting (SAMPLER_ROLE_...): as it is stored in the kit, and 0..1 */
void sampler_setRole(SamplerSource* s, const uint8_t role, const uint8_t value, const float flt);
/** fades out within 6 ms */
void sampler_stop(SamplerSource* s);
/** the amp envelope has closed */
void sampler_rest(SamplerSource* s);
/** the samples in the flash change: silent, nothing is kept of them */
void sampler_forget(SamplerSource* s);
/** one block. f0: pitch relative to the sample rate, speed: 1 = as recorded. returns 0 when nothing plays any more */
uint8_t sampler_render(SamplerSource* s, const uint8_t strike, const float f0, const float speed, float* out);
/** the part of a sample between start and end in frames */
void sampler_range(const float start, const float end, const uint32_t numFrames, uint32_t* from, uint32_t* to);

#endif /* SAMPLERSOURCE_H_ */
