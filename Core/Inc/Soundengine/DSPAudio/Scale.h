/*
 * Scale.h
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * One root note and scale per kit; every voice slot can be switched to play only its notes.
 * The settings are kit values (MFX_SCALE_ROOT ... in MasterFx.h). VoiceSlot.c applies them to
 * the sum of coarse tuning and played note.
 */
#ifndef SCALE_H_
#define SCALE_H_

#include <stdint.h>

//stored in the kit: only append. Names: scaleNames, scaleLongNames (MenuText.h)
enum ScaleEnum
{
	SCALE_MAJOR,
	SCALE_MINOR,
	SCALE_MINOR_PENTATONIC,
	SCALE_MAJOR_PENTATONIC,
	SCALE_BLUES,
	SCALE_DORIAN,
	SCALE_PHRYGIAN,
	SCALE_HARMONIC_MINOR,
	SCALE_ROOT_FIFTH,
	NUM_SCALES
};

//the slot plays only notes of the kit's scale
uint8_t scale_isOn(const uint8_t slot);
//the nearest note (0-127) of the kit's scale, the lower one if two are as near
uint8_t scale_quantize(const int16_t note);
/** is the note this many semitones (0-11) above the root in the kit's scale? */
uint8_t scale_hasInterval(uint8_t interval);
/** notes per octave of the kit's scale */
uint8_t scale_numNotes(void);
/** the note this many notes of the kit's scale above (< 0: below) a note; may be out of 0-127 */
int16_t scale_move(int16_t note, int8_t notes);
/** how many notes of the kit's scale b is above a (< 0: below) */
int8_t scale_distance(int16_t a, int16_t b);

#endif /* SCALE_H_ */
