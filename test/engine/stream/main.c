/*
 * Host test of the engine "stream" (test/engine/stream.sh): a card image in memory behind the real
 * FatFs, disk driver and SampleStream.c. The card answers after a simulated time, meanwhile the
 * mixer goes on asking for blocks.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "stm32f7xx_hal.h"
#include "main.h"
#include "fatfs.h"
#include "Soundengine/Soundengine.h"
#include "Soundengine/SampleStream.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/DSPAudio/mixer.h"
#include "Soundengine/MIDI/CortexParser.h"
#include "Soundengine/MIDI/MidiMessages.h"
#include "Soundengine/MIDI/MidiVoiceControl.h"
#include "Soundengine/MIDI/ParameterArray.h"
#include "Preset/KitEngines.h"
#include "Preset/InitKit.h"
#include "Parameters.h"
#include "menu/streamBrowser.h"
#include "frontPanelParser_ui.h"
#include "menu/menu.h"

int wavetableTest(uint8_t* card);		//sample.c
static int failed;
#define CHECK(ok, ...) do { const int o = (ok); printf("%s: ", o ? "ok" : "FAILED"); printf(__VA_ARGS__); printf("\n"); failed |= !o; } while(0)

//---------------------------------------------------------------- environment
uint32_t HAL_RNG_GetRandomNumber(RNG_HandleTypeDef* h) { static uint32_t x = 1; return x = x * 1664525u + 1013904223u; }
float adc_getFaderVolume(uint8_t idx) { return 1.f; }
static void sendFront(uint8_t status, uint8_t data1, uint8_t data2)
{
	frontParser_parseUartData(status);
	frontParser_parseUartData(data1);
	frontParser_parseUartData(data2);
}
void frontPanel_sendData(uint8_t status, uint8_t data1, uint8_t data2) { sendFront(status, data1, data2); }
void setPar(uint16_t par, uint8_t value)
{
	activeParameters[par] = value;
	if(par < 128) sendFront(MIDI_CC, (uint8_t)par, value);
	else sendFront(FRONT_CC_2, (uint8_t)(par - 128), value);
}

//---------------------------------------------------------------- card
#define CARD_SECTORS (256u * 2048u)
static uint8_t* card;
int cardPresent = 1; static int dmaRunning, failReads, hangReads;
static uint64_t nowUs, dmaDoneUs;
static double sectorUs = 330.0, startUs = 400.0;		//1.5 MB/s
static uint32_t spikeUs, spikeEvery, numReads;
static uint8_t* dmaTo;
static uint32_t dmaFrom, dmaNum;
SD_HandleTypeDef hsd1;
uint32_t SystemCoreClock;

static void advance(uint32_t us)
{
	nowUs += us;
	DWT->CYCCNT = (uint32_t)(nowUs * 216);
	if(dmaRunning && nowUs >= dmaDoneUs && !hangReads)
	{
		dmaRunning = 0;
		hsd1.State = HAL_SD_STATE_READY;
		if(!cardPresent || failReads)
		{
			if(failReads) failReads--;
			hsd1.ErrorCode = HAL_SD_ERROR_DATA_TIMEOUT;
			return;
		}
		memcpy(dmaTo, card + (size_t)dmaFrom * 512, dmaNum * 512);
		BSP_SD_ReadCpltCallback();
	}
}
uint32_t HAL_GetTick(void) { advance(2); return (uint32_t)(nowUs / 1000); }
HAL_StatusTypeDef HAL_SD_ReadBlocks_DMA(SD_HandleTypeDef* h, uint8_t* to, uint32_t from, uint32_t num)
{
	if(dmaRunning || h->State != HAL_SD_STATE_READY) { CHECK(0, "read during a read"); exit(1); }
	if(from + num > CARD_SECTORS || to < sampleStream_ring || to + num * 512 > sampleStream_ring + sizeof(sampleStream_ring)) { CHECK(0, "read out of range"); exit(1); }
	advance(30);
	h->State = HAL_SD_STATE_BUSY;
	h->ErrorCode = HAL_SD_ERROR_NONE;
	memset(to, 0x55, num * 512);	//what is there before it has ended isn't valid
	dmaRunning = 1, dmaTo = to, dmaFrom = from, dmaNum = num;
	numReads++;
	dmaDoneUs = nowUs + (uint64_t)(startUs + num * sectorUs) + (spikeEvery && numReads % spikeEvery == 0 ? spikeUs : 0);
	return HAL_OK;
}
HAL_SD_CardStateTypeDef HAL_SD_GetCardState(SD_HandleTypeDef* h) { return cardPresent && !dmaRunning ? HAL_SD_CARD_TRANSFER : HAL_SD_CARD_SENDING; }
HAL_StatusTypeDef HAL_SD_Abort(SD_HandleTypeDef* h) { dmaRunning = 0; h->State = HAL_SD_STATE_READY; return HAL_OK; }
uint8_t BSP_SD_Init(void) { hsd1.State = HAL_SD_STATE_READY; return cardPresent ? MSD_OK : MSD_ERROR; }
uint8_t BSP_SD_IsDetected(void) { advance(1); return cardPresent ? SD_PRESENT : SD_NOT_PRESENT; }
uint8_t BSP_SD_GetCardState(void) { return cardPresent && !dmaRunning ? MSD_OK : SD_TRANSFER_BUSY; }
void BSP_SD_GetCardInfo(HAL_SD_CardInfoTypeDef* i) { memset(i, 0, sizeof(*i)); i->LogBlockNbr = CARD_SECTORS; i->LogBlockSize = 512; }
static void renderFor(uint32_t us);
static int liveAccess;		//the audio goes on during FatFs' own accesses (background audio)
static uint8_t polled(void)
{
	if(dmaRunning) { CHECK(0, "FatFs during a read"); exit(1); }
	return cardPresent ? MSD_OK : MSD_ERROR;
}
uint8_t BSP_SD_ReadBlocks(uint32_t* to, uint32_t from, uint32_t num, uint32_t t)
{
	if(polled()) return MSD_ERROR;
	memcpy(to, card + (size_t)from * 512, num * 512);
	if(liveAccess) renderFor(400 + num * 330);
	return MSD_OK;
}
uint8_t BSP_SD_WriteBlocks(uint32_t* from, uint32_t to, uint32_t num, uint32_t t)
{
	if(polled()) return MSD_ERROR;
	memcpy(card + (size_t)to * 512, from, num * 512);
	if(liveAccess) renderFor(2000 + num * 330);
	return MSD_OK;
}

//---------------------------------------------------------------- files
//what frame i of file f holds, 24 bit
int32_t content(int f, uint32_t i, int channel)
{
	uint32_t x = (i * 2 + channel + 1) * 2654435761u + f * 977;
	x ^= x >> 15; x *= 2246822519u; x ^= x >> 13;
	return (int32_t)x >> 9;		//-6 dB
}
static void put(uint8_t** p, uint32_t x, int bytes) { while(bytes--) *(*p)++ = (uint8_t)x, x >>= 8; }
uint8_t* makeWav(int f, uint32_t frames, int channels, int bytes, uint32_t rate, int extra, int extensible, size_t* size)
{
	uint8_t* const wav = malloc(200 + extra + (size_t)frames * channels * bytes);
	uint8_t* p = wav;
	memcpy(p, "RIFF", 4); p += 4; put(&p, 0, 4); memcpy(p, "WAVE", 4); p += 4;
	if(extra) { memcpy(p, "LIST", 4); p += 4; put(&p, extra, 4); memset(p, 0, extra + (extra & 1)); p += extra + (extra & 1); }
	memcpy(p, "fmt ", 4); p += 4; put(&p, extensible ? 40 : 16, 4);
	put(&p, extensible ? 0xfffe : 1, 2); put(&p, channels, 2); put(&p, rate, 4); put(&p, rate * channels * bytes, 4); put(&p, channels * bytes, 2); put(&p, bytes * 8, 2);
	if(extensible) { put(&p, 22, 2); put(&p, bytes * 8, 2); put(&p, 3, 4); put(&p, 1, 2); memset(p, 0, 14); p += 14; }
	memcpy(p, "data", 4); p += 4; put(&p, frames * channels * bytes, 4);
	for(uint32_t i = 0; i < frames; i++)
		for(int c = 0; c < channels; c++) put(&p, bytes == 4 ? 0 : content(f, i, c) >> (24 - 8 * bytes), bytes);
	*size = p - wav;
	return wav;
}
//the same content as AIFF. type: of AIFF-C or NULL. extra: bytes before the first frame. last: the format follows the data
static void putBig(uint8_t** p, uint32_t x, int bytes) { while(bytes--) *(*p)++ = (uint8_t)(x >> 8 * bytes); }
uint8_t* makeAiff(int f, uint32_t frames, int channels, int bytes, uint32_t rate, const char* type, int extra, int last, size_t* size)
{
	const uint32_t dataSize = frames * channels * bytes;
	uint8_t* const aiff = malloc(200 + extra + (size_t)dataSize);
	uint8_t* p = aiff;
	const int little = type && !strcmp(type, "sowt"), isFloat = type && !strcmp(type, "fl32");
	memcpy(p, "FORM", 4); p += 4; putBig(&p, 0, 4); memcpy(p, type ? "AIFC" : "AIFF", 4); p += 4;
	if(type) { memcpy(p, "FVER", 4); p += 4; putBig(&p, 4, 4); putBig(&p, 0xa2805140, 4); }
	for(int part = 0; part < 2; part++)
	{
		if(part != last)
		{
			memcpy(p, "SSND", 4); p += 4; putBig(&p, 8 + extra + dataSize, 4); putBig(&p, extra, 4); putBig(&p, 0, 4); memset(p, 0x55, extra); p += extra;
			for(uint32_t i = 0; i < frames; i++)
				for(int c = 0; c < channels; c++)
				{
					uint32_t x = bytes == 4 ? (uint32_t)content(f, i, c) << 8 : content(f, i, c) >> (24 - 8 * bytes);
					const float y = content(f, i, c) / 8388608.f;
					if(isFloat) memcpy(&x, &y, 4);
					if(little) put(&p, x, bytes); else putBig(&p, x, bytes);
				}
			if((p - aiff) & 1) *p++ = 0;
			continue;
		}
		memcpy(p, "COMM", 4); p += 4; putBig(&p, type ? 24 : 18, 4); putBig(&p, channels, 2); putBig(&p, frames, 4); putBig(&p, bytes * 8, 2);
		int e = 31; while(!(rate >> e & 1)) e--;
		putBig(&p, 16383 + e, 2); putBig(&p, rate << (31 - e), 4); putBig(&p, 0, 4);
		if(type) { memcpy(p, type, 4); p += 4; putBig(&p, 0, 2); }
	}
	*size = p - aiff;
	return aiff;
}
void writeFile(const char* name, const uint8_t* data, size_t size)
{
	FIL f; UINT n;
	if(f_open(&f, name, FA_CREATE_ALWAYS | FA_WRITE) || f_write(&f, data, size, &n) || n != size) printf("can't write %s\n", name), exit(2);
	f_close(&f);
}
//in pieces with others in between
static void writeFragmented(const char* name, const uint8_t* data, size_t size, int pieces)
{
	for(int i = 0; i < pieces; i++)
	{
		FIL f; UINT n;
		const size_t from = size / pieces * i, to = i == pieces - 1 ? size : size / pieces * (i + 1);
		f_open(&f, name, FA_OPEN_ALWAYS | FA_WRITE); f_lseek(&f, f_size(&f)); f_write(&f, data + from, to - from, &n); f_close(&f);
		f_open(&f, "/filler.bin", FA_OPEN_ALWAYS | FA_WRITE); f_lseek(&f, f_size(&f)); f_write(&f, data, 5000, &n); f_close(&f);
	}
}

//---------------------------------------------------------------- playing
#define SLOT 1
#define SRC (voiceSlots[SLOT].u.shard.e.sample)
extern uint16_t stub_bpm;
static float blockL[OUTPUT_DMA_SIZE], blockR[OUTPUT_DMA_SIZE];
//the source alone against the file: every frame in order, also over the ends of a loop
static void checkSource(const char* what, int f, uint32_t frames, int channels, int bytes, float speed, int loop, uint32_t blocks, int noGaps)
{
	SRC.loop = loop;
	sampleStream_resetStats();
	sampleSource_trigger(&SRC, 100);
	double worst = 0;
	uint64_t pos = 0;
	int started = 0, startBlock = -1, ended = -1;
	for(uint32_t b = 0; b < blocks; b++)
	{
		const uint8_t active = sampleSource_render(&SRC, b == 0, speed, blockL, blockR);
		if(!started && SRC.playing) started = 1, startBlock = b;
		if(started)
		{
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++, pos++)
			{
				const uint64_t k = loop ? pos % frames : pos;
				if(!noGaps && blockL[i] == 0 && (channels == 1 || blockR[i] == 0) && k < frames && content(f, k, 0) >> 8)
				{
					pos--;	//waits for the card
					continue;
				}
				for(int c = 0; c < channels; c++)
				{
					const double want = k < frames ? (content(f, k, channels == 2 ? c : 0) >> (24 - 8 * bytes)) / (double)(1 << (8 * bytes - 1)) : 0;
					const double d = fabs((c ? blockR : blockL)[i] - want);
					if(d > worst) worst = d;
				}
			}
		}
		if(!active) { ended = b; break; }
		for(int i = 0; i < 7; i++) advance(207), sampleStream_task();
	}
	const int gaps = sampleStream_stats.gaps;
	CHECK(started && worst < 1e-3 && (!noGaps || !gaps) && (loop || ended >= 0), "%s: starts in block %d, largest error %.6f, %d gaps, buffer down to %d of 16, wait %.1f ms, ends in block %d",
			what, startBlock, worst, gaps, (int)sampleStream_stats.lowest, sampleStream_stats.waitPeakUs / 1000., ended);
	sampleSource_rest(&SRC);
	for(int i = 0; i < 500; i++) advance(200), sampleStream_task();
}
static int16_t outBuf[OUTPUT_DMA_SIZE * 2], outBuf2[OUTPUT_DMA_SIZE * 2];
static double sumL, sumR, sumDiff; int maxStep; static int lastL;
static uint64_t renderedUs;
static void block(void)
{
	mixer_calcNextSampleBlock(outBuf, outBuf2);
	renderedUs += 1450;
	for(int i = 0; i < OUTPUT_DMA_SIZE; i++)
	{
		const int l = outBuf2[2 * i] + outBuf[2 * i], r = outBuf2[2 * i + 1] + outBuf[2 * i + 1];
		sumL += (double)l * l; sumR += (double)r * r; sumDiff += (double)(l - r) * (l - r);
		if(abs(l - lastL) > maxStep) maxStep = abs(l - lastL);
		lastL = l;
	}
}
static void renderFor(uint32_t us)
{
	const uint64_t end = nowUs + us;
	while(nowUs < end)
	{
		if(renderedUs < nowUs) block();
		advance(200);
	}
}
double play(int blocks)
{
	sumL = sumR = sumDiff = 0; maxStep = 0;
	renderedUs = nowUs;
	for(int b = 0; b < blocks; b++)
	{
		block();
		for(int i = 0; i < 7; i++) advance(207), sampleStream_task();
	}
	return sqrt((sumL + sumR) / (blocks * 2.0 * OUTPUT_DMA_SIZE));
}
//a part of the file: the passes it plays, then every frame of them. move: of the start per block
static void checkPart(const char* what, int f, uint32_t frames, int channels, int bytes, float start, int length, float speed, int loop, int blocks, float move, int late)
{
	static float out[2][60000 * 64];
	static SamplePass passes[4000];
	int numPasses = 0, first = -1, n = 0;
	while(SRC.loaded != SRC.number) advance(200), sampleStream_task();
	SRC.loop = loop; SRC.start = start; SRC.length = length;
	sampleStream_resetStats();
	sampleSource_trigger(&SRC, 100);
	uint32_t taken = 0;
	int ended = -1;
	for(int b = 0; b < blocks; b++)
	{
		const uint8_t active = sampleSource_render(&SRC, b == 0, speed, blockL, blockR);
		if(first < 0 && SRC.playing && !SRC.opening) first = b, passes[numPasses++] = sampleStream.first;
		if(first >= 0)
		{
			for(; taken < sampleStream.numTaken; taken++) passes[numPasses++] = sampleStream.passes[taken % SAMPLE_PASSES];
			memcpy(&out[0][n], blockL, sizeof(blockL)), memcpy(&out[1][n], blockR, sizeof(blockR)), n += 64;
		}
		if(!active) { ended = b; break; }
		SRC.start += move;
		if(SRC.start > 1) SRC.start = 0;
		for(int i = 0; i < 7; i++) advance(207), sampleStream_task();
	}
	double worst = 0;
	uint32_t shortest = -1, longest = 0;
	int i = 0;
	while(i < n && !out[0][i] && first > 0 && i < 64) i++;	//the block in which the card was in time
	if(i) i--;	//(the first frame has the gain 0)
	for(int p = 0; p < numPasses; p++)
		for(uint32_t r = 0; r < passes[p].repeats; r++)
		{
			const uint32_t from = passes[p].from, to = passes[p].to;
			if(to - from < shortest) shortest = to - from;
			if(to - from > longest) longest = to - from;
			for(uint32_t k = from; k < to && i < n; k++, i++)
			{
				double gain = 1;
				const uint32_t half = (to - from) / 2, in = half < 44 ? half : 44, fade = half < 132 ? half : 132;
				if(from > 0 && k < from + in) gain = (k - from) / (double)in;
				else if((to < frames || (loop && from > 0)) && k >= to - fade) gain = (to - k) / (double)fade;
				for(int c = 0; c < channels; c++)
				{
					const double d = fabs(out[c][i] - gain * (content(f, k, channels == 2 ? c : 0) >> (24 - 8 * bytes)) / (double)(1 << (8 * bytes - 1)));
					if(d > worst) worst = d;
				}
			}
		}
	const int gaps = sampleStream_stats.gaps;
	CHECK((speed != 1 || worst < 1e-3) && !gaps && (loop || ended >= 0) && (late ? first >= 1 && first <= 5 : first == 0), "%s: starts in block %d at %u, %d passes of %u to %u frames, largest error %.6f, %d gaps", what, first, passes[0].from, numPasses, shortest, longest, worst, gaps);
	SRC.start = 0; SRC.length = 0;
	sampleSource_rest(&SRC);
	for(int k = 0; k < 500; k++) advance(200), sampleStream_task();
}
static void selectFile(int number) { setPar(slot_rolePar[SLOT][SAMPLE_ROLE_NUMBER], number); }

//AIFF files in a folder of their own
static void aiffTest(void)
{
	size_t size; uint8_t* w;
	printf("--- AIFF\n");
	f_mkdir("/streams/AIFF");
#define AIFF_(name, f, frames, ch, bytes, type, extra, last) w = makeAiff(f, frames, ch, bytes, 44140, type, extra, last, &size); writeFile("/streams/AIFF/" name, w, size); free(w)
	AIFF_("000MONO.AIF", 0, 300001, 1, 2, NULL, 0, 0);
	AIFF_("001STER.AIF", 1, 300007, 2, 2, NULL, 0, 0);
	AIFF_("002M24.AIF", 2, 200003, 1, 3, NULL, 0, 1);
	AIFF_("003S24.AIF", 3, 200001, 2, 3, "NONE", 457, 0);
	AIFF_("004SOWT.AIF", 1, 100003, 2, 2, "sowt", 0, 0);
	AIFF_("005ULAW.AIF", 1, 1000, 1, 2, "ulaw", 0, 0);
	AIFF_("006WIDE.AIF", 1, 1000, 1, 4, NULL, 0, 0);
	AIFF_("BOTH.AIF", 1, 1000, 1, 2, NULL, 0, 0);
	w = makeWav(0, 2000, 1, 2, 44140, 0, 0, &size); writeFile("/streams/AIFF/BOTH.WAV", w, size); free(w);
	AIFF_("ODD.AIF", 1, 1000, 1, 2, NULL, 1, 0);
	AIFF_("ZERO.AIF", 1, 0, 1, 2, NULL, 0, 0);
	writeFile("/streams/AIFF/010TEXT.AIF", (const uint8_t*)"FORM\0\0\0\0AIFFCOMM\xff\xff\xff\xff", 20);
	static WavName list[NUM_SAMPLES];
	sampleSource_rest(&SRC);	//(a file that plays holds up the new folder)
	sampleStream_scan();
	int folder = 0;
	for(int i = 0; i < 9; i++)
	{
		char name[12];
		const int sub = sampleStream_subFolder(0, i);
		if(sub && (sampleStream_folderName(sub, name), !strcmp(name, "AIFF"))) folder = sub;
	}
	CHECK(folder && sampleStream_listFiles(folder, list) == 11, "11 files, one of them in both formats");
	setPar(slot_rolePar[SLOT][SAMPLE_ROLE_FOLDER], folder);
	const struct { const char* name; int nr, f; uint32_t frames; int ch, bytes; } files[] = {
		{ "AIFF mono 16 bit", 0, 0, 300001, 1, 2 }, { "AIFF stereo 16 bit", 1, 1, 300007, 2, 2 }, { "AIFF mono 24 bit, format behind the data", 2, 2, 200003, 1, 3 },
		{ "AIFF-C stereo 24 bit, odd offset", 3, 3, 200001, 2, 3 }, { "AIFF-C sowt", 4, 1, 100003, 2, 2 }, { "WAV before AIFF", 7, 0, 2000, 1, 2 }, { "AIFF 16 bit, odd offset", 8, 1, 1000, 1, 2 } };
	for(int i = 0; i < 7; i++)
	{
		selectFile(files[i].nr);
		while(sampleStream.folder != folder) advance(200), sampleStream_task();
		checkSource(files[i].name, files[i].f, files[i].frames, files[i].ch, files[i].bytes, 1, 0, 100000, 1);
	}
	selectFile(3);
	checkPart("AIFF, 1 step in a loop, start moves", 3, 200001, 2, 3, 0, 1, 1, 1, 9000, 0.0002f, 0);
	const struct { int nr; const char* text; } bad[] = { { 5, "16/24 bit?" }, { 6, "16/24 bit?" }, { 9, "bad file" }, { 10, "bad file" } };
	for(int i = 0; i < 4; i++)
	{
		char name[24];
		selectFile(bad[i].nr);
		for(int k = 0; k < 500; k++) advance(200), sampleStream_task();
		sampleStream_name(bad[i].nr, name);
		CHECK(!strcmp(name, bad[i].text), "file %d: %s", bad[i].nr, name);
	}
	setPar(slot_rolePar[SLOT][SAMPLE_ROLE_FOLDER], 0); selectFile(0);
	for(int k = 0; k < 500; k++) advance(200), sampleStream_task();
}
int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	mmap((void*)0x40000000u, 0x20000000u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0);
	mmap((void*)0xE0000000u, 0x00100000u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	card = mmap(NULL, (size_t)CARD_SECTORS * 512, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	SystemCoreClock = 216000000;
	hsd1.Instance = SDMMC1;
	*(volatile uint32_t*)&switch_l1_GPIO_Port->IDR = switch_l1_Pin | switch_r1_Pin;
	*(volatile uint32_t*)&switch_l2_GPIO_Port->IDR = switch_l2_Pin | switch_r2_Pin;

	MX_FATFS_Init();
	BYTE work[4096];
	if(f_mkfs("", FM_FAT32, 1024, work, sizeof(work)) || f_mount(&SDFatFS, SDPath, 1) || f_mkdir("/streams")) return 2;
	size_t size; uint8_t* w;
	//rate 44140 = the LXR's own: speed 1 gives every frame once
#define FILE_(name, f, frames, ch, bytes, rate, extra, ext) w = makeWav(f, frames, ch, bytes, rate, extra, ext, &size); writeFile("/streams/" name, w, size); free(w)
	FILE_("000MONO.WAV", 0, 300001, 1, 2, 44140, 0, 0);
	FILE_("001STER.WAV", 1, 300007, 2, 2, 44140, 0, 0);
	FILE_("002M24.WAV", 2, 200003, 1, 3, 44140, 7, 0);
	FILE_("003S24.WAV", 3, 200001, 2, 3, 44140, 1001, 1);
	FILE_("004SHORT.WAV", 4, 700, 2, 2, 44140, 0, 0);			//in the head
	FILE_("005MID.WAV", 5, 3001, 1, 2, 44140, 0, 0);			//shorter than the ring
	FILE_("010FLOAT.WAV", 6, 1000, 1, 4, 44140, 0, 0);
	FILE_("ZULU.WAV", 7, 5000, 1, 2, 44100, 0, 0);
	FILE_("ALPHA.WAV", 8, 5000, 1, 2, 48000, 0, 0);
	writeFile("/streams/012TEXT.WAV", (const uint8_t*)"hello", 5);
	writeFile("/streams/README.TXT", (const uint8_t*)"hello", 5);
	f_mkdir("/streams/013DIR.WAV");
	f_mkdir("/streams/ZEBRA"); f_mkdir("/streams/DRUMS"); f_mkdir("/streams/DRUMS/BREAKS"); f_mkdir("/other");
	FILE_("DRUMS/000KICK.WAV", 10, 5000, 1, 2, 44140, 0, 0);
	FILE_("DRUMS/BREAKS/000AMEN.WAV", 11, 9000, 1, 2, 44140, 0, 0);
	FILE_("DRUMS/BREAKS/FUNKY.WAV", 12, 9000, 1, 2, 44140, 0, 0);
	w = makeWav(9, 150000, 2, 2, 44140, 0, 0, &size);
	writeFragmented("/streams/006FRAG.WAV", w, size, 20);
	writeFragmented("/streams/007MANY.WAV", w, size, 60);
	free(w);

	soundengine_init();
	kitEngines_init();
	for(uint16_t par = 1; par < INIT_KIT_SIZE - 8; par++)
		if((par < PAR_VEL_DEST_1 || par > PAR_VEL_DEST_6) && par != PAR_NRPN_DATA_ENTRY_COARSE && par != PAR_NRPN_FINE && par != PAR_NRPN_COARSE && par != PAR_BANK_CHANGE) setPar(par, initKit[8 + par]);
	kitEngines_applyMasterFx();
	kitEngines_assign(SLOT, ENGINE_STREAM);
	sampleStream_scan();
	char a[24], b[24], c[24], d[24];
	sampleStream_name(0, a); sampleStream_name(8, b); sampleStream_name(9, c); sampleStream_name(11, d);
	CHECK(!strcmp(a, "000MONO") && !strcmp(b, "ALPHA") && !strcmp(c, "ZULU") && !strcmp(d, "---"), "numbers of the files: %s %s %s %s", a, b, c, d);

	//--- every frame
	const float one = 1.f;
	const struct { const char* name; int nr; uint32_t frames; int ch, bytes; } files[] = {
		{ "mono 16 bit", 0, 300001, 1, 2 }, { "stereo 16 bit", 1, 300007, 2, 2 }, { "mono 24 bit", 2, 200003, 1, 3 }, { "stereo 24 bit", 3, 200001, 2, 3 },
		{ "short", 4, 700, 2, 2 }, { "shorter than the buffer", 5, 3001, 1, 2 } };
	for(int i = 0; i < 6; i++)
	{
		char text[64];
		selectFile(files[i].nr);
		checkSource(files[i].name, files[i].nr, files[i].frames, files[i].ch, files[i].bytes, one, 0, 100000, 1);
		snprintf(text, 64, "%s, loop", files[i].name);
		checkSource(text, files[i].nr, files[i].frames, files[i].ch, files[i].bytes, one, 1, files[i].frames * 3 / 64 + 5, 1);
	}
	stub_bpm = 120;
	//--- parts: one step at 120 bpm is 5518 frames
	selectFile(1);
	checkPart("start in the middle", 1, 300007, 2, 2, 0.5f, 0, 1, 0, 60000, 0, 1);
	checkPart("4 steps", 1, 300007, 2, 2, 0.5f, 3, 1, 0, 60000, 0, 1);
	SRC.start = 0.5f; SRC.length = 3;
	for(int k = 0; k < 1500; k++) advance(200), sampleStream_task();
	checkPart("4 steps, start set before", 1, 300007, 2, 2, 0.5f, 3, 1, 0, 60000, 0, 0);
	checkPart("4 steps from the beginning", 1, 300007, 2, 2, 0, 3, 1, 0, 60000, 0, 0);
	checkPart("4 steps near the end", 1, 300007, 2, 2, 1, 3, 1, 0, 60000, 0, 1);
	checkPart("64 steps, longer than the file", 1, 300007, 2, 2, 0.3f, 7, 1, 1, 9000, 0, 0);
	checkPart("1 step in a loop", 1, 300007, 2, 2, 0.25f, 1, 1, 1, 9000, 0, 1);
	checkPart("1 step in a loop, start moves", 1, 300007, 2, 2, 0, 1, 1, 1, 9000, 0.0002f, 0);
	checkPart("2 steps in a loop, start moves fast", 1, 300007, 2, 2, 0, 2, 1, 1, 9000, 0.01f, 0);
	selectFile(3);
	checkPart("stereo 24 bit, 1 step in a loop, start moves", 3, 200001, 2, 3, 0, 1, 1, 1, 9000, 0.0002f, 0);
	checkPart("an octave up", 3, 200001, 2, 3, 0, 1, 2, 1, 9000, 0.0002f, 0);
	checkPart("two octaves down", 3, 200001, 2, 3, 0, 1, 0.25f, 1, 9000, 0.0002f, 0);
	checkPart("four octaves down", 3, 200001, 2, 3, 0, 1, 0.0625f, 1, 9000, 0.0002f, 0);
	selectFile(4);
	checkPart("the end of a short file in a loop", 4, 700, 2, 2, 1, 0, 1, 1, 9000, 0, 1);
	checkPart("a short file in a loop, start moves", 4, 700, 2, 2, 0, 0, 1, 1, 9000, 0.0002f, 0);
	selectFile(6);
	checkPart("20 fragments, start moves", 9, 150000, 2, 2, 0, 1, 1, 1, 9000, 0.0002f, 0);
	checkSource("20 fragments", 9, 150000, 2, 2, one, 0, 100000, 1);
	selectFile(1);
	spikeUs = 25000; spikeEvery = 13;
	checkSource("stereo, card pauses 25 ms", 1, 300007, 2, 2, one, 0, 100000, 1);
	spikeUs = 100000;
	checkSource("stereo, card pauses 100 ms (goes on without a jump)", 1, 300007, 2, 2, one, 0, 100000, 0) ;
	spikeEvery = 0;

	//--- folders
	{
		char n[5][12];
		const int drums = sampleStream_subFolder(0, 1), breaks = sampleStream_subFolder(drums, 0), zebra = sampleStream_subFolder(0, 2);
		sampleStream_folderName(0, n[0]); sampleStream_folderName(sampleStream_subFolder(0, 0), n[1]); sampleStream_folderName(drums, n[2]); sampleStream_folderName(breaks, n[3]); sampleStream_folderName(zebra, n[4]);
		CHECK(!strcmp(n[0], "streams") && !strcmp(n[2], "DRUMS") && !strcmp(n[3], "BREAKS") && !strcmp(n[4], "ZEBRA") && !sampleStream_subFolder(0, 3) && !sampleStream_subFolder(drums, 1)
				&& !sampleStream_subFolder(zebra, 0) && sampleStream_parentFolder(breaks) == drums && sampleStream_parentFolder(drums) == 0, "folders: %s: %s, %s (%d) with %s (%d), %s (%d)", n[0], n[1], n[2], drums, n[3], breaks, n[4], zebra);
		static WavName list[NUM_SAMPLES];
		CHECK(sampleStream_listFiles(breaks, list) == 2 && !strncmp(list[0], "000AMEN", 8) && !strncmp(list[1], "FUNKY", 8) && sampleStream_listFiles(zebra, list) == 0, "files of a folder");
		const uint8_t folder = slot_rolePar[SLOT][SAMPLE_ROLE_FOLDER];
		setPar(folder, breaks); selectFile(0);
		while(sampleStream.folder != breaks) advance(200), sampleStream_task();
		checkSource("file in a folder", 11, 9000, 1, 2, one, 0, 100000, 1);
		setPar(folder, drums);
		checkSource("same number in another folder, hit at once", 10, 5000, 1, 2, one, 0, 100000, 1);
		//the list in the menu
		const uint16_t par = slot_rolePar[SLOT][SAMPLE_ROLE_NUMBER];
		char lines[2][17];
		#define SHOWN(a, b) (streamBrowser_repaint(lines), !strncmp(lines[0], a, strlen(a)) && !strncmp(lines[1], b, strlen(b)))
		int ok = streamBrowser_isFor(par) && !streamBrowser_isFor(par + 1);
		streamBrowser_open(par);
		ok &= SHOWN("DRUMS ", "000KICK        0");
		streamBrowser_encoder(-1); ok &= SHOWN("DRUMS ", ">BREAKS ");
		ok &= !streamBrowser_click() && SHOWN("BREAKS ", "000AMEN        0");
		streamBrowser_encoder(3); ok &= SHOWN("BREAKS ", "FUNKY          1");
		streamBrowser_encoder(-5); ok &= SHOWN("BREAKS ", "back... ");
		ok &= !streamBrowser_click() && SHOWN("DRUMS ", ">BREAKS ");
		streamBrowser_encoder(-1); ok &= !streamBrowser_click() && SHOWN("streams ", ">DRUMS ");
		streamBrowser_encoder(-9); ok &= !SHOWN("streams ", "back") && lines[1][0] == '>'; streamBrowser_encoder(2); ok &= !streamBrowser_click() && SHOWN("ZEBRA ", "back... ");
		ok &= !streamBrowser_click() && SHOWN("streams ", ">ZEBRA ");
		ok &= activeParameters[folder] == drums && activeParameters[par] == 0;
		CHECK(ok, "the list goes through the folders and changes nothing");
		streamBrowser_encoder(-1); streamBrowser_click(); streamBrowser_click(); streamBrowser_encoder(1);
		CHECK(streamBrowser_click() == 1 && activeParameters[folder] == breaks && activeParameters[par] == 1, "a click on a file takes it");
		checkSource("the file from the list", 12, 9000, 1, 2, one, 0, 100000, 1);
		streamBrowser_open(par); streamBrowser_encoder(-9); streamBrowser_click(); streamBrowser_encoder(-9); streamBrowser_click(); streamBrowser_encoder(-9);
		CHECK(!SHOWN("streams ", "back") && activeParameters[folder] == breaks, "no way back in the first folder");
		//a hit while another folder is listed, and listing while it plays
		setPar(folder, 0); selectFile(1);
		voiceControl_noteOn(SLOT, 60, 127); play(100);
		sampleStream_resetStats();
		liveAccess = 1; renderedUs = nowUs;
		sampleStream_listFiles(breaks, list);
		liveAccess = 0;
		CHECK(SRC.playing && !sampleStream_stats.gaps, "a folder is listed while it plays: %d gaps", (int)sampleStream_stats.gaps);
		int missing = 1;
		while(sampleStream_folderExists(missing)) missing++;
		setPar(folder, missing);
		voiceControl_noteOn(SLOT, 60, 127); play(200); play(20);
		sampleStream_name(1, n[0]);
		CHECK(!voiceSlots[SLOT].u.shard.sounding && !strcmp(n[0], "---"), "a folder that isn't there: silent, %s", n[0]);
		//others in between don't change the numbers
		f_mkdir("/streams/ABC"); f_mkdir("/streams/HATS");
		sampleStream_scan();
		CHECK(sampleStream_subFolder(0, 2) == drums && sampleStream_subFolder(drums, 0) == breaks, "two folders more: the numbers stay");
		//too many and too deep
		char path[120] = "/streams/ZEBRA";
		for(int i = 0; i < 8; i++) strcat(path, "/LEVELXYZ"), f_mkdir(path);
		for(int i = 0; i < 40; i++) sprintf(path, "/streams/HATS/H%d", i), f_mkdir(path);
		sampleStream_scan();
		CHECK(sampleStream_subFolder(drums, 0) == breaks, "more folders than fit");
		setPar(folder, 0);
	}
	//--- can't be played
	for(int i = 0; i < 3; i++)
	{
		const int nr[3] = { 7, 10, 12 };
		selectFile(nr[i]);
		voiceControl_noteOn(SLOT, 60, 127);
		const double level = play(200);
		sampleStream_name(nr[i], a);
		CHECK(level < 1 && SRC.failed == nr[i] && !voiceSlots[SLOT].u.shard.sounding, "file %d silent: %s", nr[i], a);
	}

	//--- as a voice
	setPar(PAR_VOL1 + SLOT, 100);
	selectFile(1);
	play(100);
	sampleStream_resetStats();
	voiceControl_noteOn(SLOT, 60, 127);
	double level = play(300);
	CHECK(level > 1000 && sqrt(sumDiff / (300 * 64)) > 1000 && fabs(sqrt(sumL / sumR) - 1) < 0.05 && !sampleStream_stats.gaps, "stereo voice: level %.0f, L/R %.2f, difference %.0f", level, sqrt(sumL / sumR), sqrt(sumDiff / (300 * 64)));
	setPar(PAR_PAN2, 0);
	play(5); play(100);
	CHECK(sumR == 0 && sumL > 0, "balance to the left while it plays");
	setPar(PAR_PAN2, 63);
	setPar(PAR_AUDIO_OUT1 + SLOT, MIXER_ROUTING_DAC1_L);
	play(5); play(50);
	CHECK(sumL > 0 && sumR == 0, "mono output");
	setPar(PAR_AUDIO_OUT1 + SLOT, 0);
	//stops
	voiceControl_noteOn(SLOT, 60, 0);
	play(10); level = play(50);
	CHECK(level == 0 && !SRC.playing && !sampleStream_isPlaying(), "velocity 0 stops it");
	voiceControl_noteOn(SLOT, 60, 127); level = play(20);
	sampleSource_stopTrack(SLOT);
	play(10);
	CHECK(level > 1000 && play(50) == 0, "mute stops it");
	voiceControl_noteOn(SLOT, 60, 127); level = play(20);
	sampleSource_stopAll();
	play(10);
	CHECK(level > 1000 && play(50) == 0, "sequencer stop stops it");
	//run and new
	uint32_t before;
	setPar(slot_rolePar[SLOT][SAMPLE_ROLE_TRIGGER], SAMPLE_TRIGGER_RUN);
	voiceControl_noteOn(SLOT, 60, 127); play(100); before = SRC.frame;
	voiceControl_noteOn(SLOT, 60, 127); play(20);
	CHECK(SRC.frame > before, "run: a step doesn't start it again");
	setPar(slot_rolePar[SLOT][SAMPLE_ROLE_TRIGGER], SAMPLE_TRIGGER_NEW);
	voiceControl_noteOn(SLOT, 60, 127); play(20);
	CHECK(SRC.frame < before && SRC.playing, "new: it does");
	//rolls, other files, all at once
	sampleStream_resetStats();
	for(int i = 0; i < 400; i++) voiceControl_noteOn(SLOT, 60, 127), play(1 + HAL_RNG_GetRandomNumber(NULL) / 65536 % 40);
	CHECK(!sampleStream_stats.gaps, "400 restarts: %d gaps", (int)sampleStream_stats.gaps);
	for(int i = 0; i < 400; i++) selectFile(HAL_RNG_GetRandomNumber(NULL) / 65536 % 13), setPar(slot_rolePar[SLOT][SAMPLE_ROLE_START], HAL_RNG_GetRandomNumber(NULL) >> 25), setPar(slot_rolePar[SLOT][SAMPLE_ROLE_LENGTH], HAL_RNG_GetRandomNumber(NULL) >> 29), setPar(slot_rolePar[SLOT][SAMPLE_ROLE_LOOP], i & 1), voiceControl_noteOn(SLOT, 60, i % 7 ? 127 : 0), play(1 + HAL_RNG_GetRandomNumber(NULL) / 65536 % 40);
	setPar(slot_rolePar[SLOT][SAMPLE_ROLE_LOOP], 0); setPar(slot_rolePar[SLOT][SAMPLE_ROLE_START], 0); setPar(slot_rolePar[SLOT][SAMPLE_ROLE_LENGTH], 0);
	selectFile(0); voiceControl_noteOn(SLOT, 60, 127); play(30);
	CHECK(SRC.playing && SRC.loaded == 0 && play(100) > 1000, "400 random hits, files and loops, then a normal one");
	//pitch
	for(int up = 0; up <= 24; up += 12)
	{
		sampleStream_resetStats();
		selectFile(1); setPar(PAR_COARSE2, 60 + up); voiceControl_noteOn(SLOT, 60, 127);
		play(600);
		CHECK(!sampleStream_stats.gaps, "stereo %d semitones up at 1.5 MB/s: buffer down to %d of 16, frame %u, %d gaps", up, (int)sampleStream_stats.lowest, SRC.frame, (int)sampleStream_stats.gaps);
	}
	setPar(PAR_COARSE2, 60);
	//--- files written while it plays, in the background
	voiceControl_noteOn(SLOT, 60, 127); play(20);
	sampleStream_resetStats();
	liveAccess = 1; renderedUs = nowUs;
	w = calloc(1, 200000);
	writeFile("/saved.bin", w, 60000);
	liveAccess = 0;
	free(w);
	CHECK(!sampleStream_stats.gaps && SRC.playing, "saving 60 KB while it plays: %d gaps, buffer down to %d of 16", (int)sampleStream_stats.gaps, (int)sampleStream_stats.lowest);
	//--- trouble
	failReads = 3; sampleStream_resetStats();
	level = play(200);
	CHECK(sampleStream_stats.errors == 3 && SRC.playing && level > 1000, "failed reads are repeated: %d", (int)sampleStream_stats.errors);
	hangReads = 1; play(50); hangReads = 0;
	play(400);
	CHECK(SRC.playing && play(100) > 1000, "a read that hangs");
	voiceControl_noteOn(SLOT, 60, 127); play(20);
	cardPresent = 0; play(10); play(60);
	CHECK(!SRC.playing && play(20) == 0, "card pulled out: silent");
	voiceControl_noteOn(SLOT, 60, 127); play(300);
	CHECK(!voiceSlots[SLOT].u.shard.sounding, "a hit without the card ends by itself");
	cardPresent = 1; MX_FATFS_ReInit(); f_mount(0, SDPath, 0); memset(&SDFatFS, 0, sizeof(FATFS)); f_mount(&SDFatFS, SDPath, 1);
	sampleStream_scan();
	voiceControl_noteOn(SLOT, 60, 127); play(20);
	CHECK(play(100) > 1000, "card back: plays");
	//the card on the computer and back (menu_cardToUsb): the ring was its buffer, the card stayed in
	for(int i = 0; i < 2; i++)
	{
		if(i) { voiceControl_noteOn(SLOT, 60, 0); play(50); }		//once while it plays, once at rest
		else { voiceControl_noteOn(SLOT, 60, 127); play(20); }
		sampleStream_lend();
		memset(sampleStream_ring, 0x5a, sizeof(sampleStream_ring));
		f_mount(0, SDPath, 0); memset(&SDFatFS, 0, sizeof(FATFS)); f_mount(&SDFatFS, SDPath, 1);
		sampleStream_scan();
		play(5);
		sampleStream_name(1, a);
		CHECK(!SRC.playing && kitEngines[SLOT] == ENGINE_STREAM && voiceSlots[SLOT].engine == ENGINE_STREAM && !strcmp(a, "001STER"), "back from the computer: voice, engine and list are there (%s)", a);
		voiceControl_noteOn(SLOT, 60, 127); play(20);
		CHECK(SRC.playing && play(100) > 1000, "and plays");
		selectFile(1); play(20);
		sampleSource_rest(&SRC);
		checkSource("every frame after it", 1, 300007, 2, 2, one, 0, 100000, 1);
	}
	aiffTest();
	//another voice takes over
	setPar(PAR_VOL1, 0);
	kitEngines_assign(3, ENGINE_STREAM);
	CHECK(!SRC.playing, "a second voice with the engine silences the first");
	kitEngines_assign(SLOT, ENGINE_DRUM);
	setPar(slot_rolePar[3][SAMPLE_ROLE_NUMBER], 2); play(100);
	voiceControl_noteOn(3, 60, 127); play(20);
	CHECK(play(100) > 1000, "and plays itself");

	failed |= wavetableTest(card);

	printf("%s\n", failed ? "FAILED" : "all ok");
	return failed;
}
