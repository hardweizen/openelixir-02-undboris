/*
 * PerfFx.h
 *
 * Copyright (C) 2026 undboris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * Performance effects: step buttons 9-16 on the PERF page, on while held. They
 * change no setting of the kit or the pattern. The loops are played by the
 * sequencer (seq_playedStep), the filters by the DJ filter.
 */

#ifndef PERFFX_H_
#define PERFFX_H_

#include <stdint.h>

enum PerfEffect
{
	PERF_LOOP_4,		//1/4 = 4 steps
	PERF_LOOP_8,
	PERF_LOOP_16,
	PERF_LOOP_32,		//half a step
	PERF_LOWPASS,
	PERF_HIGHPASS,
	PERF_DUB,
	PERF_SHORT,
	NUM_PERF_EFFECTS,
	PERF_NONE = NUM_PERF_EFFECTS
};
#define PERF_FIRST_BUTTON	8		//step button 9

/** one bit per held effect */
extern volatile uint8_t perfFx_held;
/** the loop that plays: the last one pressed that is still held, or PERF_NONE */
extern volatile uint8_t perfFx_loop;

void perfFx_press(const uint8_t effect);
void perfFx_release(const uint8_t effect);
static inline uint8_t perfFx_isHeld(const uint8_t effect)
{
	return (perfFx_held >> effect) & 1;
}
/** name on the display */
const char* perfFx_name(const uint8_t effect);

/** once per audio block, before the voices */
void perfFx_tick(void);

/** filter sweep: -1 low-pass, 1 high-pass, 0 off. position: 0 at the start, 1 after two bars */
int8_t perfFx_sweep(float* position);

/** dub: smallest send of every voice to the effect */
#define PERF_DUB_SEND	0.7f
/** feedback of the echoes and their tone filter (coefficient), unless the kit's are higher */
#define PERF_DUB_FEEDBACK	0.85f
#define PERF_DUB_FEEDBACK_PP	0.92f	//ping-pong repeats twice as often: the root, to last as long
#define PERF_DUB_TONE		0.72f
/** 0..1: from the values of the kit to these */
float perfFx_dubFeedback(void);
/** g of the high-pass in the delay (Delay_highPass), 0 = off. Its cutoff rises over a bar */
float perfFx_dubHighPass(void);

/** a voice was triggered */
void perfFx_trigger(const uint8_t slot);
/** short: fades out the voice's block after its hit */
void perfFx_shorten(const uint8_t slot, int16_t* buf);
/** short: longest gate time of a MIDI note in blocks (60 ms) */
#define PERF_SHORT_GATE	41

#endif /* PERFFX_H_ */
