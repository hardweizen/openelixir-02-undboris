/*
 * Claudia.h
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * Claudia: a granular processor as a voice engine, in the spirit of Mutable Instruments Clouds (own
 * code). It records the sound of another track and plays it back in short, overlapping grains. The
 * grains can be fed back into the recording. The recording (0.74 s at half the sample rate, 8 bit mu-law) exists once: if several slots run the
 * engine, the first one plays and the others are silent.
 */
#ifndef CLAUDIA_H_
#define CLAUDIA_H_

#include "stm32f7xx_hal.h"

#define CLAUDIA_BLOCK_SIZE	64					//OUTPUT_DMA_SIZE
#define CLAUDIA_LEN			16384				//recorded samples, a power of 2
#define CLAUDIA_RATE		(44100.f / 2.f)
#define CLAUDIA_GRAINS		12
#define CLAUDIA_NO_INPUT	0xff

//the settings of a slot, knob values [0:127] except input
typedef struct
{
	float position;		//0 newest, 127 oldest
	float size;
	float density;		//64 sparse; below more and more grains at even, above at random distances
	float texture;		//edge of the grains: 0 hard, 127 soft
	float mix;			//dry/wet: 0 only the input track, 64 both at full level, 127 only the grains
	float input;		//slot 0-4: a voice to the left, as only these have been rendered in the same block
	float freeze;		//> 0: the recording stands still
} ClaudiaSettings;

/** defaults, and an empty recording if no other slot runs the engine */
void claudia_init(ClaudiaSettings* s, const uint8_t slot);
/** the first slot that runs the engine, NUM_VOICE_SLOTS = none */
uint8_t claudia_slot(void);
/** once per block, before the voices: returns the slot to record (claudia_tap), CLAUDIA_NO_INPUT = no Claudia */
uint8_t claudia_begin(void);
/** the block of that slot: records it and turns its dry sound down */
void claudia_tap(int16_t* data);
/** one block of grains, ratio: playing speed, strike: start a grain at once */
void claudia_render(const ClaudiaSettings* s, const uint8_t strike, const float ratio, float* out);

//for the display
float claudia_grainMs(const float size);
float claudia_overlap(const float density);

#endif /* CLAUDIA_H_ */
