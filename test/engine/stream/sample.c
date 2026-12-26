/*
 * Host test of the engine "sample" (test/engine/stream.sh): files from the card image into a simulated
 * flash with SampleMemory.c, then every way to play them.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "stm32f7xx_hal.h"
#include "main.h"
#include "fatfs.h"
#include "Soundengine/SampleMemory.h"
#include "Soundengine/SampleStream.h"
#include "Soundengine/DSPAudio/SampleSource.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/MIDI/MidiVoiceControl.h"
#include "Soundengine/MIDI/ParameterArray.h"
#include "Preset/KitEngines.h"
#include "Soundengine/config.h"
#include "Parameters.h"
#include "Preset/InitKit.h"
#include "menu/menu.h"

int32_t content(int f, uint32_t i, int channel);
uint8_t* makeWav(int f, uint32_t frames, int channels, int bytes, uint32_t rate, int extra, int extensible, size_t* size);
void writeFile(const char* name, const uint8_t* data, size_t size);
void setPar(uint16_t par, uint8_t value);
double play(int blocks);
extern int cardPresent, maxStep;

static int failed;
#define CHECK(ok, ...) do { const int o = (ok); printf("%s: ", o ? "ok" : "FAILED"); printf(__VA_ARGS__); printf("\n"); failed |= !o; } while(0)

//---------------------------------------------------------------- flash: words can only be written once after erasing
#define FLASH_AREA ((uint8_t*)(uintptr_t)SAMPLE_MEMORY_BASE)
static int unlocked, flashErrors, failWrites, pullCardAt = -1, numWrites;
HAL_StatusTypeDef HAL_FLASH_Unlock(void) { unlocked = 1; return HAL_OK; }
HAL_StatusTypeDef HAL_FLASH_Lock(void) { unlocked = 0; return HAL_OK; }
HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef* e, uint32_t* error)
{
	if(!unlocked || e->Sector != FLASH_SECTOR_6 || e->NbSectors != 2) flashErrors++;
	memset(FLASH_AREA, 0xff, SAMPLE_MEMORY_SIZE);
	*error = 0xffffffff;
	return HAL_OK;
}
HAL_StatusTypeDef HAL_FLASH_Program(uint32_t type, uint32_t address, uint64_t data)
{
	uint32_t* const to = (uint32_t*)(uintptr_t)address;
	if(!unlocked || type != FLASH_TYPEPROGRAM_WORD || address % 4 || address < SAMPLE_MEMORY_BASE || address >= SAMPLE_MEMORY_BASE + SAMPLE_MEMORY_SIZE || *to != 0xffffffff)
	{
		flashErrors++;
		return HAL_ERROR;
	}
	if(++numWrites == pullCardAt) cardPresent = 0;
	if(failWrites) return HAL_ERROR;
	*to = (uint32_t)data;
	return HAL_OK;
}
static char lastName[12];
static void progress(const char* name) { if(name) strcpy(lastName, name); }

//---------------------------------------------------------------- files
static void putFile(const char* name, int f, uint32_t frames, int ch, int bytes, uint32_t rate)
{
	size_t size;
	uint8_t* const w = makeWav(f, frames, ch, bytes, rate, 0, 0, &size);
	writeFile(name, w, size);
	free(w);
}
//16 bit mono
static void putWave(const char* name, uint32_t frames, uint32_t rate, double (*f)(uint32_t i))
{
	size_t size;
	uint8_t* const w = makeWav(0, frames, 1, 2, rate, 0, 0, &size);
	int16_t* const x = (int16_t*)(w + size) - frames;
	for(uint32_t i = 0; i < frames; i++) x[i] = (int16_t)lrint(30000 * f(i));
	writeFile(name, w, size);
	free(w);
}
//32 bit: float or integer
static void putWide(const char* name, int f, uint32_t frames, int isFloat, uint32_t rate)
{
	size_t size;
	uint8_t* const w = makeWav(f, frames, 1, 4, rate, 0, 0, &size);
	if(isFloat) w[20] = 3;
	uint8_t* const x = w + size - 4 * frames;
	for(uint32_t i = 0; i < frames; i++)
	{
		const int32_t whole = content(f, i, 0) * 256;
		const float part = content(f, i, 0) / 8388608.f;
		memcpy(x + 4 * i, isFloat ? (const void*)&part : &whole, 4);
	}
	writeFile(name, w, size);
	free(w);
}
static double saw600(uint32_t i) { return i / 300. - 1; }
//its spectrum changes from start to end, and it isn't in time with any window
static double morph(uint32_t i) { const double p = i * 2 * M_PI / 337.3, m = i / 40000.; return 0.45 * sin(p) + 0.45 * m * sin(5 * p) + 0.05; }
static double sine1000(uint32_t i) { return 0.8 * sin(i * 2 * M_PI * 1000 / 44140); }

static int checkData(int number, int f, uint32_t frames, int ch, int bytes)
{
	FlashSample s;
	if(!sampleMemory_get(number, &s) || s.numFrames != frames) return 0;
	for(uint32_t i = 0; i < frames; i++)
	{
		double want = 0;
		for(int c = 0; c < ch; c++) want += (content(f, i, c) >> (24 - 8 * bytes)) / (double)(1 << (8 * bytes - 1)) / ch;
		if(fabs(s.data[i] / 32768. - want) > 1.01 / 32768) return 0;
	}
	return 1;
}

//---------------------------------------------------------------- playing
#define SLOT 2
#define SRC (voiceSlots[SLOT].u.shard.e.sampler)
#define N 64
static float out[400 * N];
static int renderSource(int blocks, float f0, float speed)
{
	int b = 0;
	for(; b < blocks; b++)
		if(!sampler_render(&SRC, b == 0, f0, speed, out + b * N)) { b++; break; }
	return b;
}
static void set(int number, int loop, float start, float end, int length)
{
	SRC.number = number; SRC.loop = loop; SRC.start = start; SRC.end = end; SRC.length = length;
}
//level of a frequency (cycles per sample), dB below full scale. Hann window
static double level(const float* x, int n, double f)
{
	double re = 0, im = 0;
	for(int i = 0; i < n; i++)
	{
		const double w = x[i] * (0.5 - 0.5 * cos(2 * M_PI * i / n));
		re += w * cos(2 * M_PI * f * i), im += w * sin(2 * M_PI * f * i);
	}
	return 20 * log10(4 * hypot(re, im) / n + 1e-9);
}
//in cycles
static double phase(const float* x, int n, double f, int first)
{
	double re = 0, im = 0;
	for(int i = 0; i < n; i++)
	{
		const double w = x[i] * (0.5 - 0.5 * cos(2 * M_PI * i / n));
		re += w * cos(2 * M_PI * f * (i + first)), im += w * sin(2 * M_PI * f * (i + first));
	}
	return atan2(im, re) / (2 * M_PI);
}
static uint8_t role(int r) { return slot_rolePar[SLOT][r]; }

int sampleTest(uint8_t* card)
{
	char a[24], b[24], c[24], d[24];
	SampleMemoryInfo info;
	mmap(FLASH_AREA, SAMPLE_MEMORY_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	memset(FLASH_AREA, 0xa5, SAMPLE_MEMORY_SIZE);
	FLASH->OPTCR = FLASH_OPTCR_nDBANK;
	printf("--- engine sample\n");
	sampleMemory_info(&info); sampleMemory_name(0, a);
	FlashSample s;
	CHECK(!info.loaded && !strcmp(a, "---") && !sampleMemory_get(0, &s), "something else in the flash: no samples");
	CHECK(sampleMemory_load(progress) == SAMPLE_LOAD_NO_FILES && FLASH_AREA[0] == 0xa5, "no folder: nothing is erased");

	f_mkdir("/samples");
	putFile("/samples/000MONO.WAV", 0, 5001, 1, 2, 44140);
	putFile("/samples/001STER.WAV", 1, 30007, 2, 2, 48000);
	putFile("/samples/002M24.WAV", 2, 20003, 1, 3, 22050);
	putFile("/samples/003S24.WAV", 3, 20001, 2, 3, 44140);
	putFile("/samples/004LONG.WAV", 4, 200000, 1, 2, 44140);
	putFile("/samples/005THREE.WAV", 5, 1000, 3, 2, 44140);
	putWave("/samples/006SAW.WAV", 600, 44140, saw600);
	putWave("/samples/007MORPH.WAV", 40000, 44140, morph);
	putWave("/samples/008SINE.WAV", 20000, 44140, sine1000);
	putFile("/samples/009TINY.WAV", 5, 9, 1, 2, 44140);
	putFile("/samples/KICK.WAV", 6, 16, 1, 2, 44140);
	putWide("/samples/020FLOAT.WAV", 4, 3001, 1, 48000);
	putWide("/samples/021WIDE.WAV", 3, 3001, 0, 96000);
	const uint8_t result = sampleMemory_load(progress);
	sampleMemory_info(&info);
	sampleMemory_name(0, a); sampleMemory_name(4, b); sampleMemory_name(5, c); sampleMemory_name(10, d);
	CHECK(result == SAMPLE_LOAD_OK && !flashErrors && !unlocked && info.files == 13 && info.loaded == 10, "loaded %d of %d files, %d of %d tenths of a second", info.loaded, info.files, info.tenths, info.tenthsMax);
	CHECK(!strcmp(a, "000MONO") && !strcmp(b, "no space") && !strcmp(c, "bad format") && !strcmp(d, "KICK"), "names: %s, %s, %s, %s", a, b, c, d);
	CHECK(checkData(0, 0, 5001, 1, 2) && checkData(1, 1, 30007, 2, 2) && checkData(2, 2, 20003, 1, 3) && checkData(3, 3, 20001, 2, 3) && checkData(10, 6, 16, 1, 2), "every frame: mono, stereo, 16 and 24 bit");
	CHECK(checkData(20, 4, 3001, 1, 3) && checkData(21, 3, 3001, 1, 3), "every frame: float and 32 bit");
	CHECK(!sampleMemory_failed(0, a, b) && !sampleMemory_failed(30, a, b) && sampleMemory_failed(4, a, b) && !strcmp(a, "004LONG") && !strcmp(b, "no space") && (sampleMemory_name(30, c), !strcmp(c, "---")), "why not loaded: %s, %s", a, b);
	sampleStream_name(0, a);
	CHECK(!strcmp(a, "000MONO"), "the list of the streams is back: %s", a);

	kitEngines_assign(SLOT, ENGINE_SAMPLE);
	CHECK(activeParameters[PAR_FILTER_TYPE_1 + SLOT] == FILTER_OFF - 1 && activeParameters[PAR_DRIVE1 + SLOT] == initKit[8 + PAR_DRIVE1 + SLOT], "starts with the filter off and drive %d", activeParameters[PAR_DRIVE1 + SLOT]);
	//--- once: every frame, then silence
	int blocks, bad = 0;
	set(0, SAMPLER_ONCE, 0, 1, 0);
	blocks = renderSource(400, 0, 1);
	for(int i = 0; i < 5001; i++) bad += fabs(out[i] - (content(0, i, 0) >> 8) / 32768.) > 1e-4;
	CHECK(!bad && blocks <= 81 && fabs(out[blocks * N - 1]) < 1e-3, "once: %d wrong frames, ends in block %d", bad, blocks);
	uint32_t from, to;
	set(0, SAMPLER_ONCE, 0.25f, 0.5f, 0);
	sampler_range(0.25f, 0.5f, 5001, &from, &to);
	blocks = renderSource(400, 0, 1);
	bad = 0;
	for(uint32_t i = from; i < to; i++) bad += fabs(out[i - from] - (content(0, i, 0) >> 8) / 32768.) > 1e-4;
	CHECK(!bad && blocks < 23, "start and end: frames %u to %u, %d wrong", from, to, bad);
	set(0, SAMPLER_ONCE, 1, 0, 0);
	CHECK(renderSource(400, 0, 1) < 4, "end before start: a click");
	set(10, SAMPLER_ONCE, 1, 1, 0);
	CHECK(renderSource(400, 0, 75) < 4, "16 frames, 75 times as fast");
	//--- loop
	set(0, SAMPLER_LOOP, 0.1f, 0.3f, 0);
	sampler_range(0.1f, 0.3f, 5001, &from, &to);
	blocks = renderSource(400, 0, 1);
	bad = 0;
	for(uint32_t i = 0; i < 400 * N; i++) bad += fabs(out[i] - (content(0, from + i % (to - from), 0) >> 8) / 32768.) > 1e-4;
	CHECK(!bad && blocks == 400, "loop: %d wrong frames", bad);
	set(6, SAMPLER_LOOP, 0, 1, 0);
	renderSource(400, 0, 1.4142135f);
	const double f = 1.4142135 / 600;
	double drift = phase(out + 200 * N, 200 * N, f, 200 * N) - phase(out, 200 * N, f, 0);
	drift = (drift - round(drift)) / (200 * N * f);
	CHECK(level(out, 400 * N, f) > -5 && fabs(drift) < 1e-4, "single cycle in a loop: %.1f dB, out of tune by %.3f cents", level(out, 400 * N, f), 1731 * drift);
	//--- wavetable
	for(int note = 24; note <= 108; note += 28)
	{
		const double f0 = 440 * pow(2, (note - 69) / 12.) / REAL_FS;
		set(6, SAMPLER_WAVE, 0.5f, 0, 3);
		renderSource(400, f0, 1);
		//beside the harmonics: only what is folded back
		double alias = -200;
		for(double x = 0.002; x < 0.5; x += 0.0002)
		{
			if(fabs(x / f0 - round(x / f0)) * f0 < 0.0006) continue;
			const double l = level(out, 64 * N, x);
			if(l > alias) alias = l;
		}
		double dc = 0;
		for(int i = 0; i < 400 * N; i++) dc += out[i] / (400 * N);
		CHECK(level(out, 400 * N, f0) > -6 && alias < -30 && fabs(dc) < 0.01, "saw as a wavetable, note %d: fundamental %.1f dB, 2nd %.1f dB, beside the harmonics %.1f dB", note, level(out, 400 * N, f0), level(out, 400 * N, 2 * f0), alias);
	}
	for(int length = 0; length < 4; length++)
	{
		const float f0 = 110.f / REAL_FS;
		set(7, SAMPLER_WAVE, 0, 0, length);
		double still = 0, moving = 0;
		renderSource(400, f0, 1);
		for(int i = N; i < 400 * N; i++) still = fmax(still, fabs(out[i] - out[i-1]));
		for(int k = 0; k < 400; k++) SRC.start = 0.5f + 0.5f * sinf(k * 0.1f), sampler_render(&SRC, k == 0, f0, 1, out + k * N);
		for(int i = N; i < 400 * N; i++) moving = fmax(moving, fabs(out[i] - out[i-1]));
		set(7, SAMPLER_WAVE, 1, 0, length);
		renderSource(400, f0, 1);
		for(int i = N; i < 400 * N; i++) still = fmax(still, fabs(out[i] - out[i-1]));
		CHECK(moving < 1.5 * still, "window of %d samples moved: largest step %.4f, at rest %.4f", 256 << length, moving, still);
	}
	//sta turned from one end to the other in 4 s: how much one cycle differs from the one before. (jumping from
	//window to window: 1.5 times the level)
	for(int length = 0; length < 4; length++)
	{
		enum { P = 400 };
		set(7, SAMPLER_WAVE, 0, 0, length);
		static float last[P];
		double most = 0, level = 0, sum = 0;
		int n = 0;
		for(int b = 0; b < 2760; b++)
		{
			SRC.start = (int)(127. * b / 2760) / 127.f;
			sampler_render(&SRC, b == 0, 1.f / P, 1, out);
			for(int i = 0; i < N; i++)
			{
				sum += (out[i] - last[n]) * (out[i] - last[n]), level += out[i] * out[i], last[n] = out[i];
				if(++n == P) n = 0, most = b > 10 && sum > most ? sum : most, sum = 0;
			}
		}
		level = sqrt(level / (2760 * N));
		CHECK(sqrt(most / P) < 0.45 * level && level > 0.2, "window of %d samples through the whole sample: level %.2f, largest change from cycle to cycle %.2f", 256 << length, level, sqrt(most / P));
	}
	//--- as a voice
	sampleSource_stopAll();
	setPar(PAR_VOL1 + SLOT, 100);
	setPar(role(SAMPLER_ROLE_NUMBER), 8); setPar(role(SAMPLER_ROLE_LOOP), SAMPLER_ONCE); setPar(role(SAMPLER_ROLE_START), 0); setPar(role(SAMPLER_ROLE_END), 127);
	play(200);
	voiceControl_noteOn(SLOT, 60, 127);
	double l = play(100);
	CHECK(l > 1000, "voice: level %.0f", l);
	play(400);
	l = play(20);
	CHECK(l == 0 && !voiceSlots[SLOT].u.shard.sounding, "ends by itself");
	for(int loop = SAMPLER_LOOP; loop <= SAMPLER_WAVE; loop++)
	{
		setPar(role(SAMPLER_ROLE_LOOP), loop);
		for(int how = 0; how < 3; how++)
		{
			voiceControl_noteOn(SLOT, 60, 127); play(1000); l = play(20);
			if(how == 0) voiceControl_noteOn(SLOT, 60, 0);
			else if(how == 1) sampleSource_stopTrack(SLOT);
			else sampleSource_stopAll();
			play(10);
			CHECK(l > 1000 && play(20) == 0, "loop %d: stopped by %s", loop, how == 0 ? "velocity 0" : how == 1 ? "mute" : "the sequencer");
		}
		setPar(PAR_VELOD3, 20);
		voiceControl_noteOn(SLOT, 60, 127); play(1500);
		CHECK(play(20) == 0, "loop %d: ends with the envelope", loop);
		setPar(PAR_VELOD3, 127);
	}
	voiceControl_noteOn(SLOT, 60, 127); play(20);
	for(int i = 0; i < 1500; i++)
	{
		const uint32_t x = HAL_RNG_GetRandomNumber(NULL);
		setPar(role(1 + x % 5), (x >> 8) % (x % 5 == 1 ? 3 : x % 5 == 4 ? 4 : 128));
		if(x >> 16 & 1) setPar(PAR_COARSE1 + 2 * SLOT, x >> 24 & 127);
		if(x >> 17 & 1) voiceControl_noteOn(SLOT, 60, x >> 18 & 127);
		play(1);
	}
	CHECK(isfinite(play(5)), "1500 random settings and hits");
	setPar(PAR_COARSE1 + 2 * SLOT, 60);
	//--- trouble while loading
	setPar(role(SAMPLER_ROLE_NUMBER), 0); setPar(role(SAMPLER_ROLE_LOOP), SAMPLER_LOOP); setPar(role(SAMPLER_ROLE_START), 0); setPar(role(SAMPLER_ROLE_END), 127);
	voiceControl_noteOn(SLOT, 60, 127); play(10);
	putFile("/samples/000MONO.WAV", 9, 100000, 2, 2, 44140);
	numWrites = 0; pullCardAt = 30000;
	CHECK(sampleMemory_load(progress) == SAMPLE_LOAD_OK && !flashErrors, "card pulled out while loading");
	sampleMemory_name(0, a); sampleMemory_info(&info);
	play(5);
	CHECK(!strcmp(a, "read error") && info.loaded == 0 && play(20) == 0, "file 0: %s, %d loaded, silent", a, info.loaded);
	CHECK(sampleMemory_load(progress) == SAMPLE_LOAD_NO_CARD, "no card");
	cardPresent = 1; pullCardAt = -1; MX_FATFS_ReInit(); f_mount(0, SDPath, 0); memset(&SDFatFS, 0, sizeof(FATFS)); f_mount(&SDFatFS, SDPath, 1);
	failWrites = 1;
	CHECK(sampleMemory_load(progress) == SAMPLE_LOAD_FLASH && !sampleMemory_get(0, &s), "flash can't be written");
	failWrites = 0;
	CHECK(sampleMemory_load(progress) == SAMPLE_LOAD_OK && checkData(0, 9, 100000, 2, 2) && !flashErrors, "loaded again");
	voiceControl_noteOn(SLOT, 60, 127); play(5);
	CHECK(play(20) > 1000, "and plays");
	return failed;
}
