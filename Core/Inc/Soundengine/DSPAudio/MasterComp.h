/*
 * MasterComp.h
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * Master compressor on both outputs, in front of the DJ filter and the limiter.
 * Its side chain always is voice 1 (whatever that is routed to), so it ducks
 * the mix and the incoming USB audio. Voice 1 itself keeps its level, unless it
 * plays through the FX bus. Audio on the USB outputs is not ducked.
 */
#ifndef MASTERCOMP_H_
#define MASTERCOMP_H_

#include <stdint.h>

/** call after voice 1 was added to the empty mix buffers: key is the voice's block, the
 *  buffers are kept as the part of the mix that is not ducked */
void masterComp_key(const int16_t* key, const int32_t* mix, const int32_t* mix2);
/** duck the complete mix. Returns the gain of each frame for other signals, NULL when off */
const float* masterComp_process(int32_t* mix, int32_t* mix2);

#endif /* MASTERCOMP_H_ */
