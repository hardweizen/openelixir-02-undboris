/*
 * SampleMemory.c
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */
#include "Soundengine/SampleMemory.h"
#include "Soundengine/SampleStream.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/Sequencer/sequencer.h"
#include "Soundengine/cs4344_cs5343.h"
#include "Soundengine/DSPAudio/WavetableSource.h"
#include "fatfs.h"
#include <string.h>

#define FOLDER			"WAVETA"		//"wavetable": the card's short names have 8 letters, "WAVETA~1"
#define MAGIC			0x33425457u		//"WTB3"

typedef struct
{
	WavName name;
	uint32_t first;			//frame in SampleMemory.data
	uint32_t numFrames;		//0: not loaded
	uint32_t cycle;			//frames of one cycle of a ready-made wavetable, else 0
	uint32_t error;			//enum WavError
} SampleEntry;

#define WAVETABLE_CYCLE	2048
#define DATA_FRAMES		((SAMPLE_MEMORY_SIZE - 20 - NUM_WAVETABLES * sizeof(SampleEntry)) / 2)
typedef struct
{
	uint32_t magic;			//written last
	uint32_t numFiles;
	uint32_t numLoaded;
	uint32_t numFrames;		//in use
	uint32_t folder;		//of the files on the card: memory_folderHash
	SampleEntry entries[NUM_WAVETABLES];	//the loaded files, then those that failed
	int16_t data[DATA_FRAMES];
} SampleMemory;
_Static_assert(sizeof(SampleMemory) <= SAMPLE_MEMORY_SIZE, "SampleMemory doesn't fit into its flash sectors");

static const SampleMemory* const memory = (const SampleMemory*)SAMPLE_MEMORY_BASE;
static volatile uint8_t memory_busy;

