/*
 * SampleMemory.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * The files of the engine "wavetable": copied from the folder "wavetable" of the card into the upper half
 * of the flash, 16 bit mono. They stay there without the card and without power. The linker script keeps the firmware out of this area.
 */
#ifndef SAMPLEMEMORY_H_
#define SAMPLEMEMORY_H_

#include <stdint.h>
#include "Soundengine/WavFile.h"

#define SAMPLE_MEMORY_BASE	0x08080000u		//flash sectors 6 and 7
#define SAMPLE_MEMORY_SIZE	(512u * 1024u)
#define SAMPLE_MIN_FRAMES	16
#define NUM_WAVETABLES		5			//files

typedef struct
{
	const int16_t* data;
	uint32_t numFrames;
	uint32_t cycle;			//frames of one cycle of a ready-made wavetable, else 0
} FlashSample;

typedef struct
{
	uint8_t loaded;			//files in the flash
	uint8_t files;			//in the folder when they were loaded, also those beyond NUM_WAVETABLES
	uint8_t percent;		//of the space in use
} SampleMemoryInfo;

/** The loaded files have the numbers from 0 on without gaps, those that failed the ones behind. Returns 0 if there is
 *  no sample with this number */
uint8_t sampleMemory_get(const uint8_t number, FlashSample* sample);
/** its file name, or why the file wasn't loaded (up to 10 characters) */
void sampleMemory_name(const uint8_t number, char* buf);
/** returns 1 if the file with this number wasn't loaded, with its name and the reason */
uint8_t sampleMemory_failed(const uint8_t number, char* name, char* reason);
uint8_t sampleMemory_numLoaded(void);
void sampleMemory_info(SampleMemoryInfo* info);

/** 1 if the first files of the folder aren't the ones in the flash (name, size, date), or nothing was loaded yet.
 *  Without a card or without files: 0 */
uint8_t sampleMemory_hasChanged(void);
enum SampleMemoryResult { SAMPLE_LOAD_OK, SAMPLE_LOAD_NO_CARD, SAMPLE_LOAD_NO_FILES, SAMPLE_LOAD_FLASH };
/** Replaces the samples by the first files in the folder. Takes some seconds without sound, stops the sequencer.
 *  progress: called before each file, and with NULL before the flash is erased */
uint8_t sampleMemory_load(void (*progress)(const char* name));
/** silence until the next block is calculated: what the codec repeats when the main loop is held up */
void sampleMemory_mute(void);

#endif /* SAMPLEMEMORY_H_ */
