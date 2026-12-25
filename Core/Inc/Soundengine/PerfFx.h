/*
 * PerfFx.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * Performance effects: step buttons 8-16 on the PERF page, on while held. They
 * change no setting of the kit or the pattern. The loops are played by the
 * sequencer (seq_playedStep), the filters by the DJ filter, freeze by Claudia.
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
	PERF_FREEZE,		//Claudia: step button 8
	NUM_PERF_EFFECTS,
	PERF_NONE = NUM_PERF_EFFECTS
};
#define PERF_FIRST_BUTTON	7		//step button 8
/** effect of a step button (0-15, from PERF_FIRST_BUTTON) and back */
static inline uint8_t perfFx_ofButton(const uint8_t button)
{
	return button == PERF_FIRST_BUTTON ? PERF_FREEZE : (uint8_t)(button - PERF_FIRST_BUTTON - 1);
}
static inline uint8_t perfFx_button(const uint8_t effect)
{
	return effect == PERF_FREEZE ? PERF_FIRST_BUTTON : (uint8_t)(effect + PERF_FIRST_BUTTON + 1);
}

/** one bit per held effect */
extern volatile uint16_t perfFx_held;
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
#define PERF_DUB_SEND	1.f
/** tone filter of the echoes (coefficient), unless the kit's is higher */
#define PERF_DUB_TONE		0.72f
/** 0..1: from the feedback and tone of the kit to the full feedback and PERF_DUB_TONE */
float perfFx_dubFeedback(void);
/** highest feedback of the kit: lowered for 2 s after the release, so that the noise ends */
float perfFx_dubFeedbackLimit(void);
/** gain in the loop, 1 and more: rises over a bar, the echoes then grow into noise */
float perfFx_dubDrive(void);
/** smallest send of every voice to the reverb, rises over a bar */
float perfFx_dubReverbSend(void);
/** cutoff of the high-pass in Hz, 0 = off: also for the input of the reverb */
float perfFx_dubCutoff(void);
/** g of the high-pass in the delay (Delay_highPass), 0 = off. Its cutoff rises over a bar */
float perfFx_dubHighPass(void);

/** a voice was triggered */
void perfFx_trigger(const uint8_t slot);
/** short: fades out the voice's block after its hit */
void perfFx_shorten(const uint8_t slot, int16_t* buf);
/** short: longest gate time of a MIDI note in blocks (60 ms) */
#define PERF_SHORT_GATE	41

#endif /* PERFFX_H_ */