//------------------------------------------------------------------------------------
static uint8_t memory_isValid(void)
{
	return !memory_busy && memory->magic == MAGIC;
}
static const SampleEntry* memory_entry(const uint8_t number)
{
	//without a file it is still erased
	return memory_isValid() && number < NUM_WAVETABLES && memory->entries[number].error != 0xffffffffu ? &memory->entries[number] : NULL;
}
uint8_t sampleMemory_get(const uint8_t number, FlashSample* sample)
{
	const SampleEntry* e = memory_entry(number);
	if(!e || e->numFrames < SAMPLE_MIN_FRAMES || e->first > DATA_FRAMES || e->numFrames > DATA_FRAMES - e->first)
		return 0;
	sample->data = &memory->data[e->first];
	sample->numFrames = e->numFrames;
	sample->cycle = e->cycle;
	return 1;
}
//------------------------------------------------------------------------------------
void sampleMemory_name(const uint8_t number, char* buf)
{
	const SampleEntry* e = memory_entry(number);
	if(!e)
		strcpy(buf, "---");
	else
		wavFile_text(e->name, e->error < NUM_WAV_ERRORS ? (uint8_t)e->error : WAV_READ, buf);
}
uint8_t sampleMemory_failed(const uint8_t number, char* name, char* reason)
{
	const SampleEntry* e = memory_entry(number);
	if(!e || e->error == WAV_OK)
		return 0;
	wavFile_text(e->name, WAV_OK, name);
	sampleMemory_name(number, reason);
	return 1;
}
//------------------------------------------------------------------------------------
uint8_t sampleMemory_numLoaded(void)
{
	return memory_isValid() ? (uint8_t)memory->numLoaded : 0;
}
void sampleMemory_info(SampleMemoryInfo* info)
{
	const uint8_t valid = memory_isValid();
	info->loaded = valid ? (uint8_t)memory->numLoaded : 0;
	info->files = valid ? (uint8_t)memory->numFiles : 0;
	info->percent = valid ? (uint8_t)((memory->numFrames * 100 + DATA_FRAMES - 1) / DATA_FRAMES) : 0;
}
//------------------------------------------------------------------------------------
//the CPU stands still while a sector is erased, interrupts included: about a second each
static uint8_t memory_erase(void)
{
	//with two banks these sector numbers would be the firmware
	if(!(FLASH->OPTCR & FLASH_OPTCR_nDBANK))
		return 0;
	FLASH_EraseInitTypeDef erase = { .TypeErase = FLASH_TYPEERASE_SECTORS, .Sector = FLASH_SECTOR_6, .NbSectors = 2, .VoltageRange = FLASH_VOLTAGE_RANGE_3 };
	uint32_t error;
	const uint8_t ok = HAL_FLASHEx_Erase(&erase, &error) == HAL_OK;
	SCB_InvalidateDCache_by_Addr((uint32_t*)SAMPLE_MEMORY_BASE, SAMPLE_MEMORY_SIZE);
	return ok;
}
//size: a multiple of 4
static uint8_t memory_write(const void* to, const void* from, const uint32_t size)
{
	const uint32_t address = (uint32_t)(uintptr_t)to;
	const uint32_t* const words = from;
	for(uint32_t i=0;i<size/4;i++)
	{
		if(HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, address + 4*i, words[i]) != HAL_OK)
			return 0;
	}
	SCB_InvalidateDCache_by_Addr((uint32_t*)(uintptr_t)(address & ~31u), (int32_t)(size + (address & 31u)));
	return memcmp(to, from, size) == 0;
}
//------------------------------------------------------------------------------------
//frames of the file to 16 bit mono, in the same place. An odd number gets a silent one behind it
static void memory_convert(uint8_t* buf, const uint32_t num, const WavFormat* format)
{
	int16_t* const out = (int16_t*)buf;
	const uint8_t* in = buf;
	for(uint32_t i=0;i<num;i++)
	{
		int32_t sum = 0;		//24 bit
		for(uint8_t c=0;c<format->channels;c++)
		{
			uint32_t x = 0;
			for(uint8_t b=0;b<format->sampleBytes;b++)
				x = format->isBig ? x << 8 | *in++ : x >> 8 | (uint32_t)*in++ << 24;
			if(format->isBig)
				x <<= 32 - 8 * format->sampleBytes;
			if(format->isFloat)
			{
				float f;
				memcpy(&f, &x, sizeof(f));
				sum += f >= 1.f ? 0x7fffff : f > -1.f ? (int32_t)(f * 8388607.f) : -0x7fffff;	//(not a number: -1)
			}
			else
				sum += (int32_t)x >> 8;
		}
		if(format->channels == 2)
			sum >>= 1;
		sum = (sum + 128) >> 8;
		out[i] = (int16_t)(sum > 32767 ? 32767 : sum);
	}
	if(num & 1)
		out[num] = 0;
}
//the mean of each step frames, in the same place
static void memory_shrink(int16_t* x, const uint32_t num, const uint32_t step)
{
	for(uint32_t n=0;n<num/step;n++)
	{
		int32_t sum = 0;
		for(uint32_t i=0;i<step;i++)
			sum += x[n*step+i];
		x[n] = (int16_t)(sum / (int32_t)step);
	}
}
//------------------------------------------------------------------------------------
//the open file into the flash from the frame *next on, which moves behind all that is written (also if the file fails
//half-way). returns enum WavError; flashOk: 0 if the flash can't be written
static uint8_t memory_loadOpened(SampleEntry* e, uint32_t* next, uint8_t* flashOk)
{
	WavFormat format;
	const uint8_t error = wavFile_parse(&format, 1);
	if(error)
		return error;
	if(format.numFrames < SAMPLE_MIN_FRAMES)
		return WAV_NO_WAV;
	//Ready-made wavetables have cycles of 2048 samples: 4 become one, the engine uses 512 points at most
	const uint32_t shrink = format.numFrames % WAVETABLE_CYCLE == 0 ? WAVETABLE_CYCLE / WAVETABLE_TABLE_SIZE : 1;
	if(format.numFrames / shrink > (DATA_FRAMES & ~1u) - *next)
		return WAV_NO_SPACE;
	if(f_lseek(&SDFile, format.position) != FR_OK)
		return WAV_READ;

	const uint32_t first = *next;
	const uint32_t frameSize = format.channels * format.sampleBytes;
	const uint32_t most = sizeof(sampleStream_ring) / frameSize & ~7u;
	for(uint32_t done=0;done<format.numFrames;)
	{
		const uint32_t left = format.numFrames - done;
		const uint32_t num = left < most ? left : most;
		UINT size;
		if(f_read(&SDFile, sampleStream_ring, num * frameSize, &size) != FR_OK || size != num * frameSize)
			return WAV_READ;
		memory_convert(sampleStream_ring, num, &format);
		if(shrink > 1)
			memory_shrink((int16_t*)sampleStream_ring, num, shrink);
		const uint32_t even = (num / shrink + 1) & ~1u;
		const uint8_t ok = memory_write(&memory->data[*next], sampleStream_ring, even * 2);
		*next += even;
		if(!ok)
		{
			*flashOk = 0;
			return WAV_READ;
		}
		done += num;
	}
	e->first = first;
	e->numFrames = format.numFrames / shrink;
	e->cycle = shrink > 1 ? WAVETABLE_TABLE_SIZE : 0;
	return WAV_OK;
}
//------------------------------------------------------------------------------------
//the outputs repeat the last block while nothing is rendered: silence
void sampleMemory_mute(void)
{
	memset(dma_buffer, 0, sizeof(dma_buffer));
	memset(dma_buffer2, 0, sizeof(dma_buffer2));
	for(uint8_t i=0;i<NUM_VOICE_SLOTS;i++)
	{
		if(voiceSlots[i].engine == ENGINE_WAVETABLE)
			wavetable_forget(&voiceSlots[i].u.shard.e.wavetable);
	}
}
static uint8_t memory_findFolder(char* path)
{
	DIR dir;
	FILINFO info;
	uint8_t found = 0;
	if(f_opendir(&dir, "/") != FR_OK)
		return 0;
	while(!found && f_readdir(&dir, &info) == FR_OK && info.fname[0])
		found = (info.fattrib & AM_DIR) && strncmp(info.fname, FOLDER, sizeof(FOLDER) - 1) == 0;
	f_closedir(&dir);
	if(found)
	{
		path[0] = '/';
		strcpy(&path[1], info.fname);
	}
	return found;
}
//names, sizes and dates of the files that are loaded from the folder
static uint32_t memory_folderHash(const char* folder, const WavName* names)
{
	uint32_t hash = 2166136261u;
	uint8_t num = 0;
	for(uint8_t i=0;i<NUM_SAMPLES && num<NUM_WAVETABLES;i++)
	{
		if(!names[i][0])
			continue;
		num++;
		FILINFO info;
		uint32_t about[4] = { 0 };
		if(wavFile_info(folder, names[i], &info))
		{
			about[0] = (uint32_t)info.fsize;
			about[1] = info.fdate;
			about[2] = info.ftime;
		}
		about[3] = i;
		for(uint8_t c=0;c<WAV_NAME_LEN;c++)
			hash = (hash ^ (uint8_t)names[i][c]) * 16777619u;
		for(uint8_t c=0;c<4;c++)
			hash = (hash ^ (about[c] & 0xffffu)) * 16777619u, hash = (hash ^ about[c] >> 16) * 16777619u;
	}
	return hash;
}
uint8_t sampleMemory_hasChanged(void)
{
	if(BSP_SD_IsDetected() != SD_PRESENT || SDFatFS.fs_type == 0)
		return 0;
	WavName* const names = sampleStream_lend();
	char folder[sizeof(((FILINFO*)0)->fname) + 1];
	const uint8_t changed = memory_findFolder(folder) && wavFile_scan(folder, names)
			&& (!memory_isValid() || memory_folderHash(folder, names) != memory->folder);
	sampleStream_scan();
	return changed;
}
uint8_t sampleMemory_load(void (*progress)(const char* name))
{
	if(BSP_SD_IsDetected() != SD_PRESENT || SDFatFS.fs_type == 0)
		return SAMPLE_LOAD_NO_CARD;
	WavName* const names = sampleStream_lend();
	char folder[sizeof(((FILINFO*)0)->fname) + 1];
	const uint8_t numFiles = memory_findFolder(folder) ? wavFile_scan(folder, names) : 0;
	if(numFiles == 0)
	{
		sampleStream_scan();
		return SAMPLE_LOAD_NO_FILES;
	}

	seq_setRunning(0);
	memory_busy = 1;
	sampleMemory_mute();
	progress(NULL);
	const uint32_t folderHash = memory_folderHash(folder, names);
	uint32_t numFrames = 0, numLoaded = 0, numFailed = 0;
	SampleEntry failed[NUM_WAVETABLES];
	HAL_FLASH_Unlock();
	__HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_EOP | FLASH_FLAG_OPERR | FLASH_FLAG_WRPERR | FLASH_FLAG_PGAERR | FLASH_FLAG_PGPERR | FLASH_FLAG_ERSERR);
	uint8_t flashOk = memory_erase();
	//the first files of the folder, without gaps between their numbers
	for(uint8_t i=0;i<NUM_SAMPLES && numLoaded + numFailed < NUM_WAVETABLES && flashOk;i++)
	{
		if(!names[i][0])
			continue;
		SampleEntry e = { .error = WAV_NO_FILE };
		memcpy(e.name, names[i], sizeof(WavName));
		char text[12];
		wavFile_text(e.name, WAV_OK, text);
		progress(text);
		if(wavFile_open(folder, names[i]))
		{
			e.error = memory_loadOpened(&e, &numFrames, &flashOk);
			f_close(&SDFile);
		}
		if(e.error)
			failed[numFailed++] = e;
		else
			flashOk = memory_write(&memory->entries[numLoaded++], &e, sizeof(e));
	}
	for(uint8_t i=0;i<numFailed && flashOk;i++)
		flashOk = memory_write(&memory->entries[numLoaded + i], &failed[i], sizeof(failed[i]));
	if(flashOk)
	{
		const uint32_t head[5] = { MAGIC, numFiles, numLoaded, numFrames, folderHash };
		flashOk = memory_write(&memory->numFiles, &head[1], 16) && memory_write(&memory->magic, &head[0], 4);
	}
	HAL_FLASH_Lock();
	memory_busy = 0;
	sampleStream_scan();
	return flashOk ? SAMPLE_LOAD_OK : SAMPLE_LOAD_FLASH;
}
