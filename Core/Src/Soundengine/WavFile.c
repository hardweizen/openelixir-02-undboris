/*
 * WavFile.c
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */
#include "Soundengine/WavFile.h"
#include "fatfs.h"
#include <string.h>

#define NO_NUMBER	0xff

//------------------------------------------------------------------------------------
static uint8_t wav_numberOf(const char* name)
{
	uint32_t n = 0;
	for(uint8_t i=0;i<3;i++)
	{
		if(name[i] < '0' || name[i] > '9')
			return NO_NUMBER;
		n = n * 10 + (uint32_t)(name[i] - '0');
	}
	return n < NUM_SAMPLES ? (uint8_t)n : NO_NUMBER;
}
//name of a WAV file, padded with 0
static uint8_t wav_name(const FILINFO* info, char* name)
{
	if(info->fattrib & (AM_DIR | AM_HID | AM_SYS))
		return 0;
	const char* dot = strrchr(info->fname, '.');
	if(!dot || strcmp(dot, ".WAV") != 0 || dot == info->fname || dot - info->fname > WAV_NAME_LEN)
		return 0;
	memset(name, 0, WAV_NAME_LEN);
	memcpy(name, info->fname, (size_t)(dot - info->fname));
	return 1;
}
uint8_t wavFile_scan(const char* folder, WavName* names)
{
	memset(names, 0, NUM_SAMPLES * sizeof(WavName));
	uint8_t numbered[NUM_SAMPLES/8] = { 0 };
	for(uint8_t pass=0;pass<2;pass++)
	{
		DIR dir;
		FILINFO info;
		if(f_opendir(&dir, folder) != FR_OK)
			break;
		while(f_readdir(&dir, &info) == FR_OK && info.fname[0])
		{
			char name[WAV_NAME_LEN];
			if(!wav_name(&info, name))
				continue;
			const uint8_t number = wav_numberOf(name);
			if(pass == 0)
			{
				if(number != NO_NUMBER && !names[number][0])
				{
					memcpy(names[number], name, WAV_NAME_LEN);
					numbered[number/8] |= (uint8_t)(1 << number%8);
				}
				continue;
			}
			if(number != NO_NUMBER && memcmp(names[number], name, WAV_NAME_LEN) == 0)
				continue;
			//into its place, the later ones move on by one
			for(uint32_t i=0;i<NUM_SAMPLES && name[0];i++)
			{
				if(numbered[i/8] & (1 << i%8))
					continue;
				if(names[i][0] && memcmp(name, names[i], WAV_NAME_LEN) > 0)
					continue;
				char other[WAV_NAME_LEN];
				memcpy(other, names[i], WAV_NAME_LEN);
				memcpy(names[i], name, WAV_NAME_LEN);
				memcpy(name, other, WAV_NAME_LEN);
			}
		}
		f_closedir(&dir);
	}
	uint8_t num = 0;
	for(uint32_t i=0;i<NUM_SAMPLES;i++)
		num += names[i][0] != 0;
	return num;
}
//------------------------------------------------------------------------------------
static void wav_path(const char* folder, const WavName name, char* path)
{
	strcpy(path, folder);
	strcat(path, "/");
	strncat(path, name, WAV_NAME_LEN);
	strcat(path, ".WAV");
}
uint8_t wavFile_info(const char* folder, const WavName name, FILINFO* info)
{
	char path[WAV_PATH_LEN];
	wav_path(folder, name, path);
	return f_stat(path, info) == FR_OK;
}
uint8_t wavFile_open(const char* folder, const WavName name)
{
	char path[WAV_PATH_LEN];
	wav_path(folder, name, path);
	return f_open(&SDFile, path, FA_OPEN_EXISTING | FA_READ) == FR_OK;
}
//------------------------------------------------------------------------------------
void wavFile_text(const WavName name, const uint8_t error, char* buf)
{
	static const char* const errors[] = { "", "no file", "no WAV", "16/24 bit?", "fragments", "read error", "no space", "bad format" };
	if(!name[0])
		strcpy(buf, "---");
	else if(error)
		strcpy(buf, errors[error]);
	else
	{
		memcpy(buf, name, WAV_NAME_LEN);
		buf[WAV_NAME_LEN] = 0;
	}
}
//------------------------------------------------------------------------------------
static uint32_t wav_le(const uint8_t* p, uint8_t size)
{
	uint32_t x = 0;
	while(size--)
		x = x << 8 | p[size];
	return x;
}
static uint8_t wav_read(void* to, const uint32_t size)
{
	UINT num;
	return f_read(&SDFile, to, size, &num) == FR_OK && num == size;
}
uint8_t wavFile_parse(WavFormat* format, const uint8_t all)
{
	uint8_t head[26];
	uint32_t pos = 12, size = 0;
	uint8_t hasFormat = 0;
	if(!wav_read(head, 12) || memcmp(head, "RIFF", 4) != 0 || memcmp(&head[8], "WAVE", 4) != 0)
		return WAV_NO_WAV;
	const uint32_t fileSize = f_size(&SDFile);
	for(;;)
	{
		if(pos + 8 > fileSize || f_lseek(&SDFile, pos) != FR_OK || !wav_read(head, 8))
			return WAV_NO_WAV;
		pos += 8;
		size = wav_le(&head[4], 4);
		if(memcmp(head, "data", 4) == 0)
			break;
		if(memcmp(head, "fmt ", 4) == 0)
		{
			const uint32_t used = size < sizeof(head) ? size : sizeof(head);
			if(used < 16 || !wav_read(head, used))
				return WAV_NO_WAV;
			uint32_t tag = wav_le(head, 2);
			if(tag == 0xfffe && used == sizeof(head))	//extensible
				tag = wav_le(&head[24], 2);
			const uint32_t channels = wav_le(&head[2], 2), rate = wav_le(&head[4], 4), bits = wav_le(&head[14], 2);
			const uint8_t common = tag == 1 && (bits == 16 || bits == 24) && rate <= 96000;
			const uint8_t rare = (tag == 1 && (bits == 16 || bits == 24 || bits == 32)) || (tag == 3 && bits == 32);
			if(channels < 1 || channels > 2 || rate < 4000 || rate > 192000 || !(common || (all && rare)))
				return all ? WAV_BAD_FORMAT : WAV_FORMAT;
			format->isFloat = tag == 3;
			format->channels = (uint8_t)channels;
			format->sampleBytes = (uint8_t)(bits / 8);
			format->rate = (float)rate;
			hasFormat = 1;
		}
		if(size >= fileSize - pos)
			return WAV_NO_WAV;
		pos += size + (size & 1);
	}
	if(!hasFormat)
		return WAV_NO_WAV;
	if(pos >= fileSize)
		return WAV_NO_WAV;
	if(size > fileSize - pos)		//a recording that wasn't finished
		size = fileSize - pos;
	format->numFrames = size / (format->sampleBytes * format->channels);
	format->position = pos;
	return format->numFrames ? WAV_OK : WAV_NO_WAV;
}
