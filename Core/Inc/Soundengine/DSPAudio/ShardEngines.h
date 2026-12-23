/*
 * ShardEngines.h
 *
 * Copyright (C) 2026 SHARD contributors
 * Copyright 2016 Emilie Gillet (string and particle: Mutable Instruments Plaits, MIT licence,
 * full text in ShardEngines.c)
 * SPDX-License-Identifier: GPL-3.0-only AND MIT
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * Three sound sources of SHARD-02 (https://github.com/olloylv/shard-lxr02), ported to C: the
 * Karplus-Strong string and the particles of Plaits and the bass drum TRX-BD. They sound like
 * the originals; the differences are the memory (the string's delay lines are half floats, all
 * particle voices share one diffuser) and that silent voices aren't calculated.
 */
#ifndef SHARDENGINES_H_
#define SHARDENGINES_H_

#include "stm32f7xx_hal.h"

#define SHARD_BLOCK_SIZE	64		//OUTPUT_DMA_SIZE

//pitches are frequencies relative to the sample rate, settings are [0:1]
typedef struct
{
	float g, r, h, s1, s2;
} ShardSvf;

//------------------------------------------------------------------------------------
#define STRING_LINE_SIZE	1024	//powers of 2
#define STRING_STRETCH_SIZE	256
typedef struct
{
	float structure;		//0 curved bridge (sitar) .. 0.25 plain string .. 1 stiff, inharmonic
	float brightness;
	float damping;			//higher = longer; from 0.95 on it rings forever
	float exciter;			//level of the noise burst in the output
	float accent;
	uint32_t noise;
	uint32_t burst;			//samples of the noise burst left
	ShardSvf exFilter;
	ShardSvf dampFilter;
	float dcX, dcY;
	float delay;
	float dispersion;
	float bridge;
	float srcPhase;			//upsampler for pitches below the delay line's range (43 Hz)
	float srcOut[2];
	uint16_t pos, stretchPos;
	uint16_t quiet;			//blocks without sound
	uint8_t active;
	__fp16 line[STRING_LINE_SIZE];
	__fp16 stretch[STRING_STRETCH_SIZE];
} ShardString;

void shardString_init(ShardString* s);
//plucks the string; a ringing one keeps ringing
void shardString_render(ShardString* s, uint8_t trigger, float f0, float* out);
//stops the string (its delay lines are cleared by the next trigger)
void shardString_stop(ShardString* s);

//------------------------------------------------------------------------------------
#define SHARD_NUM_PARTICLES	6
typedef struct
{
	float density;
	float resonance;		//< 0.5: diffusion (the lower the more), > 0.5: resonance
	float spread;			//random pitch range
	uint32_t noise;
	float preGain[SHARD_NUM_PARTICLES];
	ShardSvf filter[SHARD_NUM_PARTICLES];
	ShardSvf post;
	uint8_t slot;
	uint8_t active;
} ShardParticle;

void shardParticle_init(ShardParticle* p, uint8_t slot);
//starts with a grain at the trigger, then runs until shardParticle_stop
void shardParticle_render(ShardParticle* p, uint8_t trigger, float f0, float* out);
//silent: not calculated until the next trigger, the diffuser is free for another voice
void shardParticle_stop(ShardParticle* p);

//------------------------------------------------------------------------------------
typedef struct
{
	float sweep;			//pitch sweep, 1 = 5 octaves
	float sweepDecay;
	float decay;
	float hold;
	float click;
	float drive;
	float accent;
	uint8_t dirty;			//a setting changed
	uint8_t active;
	uint32_t noise;
	uint32_t holdLeft;
	float phase;
	float amp, ampCoef;
	float pitch, pitchCoef;
	float clickEnv, clickLp;
	float driveGain, driveNorm;
} ShardBassDrum;

void shardBassDrum_init(ShardBassDrum* b);
void shardBassDrum_render(ShardBassDrum* b, uint8_t trigger, float f0, float* out);

#endif /* SHARDENGINES_H_ */
