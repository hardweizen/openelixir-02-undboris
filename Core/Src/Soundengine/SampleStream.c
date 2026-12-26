/*
 * SampleStream.c
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */
#include "Soundengine/SampleStream.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/Soundengine.h"
#include "Soundengine/config.h"
#include "fatfs.h"
#include <string.h>

#define FOLDER				"/samples"
#define NAME_LEN			8			//without ".WAV" (the card's short names)
#define READ_MAX			8			//sectors per read
#define READ_MIN			4
#define READ_TIMEOUT_MS		500
#define SETTLE_MS			50			//a number that nothing plays yet is loaded when it has been the same this long
#define MAX_FRAGMENTS		32

extern SD_HandleTypeDef hsd1;

SampleStream sampleStream;
//(DTCM: the DMA gets there and it isn't cached)
INDTCMZ uint8_t sampleStream_ring[SAMPLE_RING_SECTORS * SAMPLE_SECTOR] __attribute__((aligned(32)));
volatile SampleStreamStats sampleStream_stats = { .lowest = SAMPLE_RING_SECTORS };

enum LoadError { LOAD_OK, LOAD_NO_FILE, LOAD_NO_WAV, LOAD_FORMAT, LOAD_FRAGMENTS, LOAD_READ };
static uint8_t stream_error;

//file names without ".WAV", first character 0: none
static char stream_names[NUM_SAMPLES][NAME_LEN];

//where the file is on the card: FatFs' cluster link map (length and first cluster of each fragment)
static DWORD stream_map[2 + 2*MAX_FRAGMENTS];
static uint32_t stream_firstSector;		//of the file: the one with the first frame

static uint32_t stream_next;			//the sector to read next
static uint8_t stream_reading;			//sectors of the running read, 0: none
static uint32_t stream_readGeneration;
static uint32_t stream_readStart;		//cycle counter
static uint32_t stream_readTick;
static volatile uint8_t stream_done;	//set by the interrupt

