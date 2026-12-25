/*
 * Claudia.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * Claudia: a granular effect for the FX bus after the granular mode of Mutable Instruments Clouds
 * (Emilie Gillet, MIT license, see NOTICE.md), with its grain scheduler, levels, diffuser and feedback.
 * It records its input into FX_BUFFER (1.49 s, mono, half the sample rate), which it shares with the
 * delay: only one of them can run. Position, size, density and feedback are the four parameters of the
 * effect (fxBus.parameter), the others belong to the kit (MFX_CLAUDIA_PITCH ..., MasterFx.h).
 */

#ifndef CLAUDIA_H_
#define CLAUDIA_H_

#include <stdint.h>

//an empty recording, also clears FX_BUFFER
void claudia_init(void);
/** one block. in: interleaved stereo, out: interleaved stereo, added to it (channels 1: only the left one)
 *  param: position, size, density, feedback [0:1] */
void claudia_process(const float* param, const int16_t* in, int32_t* out, uint8_t channels);

/** pitch of the grains in semitones for a value of MFX_CLAUDIA_PITCH */
float claudia_semitones(uint8_t value);
/** input gain in dB for a value of MFX_CLAUDIA_GAIN */
float claudia_inputDb(uint8_t value);
/** length of a grain in ms, before a high pitch shortens it */
float claudia_grainMs(float size);
/** distance to the recording in ms */
float claudia_positionMs(float position, float size, float ratio);
/** grains at a time, 0 around the center. Negative: at even distances */
float claudia_grains(float density);

#endif /* CLAUDIA_H_ */
