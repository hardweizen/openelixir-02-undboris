/*
 * MasterComp.h
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * Master compressor on both outputs, in front of the DJ filter and the limiter. Two stages
 * with the same threshold, ratio, attack, release and dry/wet:
 * 1. Ducking: voice 1 (whatever it is routed to), with a gain of its own at the detector,
 *    turns down all other voices, the FX bus and the incoming USB audio, at most by the
 *    ducking level. Voice 1 itself keeps its level. Also what the voices send to the effect
 *    and the reverb is ducked behind them. Only if the output of voice 1 is the FX bus, the
 *    others are ducked in front of the effect and the reverb.
 * 2. A normal compressor for the sum of all, voice 1 included, with a make-up gain. It works
 *    without ducking too.
 * Audio on the USB outputs is not changed by either.
 */
#ifndef MASTERCOMP_H_
#define MASTERCOMP_H_

#include <stdint.h>
#include "Soundengine/config.h"

//voice 1 alone: the mixer adds it to these instead of its own buffers
typedef struct
{
	int32_t mix[OUTPUT_DMA_SIZE*2];
	int32_t mix2[OUTPUT_DMA_SIZE*2];
	int16_t fx[OUTPUT_DMA_SIZE*2] __attribute__((aligned(4)));
} MasterCompBus;

//gain of each frame of the block: of the ducking, after masterComp_process (returned 1) of both stages
extern float masterComp_gain[OUTPUT_DMA_SIZE];

/** once per block: the cleared buffers for voice 1, NULL when nothing is ducked (then call
 *  none of the next three) */
MasterCompBus* masterComp_begin(void);
/** calculate the gain from the block of voice 1 */
void masterComp_key(const int16_t* key);
/** duck the mix (without voice 1), then add voice 1 */
void masterComp_duck(int32_t* mix, int32_t* mix2);
/** the same for the input of the FX bus */
void masterComp_duckFx(int16_t* fx);

/** the compressor on the finished mix of both outputs. isDucking: masterComp_begin didn't return NULL.
 *  Returns 0 if it is off (nothing changed) */
uint8_t masterComp_process(int32_t* mix, int32_t* mix2, uint8_t isDucking);

#endif /* MASTERCOMP_H_ */
