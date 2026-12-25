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
 * Master compressor on both outputs, in front of the DJ filter and the limiter.
 * It turns down all voices but voice 1, the FX bus and the incoming USB audio when
 * this mix is louder than the threshold, or when voice 1 is (its side chain, with a
 * gain of its own, whatever voice 1 is routed to): the louder one of both counts.
 * Voice 1 itself keeps its level, also without the make-up gain. It is the last stage: also what the voices send to the effect and
 * the reverb is ducked behind them. Only if the output of voice 1 is the FX bus,
 * the others are ducked in front of the effect and the reverb. Audio on the USB outputs is not ducked.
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

//gain of each frame of the block
extern float masterComp_gain[OUTPUT_DMA_SIZE];

/** once per block: the cleared buffers for voice 1, NULL when the compressor is off (then call
 *  none of the others) */
MasterCompBus* masterComp_begin(void);
/** measure the block of voice 1 */
void masterComp_key(const int16_t* key);
/** measure the mix without voice 1, before it is ducked. fx: input of the FX bus or NULL */
void masterComp_measureMix(const int32_t* mix, const int32_t* mix2, const int16_t* fx);
/** masterComp_gain from the last measured blocks of both */
void masterComp_calcGain(void);
/** duck the mix (without voice 1), then add voice 1 */
void masterComp_duck(int32_t* mix, int32_t* mix2);
/** the same for the input of the FX bus */
void masterComp_duckFx(int16_t* fx);

#endif /* MASTERCOMP_H_ */