//------------------------------------------------------------------------------------
void sampleStream_resetStats(void)
{
	sampleStream_stats.waitPeakUs = 0;
	sampleStream_stats.lowest = SAMPLE_RING_SECTORS;
	sampleStream_stats.gaps = 0;
	sampleStream_stats.errors = 0;
}
//------------------------------------------------------------------------------------
uint8_t sampleStream_slot(void)
{
	uint8_t slot = 0;
	while(slot < NUM_VOICE_SLOTS && voiceSlots[slot].engine != ENGINE_STREAM)
		slot++;
	return slot;
}
static SampleSource* stream_source(void)
{
	const uint8_t slot = sampleStream_slot();
	return slot < NUM_VOICE_SLOTS ? &voiceSlots[slot].u.shard.e.sample : NULL;
}
uint8_t sampleStream_isPlaying(void)
{
	const SampleSource* s = stream_source();
	return s && s->playing;
}
//------------------------------------------------------------------------------------
//the list: a name that starts with three digits up to 127 has this number, the others fill the rest in
//alphabetical order
static uint8_t stream_numberOf(const char* name)
{
	uint32_t n = 0;
	for(uint8_t i=0;i<3;i++)
	{
		if(name[i] < '0' || name[i] > '9')
			return SAMPLE_NONE;
		n = n * 10 + (uint32_t)(name[i] - '0');
	}
	return n < NUM_SAMPLES ? (uint8_t)n : SAMPLE_NONE;
}
//name of a WAV file, padded with 0
static uint8_t stream_wavName(const FILINFO* info, char* name)
{
	if(info->fattrib & (AM_DIR | AM_HID | AM_SYS))
		return 0;
	const char* dot = strrchr(info->fname, '.');
	if(!dot || strcmp(dot, ".WAV") != 0 || dot == info->fname || dot - info->fname > NAME_LEN)
		return 0;
	memset(name, 0, NAME_LEN);
	memcpy(name, info->fname, (size_t)(dot - info->fname));
	return 1;
}
void sampleStream_scan(void)
{
	memset(stream_names, 0, sizeof(stream_names));
	uint8_t numbered[NUM_SAMPLES/8] = { 0 };
	for(uint8_t pass=0;pass<2;pass++)
	{
		DIR dir;
		FILINFO info;
		if(f_opendir(&dir, FOLDER) != FR_OK)
			break;
		while(f_readdir(&dir, &info) == FR_OK && info.fname[0])
		{
			char name[NAME_LEN];
			if(!stream_wavName(&info, name))
				continue;
			const uint8_t number = stream_numberOf(name);
			if(pass == 0)
			{
				if(number != SAMPLE_NONE && !stream_names[number][0])
				{
					memcpy(stream_names[number], name, NAME_LEN);
					numbered[number/8] |= (uint8_t)(1 << number%8);
				}
				continue;
			}
			if(number != SAMPLE_NONE && memcmp(stream_names[number], name, NAME_LEN) == 0)
				continue;
			//into its place, the later ones move on by one
			for(uint32_t i=0;i<NUM_SAMPLES && name[0];i++)
			{
				if(numbered[i/8] & (1 << i%8))
					continue;
				if(stream_names[i][0] && memcmp(name, stream_names[i], NAME_LEN) > 0)
					continue;
				char other[NAME_LEN];
				memcpy(other, stream_names[i], NAME_LEN);
				memcpy(stream_names[i], name, NAME_LEN);
				memcpy(name, other, NAME_LEN);
			}
		}
		f_closedir(&dir);
	}
	SampleSource* s = stream_source();
	if(s)
		s->loaded = s->failed = SAMPLE_NONE;
}
//------------------------------------------------------------------------------------
void sampleStream_name(const uint8_t number, char* buf)
{
	static const char* const errors[] = { "", "no file", "no WAV", "16/24 bit?", "fragments", "read error" };
	const SampleSource* s = stream_source();
	if(number >= NUM_SAMPLES || !stream_names[number][0])
		strcpy(buf, "---");
	else if(s && s->failed == number)
		strcpy(buf, errors[stream_error]);
	else
	{
		memcpy(buf, stream_names[number], NAME_LEN);
		buf[NAME_LEN] = 0;
	}
}
//------------------------------------------------------------------------------------
static uint32_t stream_le(const uint8_t* p, uint8_t size)
{
	uint32_t x = 0;
	while(size--)
		x = x << 8 | p[size];
	return x;
}
static uint8_t stream_read(void* to, const uint32_t size)
{
	UINT num;
	return f_read(&SDFile, to, size, &num) == FR_OK && num == size;
}
//the format and the first byte of the audio data
static uint8_t stream_parse(uint32_t* data)
{
	uint8_t head[26];
	uint32_t pos = 12, size = 0;
	uint8_t hasFormat = 0;
	if(!stream_read(head, 12) || memcmp(head, "RIFF", 4) != 0 || memcmp(&head[8], "WAVE", 4) != 0)
		return LOAD_NO_WAV;
	const uint32_t fileSize = f_size(&SDFile);
	for(;;)
	{
		if(pos + 8 > fileSize || f_lseek(&SDFile, pos) != FR_OK || !stream_read(head, 8))
			return LOAD_NO_WAV;
		pos += 8;
		size = stream_le(&head[4], 4);
		if(memcmp(head, "data", 4) == 0)
			break;
		if(memcmp(head, "fmt ", 4) == 0)
		{
			const uint32_t used = size < sizeof(head) ? size : sizeof(head);
			if(used < 16 || !stream_read(head, used))
				return LOAD_NO_WAV;
			uint32_t tag = stream_le(head, 2);
			if(tag == 0xfffe && used == sizeof(head))	//extensible
				tag = stream_le(&head[24], 2);
			const uint32_t channels = stream_le(&head[2], 2), rate = stream_le(&head[4], 4), bits = stream_le(&head[14], 2);
			if(tag != 1 || channels < 1 || channels > 2 || (bits != 16 && bits != 24) || rate < 4000 || rate > 96000)
				return LOAD_FORMAT;
			sampleStream.channels = (uint8_t)channels;
			sampleStream.sampleBytes = (uint8_t)(bits / 8);
			sampleStream.rate = (float)rate;
			hasFormat = 1;
		}
		if(size >= fileSize - pos)
			return LOAD_NO_WAV;
		pos += size + (size & 1);
	}
	if(!hasFormat)
		return LOAD_NO_WAV;
	if(pos >= fileSize)
		return LOAD_NO_WAV;
	if(size > fileSize - pos)		//a recording that wasn't finished
		size = fileSize - pos;
	sampleStream.numFrames = size / (sampleStream.sampleBytes * sampleStream.channels);
	*data = pos;
	return sampleStream.numFrames ? LOAD_OK : LOAD_NO_WAV;
}
static uint8_t stream_loadOpened(SampleSource* s)
{
	SDFile.cltbl = stream_map;
	stream_map[0] = sizeof(stream_map) / sizeof(stream_map[0]);
	const FRESULT res = f_lseek(&SDFile, CREATE_LINKMAP);
	if(res != FR_OK)
		return res == FR_NOT_ENOUGH_CORE ? LOAD_FRAGMENTS : LOAD_READ;
	uint32_t data;
	const uint8_t error = stream_parse(&data);
	if(error)
		return error;
	stream_firstSector = data / SAMPLE_SECTOR;
	sampleStream.firstByte = data % SAMPLE_SECTOR;
	const uint32_t bytes = sampleStream.numFrames * sampleStream.sampleBytes * sampleStream.channels;
	sampleStream.numSectors = (sampleStream.firstByte + bytes + SAMPLE_SECTOR - 1) / SAMPLE_SECTOR;
	UINT num;
	if(f_lseek(&SDFile, stream_firstSector * SAMPLE_SECTOR) != FR_OK || f_read(&SDFile, s->head, sizeof(s->head), &num) != FR_OK)
		return LOAD_READ;
	if(num < sizeof(s->head) && num < sampleStream.firstByte + bytes)
		return LOAD_READ;
	return LOAD_OK;
}
static void stream_load(SampleSource* s, const uint8_t number)
{
	s->loaded = SAMPLE_NONE;
	uint8_t error = LOAD_NO_FILE;
	if(stream_names[number][0])
	{
		char path[sizeof(FOLDER) + 1 + NAME_LEN + 4] = FOLDER "/";
		strncat(path, stream_names[number], NAME_LEN);
		strcat(path, ".WAV");
		//many short reads: the audio goes on in its interrupt
		const uint8_t bg = soundengine_backgroundAudioBegin();
		if(f_open(&SDFile, path, FA_OPEN_EXISTING | FA_READ) == FR_OK)
		{
			error = stream_loadOpened(s);
			f_close(&SDFile);
		}
		soundengine_backgroundAudioEnd(bg);
	}
	//(the interrupt may see each of these at once)
	sampleStream.consumed = 0;
	sampleStream.generation++;
	stream_error = error;
	if(error)
		s->failed = number;
	else
	{
		s->failed = SAMPLE_NONE;
		s->loaded = number;
	}
}
//------------------------------------------------------------------------------------
void BSP_SD_ReadCpltCallback(void)
{
	stream_done = 1;
}
//a read that has ended (card pulled out, error) leaves none of its interrupts to FatFs' polled access, which waits
//for the same flags
static void stream_endRead(void)
{
	__HAL_SD_DISABLE_IT(&hsd1, SDMMC_IT_DATAEND | SDMMC_IT_DCRCFAIL | SDMMC_IT_DTIMEOUT | SDMMC_IT_RXOVERR);
	__HAL_SD_CLEAR_FLAG(&hsd1, SDMMC_STATIC_DATA_FLAGS);
	stream_reading = 0;
}
//looks after the running read
static void stream_poll(void)
{
	if(!stream_reading)
		return;
	if(hsd1.State != HAL_SD_STATE_READY || (stream_done && HAL_SD_GetCardState(&hsd1) != HAL_SD_CARD_TRANSFER))
	{
		if(HAL_GetTick() - stream_readTick < READ_TIMEOUT_MS && BSP_SD_IsDetected() == SD_PRESENT)
			return;
		HAL_SD_Abort(&hsd1);
		stream_done = 0;
	}
	const uint8_t ok = stream_done && hsd1.ErrorCode == HAL_SD_ERROR_NONE;
	const uint32_t us = (DWT->CYCCNT - stream_readStart) / (SystemCoreClock / 1000000);
	const uint8_t num = stream_reading;
	stream_endRead();
	if(us > sampleStream_stats.waitPeakUs)
		sampleStream_stats.waitPeakUs = us;
	if(!ok)
		sampleStream_stats.errors++;	//the same again
	else if(stream_readGeneration == sampleStream.ready)
	{
		sampleStream.written += num;
		stream_next += num;
	}
}
//the sector on the card, and how many follow it there
static uint32_t stream_address(const uint32_t sector, uint32_t* run)
{
	const uint32_t size = SDFatFS.csize;
	const uint32_t inFile = stream_firstSector + sector;
	uint32_t cluster = inFile / size;
	const DWORD* map = &stream_map[1];
	while(map[0] && cluster >= map[0])
	{
		cluster -= map[0];
		map += 2;
	}
	*run = map[0] ? (map[0] - cluster) * size - inFile % size : 0;
	return SDFatFS.database + (map[1] + cluster - 2) * size + inFile % size;
}
//starts the next read if there is something to read
static void stream_start(void)
{
	if(SDFatFS.fs_type == 0)		//it is being mounted
		return;
	const uint32_t generation = sampleStream.generation;
	if(sampleStream.ready != generation)
	{
		sampleStream.written = 0;
		stream_next = SAMPLE_HEAD_SECTORS;
		sampleStream.ready = generation;
	}
	const uint32_t written = sampleStream.written;
	const uint32_t used = written - sampleStream.consumed;
	if(used > SAMPLE_RING_SECTORS - READ_MIN)	//(or the voice has just started over)
		return;
	if(stream_next >= sampleStream.numSectors)
	{
		if(!sampleStream.loop || sampleStream.numSectors <= SAMPLE_HEAD_SECTORS)
			return;
		stream_next = SAMPLE_HEAD_SECTORS;
	}
	uint32_t num = SAMPLE_RING_SECTORS - used, run;
	const uint32_t place = written % SAMPLE_RING_SECTORS;
	const uint32_t address = stream_address(stream_next, &run);
	const uint32_t most = used < READ_MIN ? READ_MIN : READ_MAX;	//nearly empty (a hit): something soon
	if(num > most) num = most;
	if(num > SAMPLE_RING_SECTORS - place) num = SAMPLE_RING_SECTORS - place;
	if(num > sampleStream.numSectors - stream_next) num = sampleStream.numSectors - stream_next;
	if(num > run) num = run;
	if(num == 0)
		return;
	stream_done = 0;
	stream_readGeneration = generation;
	stream_readStart = DWT->CYCCNT;
	stream_readTick = HAL_GetTick();
	if(HAL_SD_ReadBlocks_DMA(&hsd1, &sampleStream_ring[place * SAMPLE_SECTOR], address, num) != HAL_OK)
	{
		sampleStream_stats.errors++;
		HAL_SD_Abort(&hsd1);
		stream_endRead();
		return;
	}
	stream_reading = (uint8_t)num;
}
//------------------------------------------------------------------------------------
void sampleStream_yieldCard(void)
{
	while(stream_reading)
		stream_poll();
	const SampleSource* s = stream_source();
	if(!s || !s->playing || s->loaded == SAMPLE_NONE)
		return;
	for(uint8_t i=0;i<SAMPLE_RING_SECTORS/READ_MIN && BSP_SD_IsDetected() == SD_PRESENT;i++)
	{
		stream_start();
		if(!stream_reading)
			break;
		while(stream_reading)
			stream_poll();
	}
}
//------------------------------------------------------------------------------------
void sampleStream_task(void)
{
	static uint8_t lastNumber = SAMPLE_NONE;
	static uint32_t lastChange;

	stream_poll();
	SampleSource* s = stream_source();
	if(BSP_SD_IsDetected() != SD_PRESENT)
	{
		//the list is made again when a card is mounted
		if(s && s->loaded != SAMPLE_NONE)
		{
			s->stop = 1;
			s->loaded = SAMPLE_NONE;
		}
		return;
	}
	if(!s || stream_reading)
		return;

	const uint8_t waiting = s->waiting;
	const uint8_t number = waiting ? s->wanted : s->number;
	if(number != lastNumber)
	{
		lastNumber = number;
		lastChange = HAL_GetTick();
	}
	if(number < NUM_SAMPLES && number != s->loaded && number != s->failed)
	{
		if(waiting || (!s->playing && HAL_GetTick() - lastChange >= SETTLE_MS))
		{
			stream_load(s, number);
			return;
		}
	}
	if(s->loaded != SAMPLE_NONE)
		stream_start();
}
