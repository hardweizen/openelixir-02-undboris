/*
 * Scale.c
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 */
#include "Soundengine/DSPAudio/Scale.h"
#include "Soundengine/DSPAudio/MasterFx.h"

//bit n: the note n semitones above the root
#define N(n)	(1u<<(n))
static const uint16_t scale_notes[NUM_SCALES] =
{
	N(0)|N(2)|N(4)|N(5)|N(7)|N(9)|N(11),	//major
	N(0)|N(2)|N(3)|N(5)|N(7)|N(8)|N(10),	//minor
	N(0)|N(3)|N(5)|N(7)|N(10),				//minor pentatonic
	N(0)|N(2)|N(4)|N(7)|N(9),				//major pentatonic
	N(0)|N(3)|N(5)|N(6)|N(7)|N(10),			//blues
	N(0)|N(2)|N(3)|N(5)|N(7)|N(9)|N(10),	//dorian
	N(0)|N(1)|N(3)|N(5)|N(7)|N(8)|N(10),	//phrygian
	N(0)|N(2)|N(3)|N(5)|N(7)|N(8)|N(11),	//harmonic minor
	N(0)|N(7),								//root and fifth
};
#undef N
//---------------------------------------------------
uint8_t scale_isOn(const uint8_t slot)
{
	return masterFx_value[MFX_QUANT1 + slot] != 0;
}
//---------------------------------------------------
uint8_t scale_quantize(const int16_t note)
{
	const uint8_t root = masterFx_value[MFX_SCALE_ROOT] % 12;
	const uint8_t type = masterFx_value[MFX_SCALE_TYPE];
	const uint16_t notes = scale_notes[type < NUM_SCALES ? type : SCALE_MAJOR];
	const int16_t n = note < 0 ? 0 : note > 127 ? 127 : note;
	for(int16_t d=0;d<12;d++)
	{
		if(n-d >= 0 && (notes & (1u << ((n-d + 12-root) % 12))))
			return (uint8_t)(n-d);
		if(n+d <= 127 && (notes & (1u << ((n+d + 12-root) % 12))))
			return (uint8_t)(n+d);
	}
	return (uint8_t)n;
}
