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
 * master compressor (MasterComp.c), the kit's scale (Scale.c) and the voices'
 * sends to the effect and the reverb (mixer.c). They are stored in the kit block (see
 * Preset/KitEngines.h) and are not morphed, automated or modulated.
 */
#ifndef MASTERFX_H_
#define MASTERFX_H_

#include <stdint.h>

//same order as PAR_RVB_SEND ... PAR_COMP_GAIN (Parameters.h) and the bytes in the kit
//block: only append
enum
{
	MFX_RVB_SEND,		//output of the effect -> reverb
	MFX_RVB_DECAY,
	MFX_RVB_DAMP,
	MFX_DUCK_LEVEL,		//ducking by voice 1, 0 = off
	MFX_COMP_THRESH,	//of the whole signal, for the ducking of voice 1 behind MFX_COMP_KEY_GAIN
	MFX_COMP_AMOUNT,
	MFX_COMP_ATTACK,
	MFX_COMP_RELEASE,
	MFX_COMP_MIX,		//dry/wet 0-100: parallel compression
	MFX_SCALE_ROOT,		//0 = C ... 11 = B
	MFX_SCALE_TYPE,		//enum ScaleEnum
	MFX_QUANT1,			//slot 1 plays only notes of the scale
	MFX_QUANT6 = MFX_QUANT1 + 5,
	MFX_SEND_FX1,		//slot 1 -> effect of the FX bus
	MFX_SEND_FX6 = MFX_SEND_FX1 + 5,
	MFX_SEND_RVB1,		//slot 1 -> reverb
	MFX_SEND_RVB6 = MFX_SEND_RVB1 + 5,
	MFX_RVB_USB,		//USB channels 3+4 -> reverb
	MFX_COMP_KEY_GAIN,	//gain of voice 1 at the detector of the ducking
	MFX_COMP_GAIN,		//its make-up gain
	NUM_MASTER_FX
};

//knob values 0-127, written by the UI, read once per block by the sound engine
extern volatile uint8_t masterFx_value[NUM_MASTER_FX];
//kits saved before there was a dry/wet: the first 8 values, with other curves for the ducking
//level and the release
#define NUM_MASTER_FX_V1	8
//MFX_COMP_THRESH: compressor off, the ducking has a threshold of its own
#define COMP_THRESH_OFF		127
#define DUCK_THRESH_DB		-40.f

//both effects off, the other knobs in a useful position
extern const uint8_t masterFx_defaults[NUM_MASTER_FX];

//value is in the range of the setting
uint8_t masterFx_isValid(uint8_t idx, uint8_t value);
void masterFx_set(uint8_t idx, uint8_t value);
//values with the curves of NUM_MASTER_FX_V1 -> the same settings now
void masterFx_convertV1(uint8_t* values);
//values from before MFX_COMP_KEY_GAIN, when the threshold was only for voice 1 -> the same ducking now
void masterFx_convertThreshold(uint8_t* values);

//gain of a send (also MFX_RVB_SEND, MFX_RVB_USB)
static inline float masterFx_sendGain(uint8_t value)
{
	return value * value * (1.f / (127.f * 127.f));
}
//the knob value in its unit (also used by the edit page)
float masterFx_unit(uint8_t idx, uint8_t value);

#endif /* MASTERFX_H_ */
