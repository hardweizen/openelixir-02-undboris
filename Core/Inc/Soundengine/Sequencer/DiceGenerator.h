/*
 * DiceGenerator.h
 *
 * Copyright (C) 2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Random patterns for a track, with one value for the rhythm (density) and one for the notes (range). A new pattern is
 * rolled when a value starts to move. While it goes on moving the roll stays the same and gets denser or wider.
 * The result are normal steps in the pattern. 0 (off) brings back what was there before.
 */

#ifndef DICEGENERATOR_H_
#define DICEGENERATOR_H_

#include <stdint.h>

#define DICE_MAX_DENSITY	100		//% of the steps
#define DICE_MAX_RANGE		24		//semitones up and down from the root note

/** the values belong to this track, both start off. Does nothing if it is open for this track already */
void dice_open(uint8_t trackNr, uint8_t patternNr);
/** keeps the pattern and forgets the one before it */
void dice_close(void);
uint8_t dice_getDensity(void);
uint8_t dice_getRange(void);
/** call them for each movement, also if the value is at its end and stays the same */
void dice_setDensity(uint8_t density);
void dice_setRange(uint8_t range);

#endif /* DICEGENERATOR_H_ */
