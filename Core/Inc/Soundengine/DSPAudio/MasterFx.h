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
 * master compressor (MasterComp.c), the EQ (MasterEq.c), a part of the granular effect's (FX/Claudia.c), the kit's scale (Scale.c) and the voices'
 * sends to the effect and the reverb (mixer.c). They are stored in the kit block (see
 * Preset/KitEngines.h) and are not morphed, automated or modulated.
 */
#ifndef MASTERFX_H_
#define MASTERFX_H_

#include <stdint.h>

//same order as PAR_RVB_SEND ... PAR_CLAUDIA_FREEZE (Parameters.h) and the bytes in the kit
//block: only append
enum
{
	MFX_RVB_SEND,		//output of the effect -> reverb
	MFX_RVB_DECAY,
	MFX_RVB_DAMP,
	MFX_DUCK_LEVEL,		//0 = compressor off
	MFX_COMP_THRESH,
	MFX_COMP_AMOUNT,	//unused, always 127 (inf:1), see masterFx_convertRatioMix
	MFX_COMP_ATTACK,
	MFX_COMP_RELEASE,
	MFX_COMP_MIX,		//unused, always 100 (dry/wet)
	MFX_SCALE_ROOT,		//0 = C ... 11 = B
	MFX_SCALE_TYPE,		//enum ScaleEnum
	MFX_QUANT1,			//slot 1 plays only notes of the scale
	MFX_QUANT6 = MFX_QUANT1 + 5,
	MFX_SEND_FX1,		//slot 1 -> effect of the FX bus
	MFX_SEND_FX6 = MFX_SEND_FX1 + 5,
	MFX_SEND_RVB1,		//slot 1 -> reverb
	MFX_SEND_RVB6 = MFX_SEND_RVB1 + 5,
	MFX_RVB_USB,		//USB channels 3+4 -> reverb
	MFX_EQ_LOW,			//EQ_CENTER = 0 dB
	MFX_EQ_MID,
	MFX_EQ_HIGH,
	MFX_EQ_FREQ,		//of the mid band
	MFX_CLAUDIA_PITCH,	//claudia_semitones(), CLAUDIA_PITCH_CENTER = original pitch
	MFX_CLAUDIA_TEXTURE,
	MFX_CLAUDIA_GAIN,	//input gain, claudia_inputDb()
	MFX_CLAUDIA_FREEZE,	//0, 1
	NUM_MASTER_FX
};

//knob values 0-127, written by the UI, read once per block by the sound engine
extern volatile uint8_t masterFx_value[NUM_MASTER_FX];
//kits saved before there was a dry/wet: the first 8 values, with other curves for the ducking
//level and the release
#define NUM_MASTER_FX_V1	8
//test versions of 0.14 had two values of the compressor in the places of MFX_EQ_LOW and MFX_EQ_MID
#define NUM_MASTER_FX_TEST14	(MFX_EQ_LOW + 2)
//knob position of the EQ's bands for 0 dB (shown as 0)
#define EQ_CENTER			63
#define CLAUDIA_PITCH_CENTER	64
#define CLAUDIA_GAIN_CENTER		63	//(shown as 0)

//both effects off, the other knobs in a useful position
extern const uint8_t masterFx_defaults[NUM_MASTER_FX];

//value is in the range of the setting
uint8_t masterFx_isValid(uint8_t idx, uint8_t value);
void masterFx_set(uint8_t idx, uint8_t value);
//values with the curves of NUM_MASTER_FX_V1 -> the same settings now
void masterFx_convertV1(uint8_t* values);
//values of kits from when the compressor had a ratio and a dry/wet -> a ducking level as deep
void masterFx_convertRatioMix(uint8_t* values);

//gain of a send (also MFX_RVB_SEND, MFX_RVB_USB)
static inline float masterFx_sendGain(uint8_t value)
{
	return value * value * (1.f / (127.f * 127.f));
}
//the knob value in its unit (also used by the edit page)
float masterFx_unit(uint8_t idx, uint8_t value);

#endif /* MASTERFX_H_ */
