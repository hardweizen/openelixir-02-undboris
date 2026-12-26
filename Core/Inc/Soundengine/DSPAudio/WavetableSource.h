/*
 * WavetableSource.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * Sound source of the engine "wavetable": plays a small window of a file in the flash (SampleMemory.h).
 *
 * One window is one cycle of the played note. It is averaged down to a table of about as many
 * points as the cycle has output samples, so high notes don't alias. The file is divided into such windows
 * side by side, and a place between two of them is a mix of both, each turned in phase to fit the other. So
 * the sound moves smoothly through the file, however long it is. In a ready-made wavetable each cycle is a
 * window, and they are mixed as they are.
 *
 * A sub octave can be added: a triangle, a square or the same wavetable at half the speed.
 */
#ifndef WAVETABLESOURCE_H_
#define WAVETABLESOURCE_H_

#include <stdint.h>

//role parameters (slot_rolePar): part of the kit format
#define WAVETABLE_ROLE_NUMBER	1
#define WAVETABLE_ROLE_SUB	2
#define WAVETABLE_ROLE_POSITION	3
#define WAVETABLE_ROLE_SHAPE	4
#define WAVETABLE_ROLE_LENGTH	5

#define NUM_WAVETABLE_LENGTHS	4		//256 << value samples
#define WAVETABLE_TABLE_SIZE	512		//power of 2

//of the sub octave
enum WavetableShape { WAVETABLE_SHAPE_TRIANGLE, WAVETABLE_SHAPE_SQUARE, WAVETABLE_SHAPE_WAVE, NUM_WAVETABLE_SHAPES };

typedef struct
{
	const int16_t* data;		//of the sample
	uint32_t from;				//the window in it
	uint16_t length;
	uint16_t size;				//points in use, power of 2
	uint8_t aligned;			//turn fits the other table
	float turn;					//offset in phase, 0..1
	int16_t points[WAVETABLE_TABLE_SIZE];
} WavetableTable;

typedef struct
{
	//settings
	volatile float position;	//0..1
	volatile uint8_t number;
	volatile float sub;			//level of the sub octave, 0..1
	volatile uint8_t length;
	volatile uint8_t shape;		//enum WavetableShape
	volatile uint8_t stop;		//fade out

	uint8_t playing;
	const int16_t* data;
	uint32_t numFrames;
	uint32_t cycle;				//of a ready-made wavetable, else 0
	float phase;				//of the sub octave: two cycles of the note
	float origin;				//phase of the tables at its start
	float lastSub;
	uint8_t subShape;
	float mix;					//share of the second table
	float place;				//in windows
	WavetableTable table[2];
} WavetableSource;

/** a setting (WAVETABLE_ROLE_...): as it is stored in the kit, and 0..1 */
void wavetable_setRole(WavetableSource* s, const uint8_t role, const uint8_t value, const float flt);
/** fades out within 6 ms */
void wavetable_stop(WavetableSource* s);
/** the amp envelope has closed */
void wavetable_rest(WavetableSource* s);
/** the samples in the flash change: silent, nothing is kept of them */
void wavetable_forget(WavetableSource* s);
/** one block. f0: pitch relative to the sample rate. returns 0 when nothing plays any more */
uint8_t wavetable_render(WavetableSource* s, const uint8_t strike, const float f0, float* out);

#endif /* WAVETABLESOURCE_H_ */
