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
#define COMP_GAIN_MAX_DB	24.f
#define KEY_GAIN_ZERO		64		//knob position for 0 dB
#define KEY_GAIN_STEP_DB	0.625f
//release: the lower half of the knob is linear and fine, the upper half exponential
#define RELEASE_KNEE		64
#define RELEASE_MIN_MS		1.f
#define RELEASE_KNEE_MS		20.f
#define RELEASE_MAX_MS		2000.f

#define MASTER_FX_DEFAULTS	{ 0, 80, 50, 0, COMP_THRESH_OFF, 95, 40, 31, 100,	0, SCALE_MINOR_PENTATONIC, 0, 0, 0, 0, 0, 0, \
							  0, 0, 0, 0, 0, 0,		0, 0, 0, 0, 0, 0,		0,	KEY_GAIN_ZERO, 0 }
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
	case MFX_COMP_AMOUNT:	return x;								//1 - 1/ratio
	case MFX_COMP_ATTACK:	return 0.1f * powf(1000.f, x);			//ms
	case MFX_COMP_RELEASE:											//ms
		if(value <= RELEASE_KNEE)
			return RELEASE_MIN_MS + (RELEASE_KNEE_MS - RELEASE_MIN_MS) * value / RELEASE_KNEE;
		return RELEASE_KNEE_MS * powf(RELEASE_MAX_MS / RELEASE_KNEE_MS, (value - RELEASE_KNEE) / (127.f - RELEASE_KNEE));
	case MFX_COMP_MIX:		return value >= 100 ? 1.f : value / 100.f;	//share of the compressed signal
	case MFX_COMP_KEY_GAIN:	return (value - KEY_GAIN_ZERO) * KEY_GAIN_STEP_DB;	//dB
	case MFX_COMP_GAIN:		return x * COMP_GAIN_MAX_DB;			//dB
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
void masterFx_convertThreshold(uint8_t* values)
{
	if(values[MFX_DUCK_LEVEL] == 0)
	{
		//all of it was off: the compressor stays off, the others start with the defaults
		if(values[MFX_COMP_AMOUNT] == 127)		//the old default, a limiter
			values[MFX_COMP_AMOUNT] = masterFx_defaults[MFX_COMP_AMOUNT];
		values[MFX_COMP_KEY_GAIN] = masterFx_defaults[MFX_COMP_KEY_GAIN];
		values[MFX_COMP_THRESH] = COMP_THRESH_OFF;
		return;
	}
	//voice 1 louder or softer by the difference of the thresholds
	const float gain = DUCK_THRESH_DB - masterFx_unit(MFX_COMP_THRESH, values[MFX_COMP_THRESH]);
	values[MFX_COMP_KEY_GAIN] = (uint8_t)(KEY_GAIN_ZERO + lroundf(gain / KEY_GAIN_STEP_DB));
	values[MFX_COMP_THRESH] = COMP_THRESH_OFF;
}
