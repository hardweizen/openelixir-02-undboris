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
static uint16_t scale_ofKit(void)
{
	const uint8_t type = masterFx_value[MFX_SCALE_TYPE];
	return scale_notes[type < NUM_SCALES ? type : SCALE_MAJOR];
}
//---------------------------------------------------
uint8_t scale_isOn(const uint8_t slot)
{
	return masterFx_value[MFX_QUANT1 + slot] != 0;
}
//---------------------------------------------------
uint8_t scale_quantize(const int16_t note)
{
	const uint8_t root = masterFx_value[MFX_SCALE_ROOT] % 12;
	const uint16_t notes = scale_ofKit();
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
//---------------------------------------------------
uint8_t scale_hasInterval(const uint8_t interval)
{
	return (scale_ofKit() >> interval) & 1;
}
//---------------------------------------------------
uint8_t scale_numNotes(void)
{
	uint8_t n = 0;
	for(uint16_t notes=scale_ofKit();notes;notes&=notes-1) n++;
	return n;
}
//---------------------------------------------------
int16_t scale_move(int16_t note, int8_t notes)
{
	const uint8_t root = masterFx_value[MFX_SCALE_ROOT] % 12;
	const uint16_t inScale = scale_ofKit();
	const int8_t dir = notes < 0 ? -1 : 1;
	while(notes)
	{
		note += dir;
		//(+120: never negative, two octaves below 0 at most)
		if(inScale & (1u << ((note + 120 + 12-root) % 12)))
			notes -= dir;
	}
	return note;
}
//---------------------------------------------------
int8_t scale_distance(const int16_t a, const int16_t b)
{
	//whole octaves first, then note by note
	const uint8_t root = masterFx_value[MFX_SCALE_ROOT] % 12;
	const uint16_t inScale = scale_ofKit();
	const int8_t dir = b < a ? -1 : 1;
	const int16_t semitones = (b - a) * dir;
	int8_t notes = (int8_t)(semitones / 12 * scale_numNotes());
	for(int16_t i=semitones%12;i>0;i--)
	{
		if(inScale & (1u << ((a + i*dir + 120 + 12-root) % 12)))
			notes++;
	}
	return notes * dir;
}
