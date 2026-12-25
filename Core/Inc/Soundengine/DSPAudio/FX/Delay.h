/*
 * simpleDelay.h
 *
 *  Created on: 29.11.2013
 *      Author: Julian
 *
 * Copyright (C) 2012-2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */

#ifndef SIMPLEDELAY_H_
#define SIMPLEDELAY_H_


#include "../1PoleLp.h"
#include "Soundengine/DSPAudio/FX/FxRamBuffer.h"
/*
#include "filter.h"
#include "shaper.h"
#include "Redux.h"
#*/
//#include "OtaFourPole.h"
/*
 * size =
 * variation =
 * composition = filter LP
 */

#define SECONDS_TO_SAMPLES(s) (s*REAL_FS)

#define LOW_MIN SECONDS_TO_SAMPLES(0.0006)
#define LOW_MAX SECONDS_TO_SAMPLES(0.02)

#define HI_MIN SECONDS_TO_SAMPLES(0.02)
#define HI_MAX FX_BUFFER_SIZE //SECONDS_TO_SAMPLES(6)

enum DelayTypesEnum
{
	DELAY_NORMAL,
	DELAY_PINGPONG,
	DELAY_SYNC			//a note length at the tempo: the time setting chooses one of the DELAY_NUM_NOTES
};

/** note lengths of the synced delay: 1/32, 1/16T, 1/16, 1/8T, 1/16D, 1/8, 1/4T, 1/8D, 1/4 */
#define DELAY_NUM_NOTES		9
#define DELAY_NOTE_DEFAULT	7	//dotted 1/8

typedef struct DelayStruct
{

	uint32_t oldRead;
	uint32_t newRead;
	uint32_t write;
	float fracReadNew,fracReadOld;
	float interpValue;
	float interpStep;
	int16_t tmpBuffer[2];
	int16_t tmpBuffer2[2]; //used for stereo or pingpong delay
	float feedback;
	float range;

	float delayTime;
	float pendingDelayTime;
	uint8_t timePending;

	OnePoleFilter tone;
	OnePoleFilter tone2;
	//RingBuffer timeBuffer;
	uint8_t delayType;
	uint32_t syncedSamples;	//time of the synced delay that is set, 0 = none

} Delay;


void Delay_init(Delay* d);
void Delay_calcBuffer(Delay* d, uint8_t bufferIdx);
void Delay_process(Delay *d, int16_t *fxBuffer,int32_t* outL, int32_t* outR, uint16_t size,  uint8_t channels, float dryWet);
void Delay_processPingPong(Delay *d, int16_t *fxBuffer,int32_t* outL, int32_t* outR, uint16_t size,  uint8_t channels, float dryWet);
void Delay_setDelayTime(Delay* d, float t);
/** the note length of a time setting (0-127), and the middle one of its settings */
uint8_t Delay_noteOfTime(uint8_t time);
uint8_t Delay_timeOfNote(uint8_t note);
/** length of a note in samples; halved until it fits into the buffer */
uint32_t Delay_noteSamples(uint8_t note, uint16_t bpm);
/** synced delay, call for every block: fades to a new time when it changes */
void Delay_setSyncedTime(Delay* d, uint32_t samples);
/** high-pass (12 dB/octave) over the samples written since write was at from, so over the input and the
 * feedback, then a gain (drive) into a soft clipper at DRIVE_CEILING. g: tan(pi * cutoff / sample rate). state: 0 at the start, one for each line of the ping-pong delay */
void Delay_highPass(const Delay* d, uint32_t from, uint32_t size, float g, float drive, float (*state)[2]);
void Delay_setFeedback(Delay* d, float fb);
void Delay_setRange(Delay* d, float r);
void Delay_setFilter(Delay* d, float f);
/** delay length in samples for time x range (timeCv) and d's type and range (also the menu units) */
float calcDelayTime(Delay* d, float timeCv);





#endif /* SIMPLEDELAY_H_ */
