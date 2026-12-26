/*
 * WavFile.h
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 *
 * WAV and AIFF files on the card for the engines "stream" and "wavetable": the numbered list of a folder and the
 * format of a file. One file at a time (SDFile).
 */
#ifndef WAVFILE_H_
#define WAVFILE_H_

#include <stdint.h>
#include "ff.h"

#define NUM_SAMPLES			128
#define WAV_NAME_LEN		8		//without ".WAV" or ".AIF" (the card's short names)
#define WAV_PATH_LEN		96		//of a file, with folders

//a name shorter than WAV_NAME_LEN is padded with 0, first character 0: no file with this number
typedef char WavName[WAV_NAME_LEN];

typedef struct
{
	uint32_t position;		//of the first frame in the file
	uint32_t numFrames;
	float rate;				//Hz
	uint8_t channels;		//1 or 2
	uint8_t sampleBytes;	//2 or 3, with all formats also 4
	uint8_t isFloat;
	uint8_t isBig;			//AIFF: the highest byte of a sample comes first
} WavFormat;

enum WavError { WAV_OK, WAV_NO_FILE, WAV_NO_WAV, WAV_FORMAT, WAV_FRAGMENTS, WAV_READ, WAV_NO_SPACE, WAV_BAD_FORMAT, NUM_WAV_ERRORS };

/** The files of a folder: a name that starts with three digits up to 127 has this number, the others fill the rest in
 *  alphabetical order. Returns how many there are */
uint8_t wavFile_scan(const char* folder, WavName* names);
/** opens it as SDFile, returns 0 if that fails */
uint8_t wavFile_open(const char* folder, const WavName name);
/** size and date of a file, returns 0 if that fails */
uint8_t wavFile_info(const char* folder, const WavName name, FILINFO* info);
/** the format of the open file, returns enum WavError. all: also 32 bit and float, up to 192 kHz */
uint8_t wavFile_parse(WavFormat* format, const uint8_t all);
/** up to 10 characters: the name, or why the file can't be played */
void wavFile_text(const WavName name, const uint8_t error, char* buf);

#endif /* WAVFILE_H_ */
