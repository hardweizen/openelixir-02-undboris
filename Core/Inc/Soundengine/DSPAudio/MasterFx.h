/*
 * MasterFx.h
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * Kit settings of the reverb behind the FX bus (FX/TailReverb.c) and of the
 * master compressor (MasterComp.c), and the kit's scale (Scale.c). They are stored in the kit block (see
 * Preset/KitEngines.h) and are not morphed, automated or modulated.
 */
#ifndef MASTERFX_H_
#define MASTERFX_H_

#include <stdint.h>

//same order as PAR_RVB_SEND ... PAR_QUANT6 (Parameters.h) and the bytes in the kit
//block: only append
enum
{
	MFX_RVB_SEND,		//0 = reverb off
	MFX_RVB_DECAY,
	MFX_RVB_DAMP,
	MFX_DUCK_LEVEL,		//0 = compressor off
	MFX_COMP_THRESH,
	MFX_COMP_AMOUNT,
	MFX_COMP_ATTACK,
	MFX_COMP_RELEASE,
	MFX_COMP_MIX,		//dry/wet 0-100: parallel compression
	MFX_SCALE_ROOT,		//0 = C ... 11 = B
	MFX_SCALE_TYPE,		//enum ScaleEnum
	MFX_QUANT1,			//slot 1 plays only notes of the scale
	MFX_QUANT6 = MFX_QUANT1 + 5,
	NUM_MASTER_FX
};

//knob values 0-127, written by the UI, read once per block by the sound engine
extern volatile uint8_t masterFx_value[NUM_MASTER_FX];
//kits saved before there was a dry/wet: the first 8 values, with other curves for the ducking
//level and the release
#define NUM_MASTER_FX_V1	8

//both effects off, the other knobs in a useful position
extern const uint8_t masterFx_defaults[NUM_MASTER_FX];

//value is in the range of the setting
uint8_t masterFx_isValid(uint8_t idx, uint8_t value);
void masterFx_set(uint8_t idx, uint8_t value);
//values with the curves of NUM_MASTER_FX_V1 -> the same settings now
void masterFx_convertV1(uint8_t* values);

//the knob value in its unit (also used by the edit page)
float masterFx_unit(uint8_t idx, uint8_t value);

#endif /* MASTERFX_H_ */
