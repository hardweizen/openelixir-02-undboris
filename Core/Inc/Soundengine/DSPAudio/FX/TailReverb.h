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
 * Reverb with a long tail. Its input are the reverb sends of the voices and the
 * output of the effect of the FX bus (e.g. the delay): a feedback delay network of 8 modulated/damped delay lines with two
 * diffusers per channel. It runs at half the sample rate and has its own memory
 * (the FX buffer belongs to the delay).
 */
#ifndef TAILREVERB_H_
#define TAILREVERB_H_

#include <stdint.h>

//reverb and compressor: for the test harness, which also builds older trees
#define TAILREVERB_API	4
//scale of the voices' reverb sends: keeps the low bits of quiet sends
#define TAILREVERB_SEND_SCALE	16.f

/** the effect's send is up or the tail still sounds: call tailReverb_process, also when a voice
 *  uses its reverb send */
uint8_t tailReverb_isActive(void);
/** adds fx (output of the effect, OUTPUT_DMA_SIZE interleaved stereo frames) and the reverb to out.
 *  sends: what the voices send, always stereo, TAILREVERB_SEND_SCALE = unity gain; NULL if none does.
 *  channels == 1: only fx[0], fx[2], ... and out[0], out[2], ... are used */
void tailReverb_process(const int32_t* fx, const int32_t* sends, int32_t* out, uint8_t channels);

#endif /* TAILREVERB_H_ */
