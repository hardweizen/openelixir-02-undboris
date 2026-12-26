/*
 * MikadoGenerator.h
 *
 * Copyright (C) 2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Mikado: random patterns for a track, with one value for the rhythm (density) and one for the notes (range). A new
 * pattern is thrown when a value starts to move. While it goes on moving the throw stays the same and gets denser or
 * wider. The result are normal steps in the pattern. 0 (off) brings back what was there before.
 */

#ifndef MIKADOGENERATOR_H_
#define MIKADOGENERATOR_H_

#include <stdint.h>

#define MIKADO_MAX_DENSITY	100		//% of the steps
#define MIKADO_MAX_RANGE	24		//semitones up and down from the root note

/** the values belong to this track, both start off. Does nothing if it is open for this track already */
void mikado_open(uint8_t trackNr, uint8_t patternNr);
/** keeps the pattern and forgets the one before it */
void mikado_close(void);
uint8_t mikado_getDensity(void);
uint8_t mikado_getRange(void);
/** call them for each movement, also if the value is at its end and stays the same */
void mikado_setDensity(uint8_t density);
void mikado_setRange(uint8_t range);
/** Call it in the main loop: writes a throw into the pattern, one step per call. All at once would take longer than the
 * main loop may, it also renders the audio. Returns 1 when a new rhythm is complete */
uint8_t mikado_process(void);

#endif /* MIKADOGENERATOR_H_ */
