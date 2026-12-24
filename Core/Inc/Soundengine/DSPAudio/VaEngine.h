/*
 * VaEngine.h
 *
 * SPDX-License-Identifier: GPL-3.0-only AND MIT
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * VA: the sound source of the virtual analog models of Mutable Instruments Plaits, a band-limited
 * oscillator from triangle over saw to pulse and a square an octave below. Added here: a second,
 * detuned oscillator, a decay envelope for the voice's filter and glide.
 */
#ifndef VAENGINE_H_
#define VAENGINE_H_

#include "stm32f7xx_hal.h"

#define VA_BLOCK_SIZE	64		//OUTPUT_DMA_SIZE
#define VA_CONTROL		16		//samples per step of the pulse width and the filter envelope

typedef struct
{
	float phase;			//[0:1)
	float next;				//rest of the last edge
	uint8_t high;			//behind the pulse's edge
} VaOsc;

//pitches are frequencies relative to the sample rate, settings are knob values [0:127]
typedef struct
{
	float shape;			//0 triangle, 64 saw, 127 pulse
	float width;			//0 square or symmetrical triangle, 127 narrow
	float detune;			//0: one oscillator
	float sub;
	float envAmount;		//filter envelope
	float envDecay;
	float glide;
	uint8_t dirty;			//a setting changed
	VaOsc osc1, osc2;
	float subNext, subSign;
	float pw;				//these move to their new values over a block
	float square, triangle;
	float osc2Level, subLevel;
	float detuneRatio;
	float env, envCoef;
	float pitch;			//Hz, where the glide is; 0: not played yet
	float glideCoef;
} VaSource;

void vaSource_init(VaSource* s);
//strike: starts the filter envelope; fresh: from silence, the oscillators start together
void vaSource_render(VaSource* s, uint8_t strike, uint8_t fresh, float f0, float* out);
//the pitch on its way to a new note, once per block
float vaSource_glide(VaSource* s, float freq);
//cutoff factor for the next VA_CONTROL samples, 1 when the envelope is over
float vaSource_filterStep(VaSource* s);

//in cents
float vaSource_detuneCents(float setting);
//time until the filter envelope has fallen by 60 dB in s
float vaSource_envTime(float setting);
//octaves
float vaSource_envOctaves(float setting);
//time until the new note is reached (to 1 %) in s
float vaSource_glideTime(float setting);
float vaSource_pulseWidth(float setting);

#endif /* VAENGINE_H_ */
