/*
 * SineFm.h
 *
 * Copyright (C) 2026 MONO2K contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * Two sound sources of MONO2K by Inigo Hernandez (https://github.com/InigoHernandez/mono2k),
 * ported to floating point: its GND-SIN (a sine with fold, sub, harmonic, noise, pitch sweep and
 * click) and its FM+STAT (a sine carrier with two modulators side by side).
 */
#ifndef SINEFM_H_
#define SINEFM_H_

#include "stm32f7xx_hal.h"

#define SINEFM_BLOCK_SIZE	64		//OUTPUT_DMA_SIZE

//pitches are frequencies relative to the sample rate, settings are knob values [0:127]
typedef struct
{
	float fold;
	float sub;				//sine an octave down
	float harmonic;			//2nd harmonic
	float noiseLevel;
	float sweep;			//start pitch, 127 = nearly 48 semitones higher
	float sweepDecay;
	float click;
	uint8_t dirty;			//a setting changed
	uint32_t noise;
	uint32_t phase, subPhase;
	float sweepEnv, sweepCoef;
	float clickEnv;
	float subGain, harmonicGain, noiseGain;
} SineSource;

void sineSource_init(SineSource* s);
//a trigger starts the sound anew; it runs until the amp envelope closes
void sineSource_render(SineSource* s, uint8_t trigger, float f0, float* out);
//the time the sweep takes to fall by 60 dB in s
float sineSource_sweepTime(float setting);

#define FM_NUM_RATIOS	24
typedef struct
{
	float ratio1;			//24 steps, 1/64 .. 4
	float fine1;			//0.75 .. 1.25
	float depth1;			//up to 64 the depth, above it full depth, decaying from the trigger
	float feedback1;
	float ratio2;
	float depth2;
	float tone;				//low-pass for the modulators
	uint8_t dirty;
	uint32_t phase, phase1, phase2;
	float last1, last2;		//modulator 1's last outputs
	float lp1[2], lp2[2];
	float depthEnv, depthCoef;
	float r1, r2, k1, k2, kf, lpCoef;
} FmSource;

void fmSource_init(FmSource* s);
void fmSource_render(FmSource* s, uint8_t trigger, float f0, float* out);
uint8_t fmSource_ratioStep(float setting);
//setting above 64: time constant of modulator 1's depth in s
float fmSource_depthTime(float setting);
//cutoff in Hz
float fmSource_toneFreq(float setting);

#endif /* SINEFM_H_ */
