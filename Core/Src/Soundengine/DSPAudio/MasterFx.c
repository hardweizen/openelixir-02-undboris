/*
 * MasterFx.c
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 */
#include "Soundengine/DSPAudio/MasterFx.h"
#include "Soundengine/DSPAudio/Scale.h"
#include <math.h>

#define DUCK_MAX_DB			48.f
#define EQ_MIN_DB			-26.f
#define EQ_MAX_DB			6.f
#define EQ_MID_MIN_HZ		160.f
#define EQ_MID_MAX_HZ		6300.f
//release: the lower half of the knob is linear and fine, the upper half exponential
#define RELEASE_KNEE		64
#define RELEASE_MIN_MS		1.f
#define RELEASE_KNEE_MS		20.f
#define RELEASE_MAX_MS		2000.f

#define MASTER_FX_DEFAULTS	{ 0, 80, 50, 0, 42, 127, 40, 31, 100,	0, SCALE_MINOR_PENTATONIC, 0, 0, 0, 0, 0, 0, \
							  0, 0, 0, 0, 0, 0,		0, 0, 0, 0, 0, 0,		0,	EQ_CENTER, EQ_CENTER, EQ_CENTER, 64, \
							  CLAUDIA_PITCH_CENTER, 64, 64, 0 }
const uint8_t masterFx_defaults[NUM_MASTER_FX] = MASTER_FX_DEFAULTS;
volatile uint8_t masterFx_value[NUM_MASTER_FX] = MASTER_FX_DEFAULTS;

uint8_t masterFx_isValid(uint8_t idx, uint8_t value)
{
	if(idx == MFX_SCALE_ROOT)
		return value < 12;
	if(idx == MFX_SCALE_TYPE)
		return value < NUM_SCALES;
	if(idx >= MFX_QUANT1 && idx <= MFX_QUANT6)
		return value <= 1;
	if(idx == MFX_CLAUDIA_PITCH)
		return value <= 2 * CLAUDIA_PITCH_CENTER;
	if(idx == MFX_CLAUDIA_FREEZE)
		return value <= 1;
	return value <= 127;
}

void masterFx_set(uint8_t idx, uint8_t value)
{
	if(idx < NUM_MASTER_FX)
		masterFx_value[idx] = value > 127 ? 127 : value;
}

float masterFx_unit(uint8_t idx, uint8_t value)
{
	const float x = value / 127.f;
	if(idx >= MFX_SEND_FX1 && idx <= MFX_RVB_USB)
		idx = MFX_RVB_SEND;
	switch(idx)
	{
	case MFX_RVB_SEND:		return masterFx_sendGain(value);		//gain
	case MFX_RVB_DECAY:		return 0.3f * powf(20.f / 0.3f, x);		//s (RT60)
	case MFX_RVB_DAMP:		return 10000.f * powf(0.05f, x);		//Hz (low-pass in the loop)
	case MFX_DUCK_LEVEL:	return x * x * x * DUCK_MAX_DB;			//dB, largest gain reduction (fine at the bottom)
	case MFX_COMP_THRESH:	return (x - 1.f) * 60.f;				//dB
	case MFX_COMP_ATTACK:	return 0.1f * powf(1000.f, x);			//ms
	case MFX_COMP_RELEASE:											//ms
		if(value <= RELEASE_KNEE)
			return RELEASE_MIN_MS + (RELEASE_KNEE_MS - RELEASE_MIN_MS) * value / RELEASE_KNEE;
		return RELEASE_KNEE_MS * powf(RELEASE_MAX_MS / RELEASE_KNEE_MS, (value - RELEASE_KNEE) / (127.f - RELEASE_KNEE));
	case MFX_EQ_LOW:
	case MFX_EQ_MID:
	case MFX_EQ_HIGH:												//dB
		if(value <= EQ_CENTER)
			return EQ_MIN_DB * (EQ_CENTER - value) / EQ_CENTER;
		return EQ_MAX_DB * (value - EQ_CENTER) / (127 - EQ_CENTER);
	case MFX_EQ_FREQ:		return EQ_MID_MIN_HZ * powf(EQ_MID_MAX_HZ / EQ_MID_MIN_HZ, x);	//Hz
	default:				return 0.f;
	}
}
//----------------------------------------------------------------------
void masterFx_convertV1(uint8_t* values)
{
	//was: x * 48 dB
	values[MFX_DUCK_LEVEL] = (uint8_t)lroundf(127.f * cbrtf(values[MFX_DUCK_LEVEL] / 127.f));
	//was: 10 ms * 200^x
	const float ms = 10.f * powf(200.f, values[MFX_COMP_RELEASE] / 127.f);
	const float knob = ms <= RELEASE_KNEE_MS ? (ms - RELEASE_MIN_MS) * RELEASE_KNEE / (RELEASE_KNEE_MS - RELEASE_MIN_MS) :
			RELEASE_KNEE + (127.f - RELEASE_KNEE) * logf(ms / RELEASE_KNEE_MS) / logf(RELEASE_MAX_MS / RELEASE_KNEE_MS);
	values[MFX_COMP_RELEASE] = knob >= 127.f ? 127 : (uint8_t)lroundf(knob);
}
//----------------------------------------------------------------------
void masterFx_convertRatioMix(uint8_t* values)
{
	if(values[MFX_COMP_AMOUNT] >= 127 && values[MFX_COMP_MIX] >= 100)
		return;
	//the largest gain reduction there could be: voice 1 at full scale, times 1 - 1/ratio
	float reduction = masterFx_unit(MFX_DUCK_LEVEL, values[MFX_DUCK_LEVEL]);
	if(values[MFX_COMP_AMOUNT] < 127)
	{
		const float most = -masterFx_unit(MFX_COMP_THRESH, values[MFX_COMP_THRESH]) * values[MFX_COMP_AMOUNT] / 127.f;
		if(reduction > most) reduction = most;
	}
	//with the dry signal
	const float wet = values[MFX_COMP_MIX] >= 100 ? 1.f : values[MFX_COMP_MIX] / 100.f;
	reduction = -20.f * log10f(1.f - wet + wet * powf(10.f, -reduction / 20.f));
	if(reduction < 0.f) reduction = 0.f;
	values[MFX_DUCK_LEVEL] = (uint8_t)lroundf(127.f * cbrtf(reduction / DUCK_MAX_DB));
	values[MFX_COMP_AMOUNT] = 127;
	values[MFX_COMP_MIX] = 100;
}
