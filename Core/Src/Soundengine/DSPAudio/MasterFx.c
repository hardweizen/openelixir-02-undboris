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
#include <math.h>

const uint8_t masterFx_defaults[NUM_MASTER_FX] = { 0, 80, 50, 0, 42, 127, 40, 70 };
volatile uint8_t masterFx_value[NUM_MASTER_FX] = { 0, 80, 50, 0, 42, 127, 40, 70 };

void masterFx_set(uint8_t idx, uint8_t value)
{
	if(idx < NUM_MASTER_FX)
		masterFx_value[idx] = value > 127 ? 127 : value;
}

float masterFx_unit(uint8_t idx, uint8_t value)
{
	const float x = value / 127.f;
	switch(idx)
	{
	case MFX_RVB_SEND:		return x * x;							//gain
	case MFX_RVB_DECAY:		return 0.3f * powf(20.f / 0.3f, x);		//s (RT60)
	case MFX_RVB_DAMP:		return 10000.f * powf(0.05f, x);		//Hz (low-pass in the loop)
	case MFX_DUCK_LEVEL:	return x * 48.f;						//dB, largest gain reduction
	case MFX_COMP_THRESH:	return (x - 1.f) * 60.f;				//dB
	case MFX_COMP_AMOUNT:	return x;								//1 - 1/ratio
	case MFX_COMP_ATTACK:	return 0.1f * powf(1000.f, x);			//ms
	case MFX_COMP_RELEASE:	return 10.f * powf(200.f, x);			//ms
	default:				return 0.f;
	}
}
