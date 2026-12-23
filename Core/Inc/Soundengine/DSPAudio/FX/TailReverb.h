/*
 * TailReverb.h
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * Reverb with a long tail, fixed behind the effect of the FX bus (e.g. the
 * delay): a feedback delay network of 8 modulated/damped delay lines with two
 * diffusers per channel. It runs at half the sample rate and has its own memory
 * (the FX buffer belongs to the delay).
 */
#ifndef TAILREVERB_H_
#define TAILREVERB_H_

#include <stdint.h>

/** send is up or the tail still sounds */
uint8_t tailReverb_isActive(void);
/** adds the reverb of an interleaved stereo block (OUTPUT_DMA_SIZE frames) to it.
 *  channels == 1: only the left samples are used */
void tailReverb_process(int32_t* bus, uint8_t channels);

#endif /* TAILREVERB_H_ */
