/*
 * MasterEq.h
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * Three band EQ on both outputs like that of a DJ mixer: low shelf, mid bell
 * with a movable frequency, high shelf. Behind
 * the master compressor, in front of the DJ filter and the limiter. Settings of the kit (MFX_EQ_LOW ...,
 * MasterFx.h). A band in the center takes no CPU time; with all of them there, the output
 * is bit-identical to no EQ.
 */
#ifndef MASTEREQ_H_
#define MASTEREQ_H_

#include <stdint.h>

/** filters the two interleaved stereo mix buffers of one block in place */
void masterEq_process(int32_t* mix, int32_t* mix2);

#endif /* MASTEREQ_H_ */
