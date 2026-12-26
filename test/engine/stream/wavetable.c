/*
 * Host test of the engine "wavetable" (test/engine/stream.sh): files from the card image into a simulated
 * flash with SampleMemory.c, then what they sound like.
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
#include "Soundengine/Sequencer/sequencer.h"
#include "Soundengine/MIDI/MidiMessages.h"
#include "menu/menu.h"

int32_t content(int f, uint32_t i, int channel);
uint8_t* makeWav(int f, uint32_t frames, int channels, int bytes, uint32_t rate, int extra, int extensible, size_t* size);
uint8_t* makeAiff(int f, uint32_t frames, int channels, int bytes, uint32_t rate, const char* type, int extra, int last, size_t* size);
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
static void clearFolder(void)
{
	DIR dir;
	FILINFO info;
	char path[24];
	f_opendir(&dir, "/WAVETA~1");
	while(f_readdir(&dir, &info) == FR_OK && info.fname[0])
		sprintf(path, "/WAVETA~1/%s", info.fname), f_unlink(path);
	f_closedir(&dir);
}
static void putAiff(const char* name, int f, uint32_t frames, int ch, int bytes, const char* type)
{
	size_t size;
	uint8_t* const a = makeAiff(f, frames, ch, bytes, 48000, type, 0, 0, &size);
	writeFile(name, a, size);
	free(a);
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
#define SRC (voiceSlots[SLOT].u.shard.e.wavetable)
#define N 64
static float out[400 * N];
static int renderSource(int blocks, float f0)
{
	int b = 0;
	for(; b < blocks; b++)
		if(!wavetable_render(&SRC, b == 0, f0, out + b * N)) { b++; break; }
	return b;
}
static void set(int number, float position, int length)
{
	SRC.number = number; SRC.position = position; SRC.length = length;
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
static uint8_t role(int r) { return slot_rolePar[SLOT][r]; }

int wavetableTest(uint8_t* card)
{
	char a[24], b[24], c[24], d[24];
	SampleMemoryInfo info;
	mmap(FLASH_AREA, SAMPLE_MEMORY_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
	memset(FLASH_AREA, 0xa5, SAMPLE_MEMORY_SIZE);
	FLASH->OPTCR = FLASH_OPTCR_nDBANK;
	printf("--- engine wavetable\n");
	sampleMemory_info(&info); sampleMemory_name(0, a);
	FlashSample s;
	CHECK(!info.loaded && !strcmp(a, "---") && !sampleMemory_get(0, &s), "something else in the flash: no samples");
	CHECK(sampleMemory_load(progress) == SAMPLE_LOAD_NO_FILES && FLASH_AREA[0] == 0xa5, "no folder: nothing is erased");

	f_mkdir("/WAVEFORM"); f_mkdir("/WAVETA~1");
	//more files than places
	putFile("/WAVETA~1/000MONO.WAV", 0, 5001, 1, 2, 44140);
	putFile("/WAVETA~1/001STER.WAV", 1, 30007, 2, 2, 48000);
	putFile("/WAVETA~1/020M24.WAV", 2, 20003, 1, 3, 22050);
	putFile("/WAVETA~1/023S24.WAV", 3, 20001, 2, 3, 44140);
	putFile("/WAVETA~1/KICK.WAV", 6, 16, 1, 2, 44140);
	putFile("/WAVETA~1/030MORE.WAV", 6, 16, 1, 2, 44140);
	putFile("/WAVETA~1/031MORE.WAV", 6, 16, 1, 2, 44140);
	CHECK(sampleMemory_hasChanged(), "nothing loaded yet: at power-on they would be");
	const uint8_t result = sampleMemory_load(progress);
	sampleMemory_info(&info);
	sampleMemory_name(0, a); sampleMemory_name(2, b); sampleMemory_name(4, c); sampleMemory_name(5, d);
	CHECK(result == SAMPLE_LOAD_OK && !flashErrors && !unlocked && info.files == 7 && info.loaded == 5, "loaded %d of %d files, %d %% full", info.loaded, info.files, info.percent);
	CHECK(!strcmp(a, "000MONO") && !strcmp(b, "KICK") && !strcmp(c, "023S24") && !strcmp(d, "---") && !sampleMemory_get(5, &s), "names: %s, %s, %s, %s", a, b, c, d);
	CHECK(checkData(0, 0, 5001, 1, 2) && checkData(1, 1, 30007, 2, 2) && checkData(3, 2, 20003, 1, 3) && checkData(4, 3, 20001, 2, 3) && checkData(2, 6, 16, 1, 2), "every frame: mono, stereo, 16 and 24 bit");
	//at power-on only if something is different
	CHECK(!sampleMemory_hasChanged(), "the same files: stay");
	putFile("/WAVETA~1/031MORE.WAV", 6, 17, 1, 2, 44140);
	CHECK(!sampleMemory_hasChanged(), "a file beyond the 5th changed: stay");
	putFile("/WAVETA~1/KICK.WAV", 6, 18, 1, 2, 44140);
	CHECK(sampleMemory_hasChanged(), "another size: new");
	putFile("/WAVETA~1/KICK.WAV", 6, 16, 1, 2, 44140);
	CHECK(!sampleMemory_hasChanged(), "as before: stay");
	f_mount(0, SDPath, 0);
	for(uint32_t i = 0; i < 1 << 27; i += 32) if(!memcmp(card + i, "KICK    WAV", 11)) card[i + 24]++;	//the date
	MX_FATFS_ReInit(); memset(&SDFatFS, 0, sizeof(FATFS)); f_mount(&SDFatFS, SDPath, 1);
	CHECK(sampleMemory_hasChanged(), "another date: new");
	f_rename("/WAVETA~1/KICK.WAV", "/WAVETA~1/SNARE.WAV");
	CHECK(sampleMemory_hasChanged(), "another name: new");
	cardPresent = 0;
	CHECK(!sampleMemory_hasChanged(), "no card: stay");
	cardPresent = 1;
	sampleStream_name(0, a);
	CHECK(!strcmp(a, "000MONO"), "the list of the streams is there after the check: %s", a);
	clearFolder();
	putAiff("/WAVETA~1/000MONO.AIF", 0, 5001, 1, 2, NULL);
	putAiff("/WAVETA~1/001S24.AIF", 3, 20001, 2, 3, NULL);
	putAiff("/WAVETA~1/002WIDE.AIF", 4, 3001, 1, 4, NULL);
	putAiff("/WAVETA~1/003FLOAT.AIF", 5, 3001, 1, 4, "fl32");
	putAiff("/WAVETA~1/004SOWT.AIF", 6, 3001, 2, 2, "sowt");
	CHECK(sampleMemory_hasChanged() && sampleMemory_load(progress) == SAMPLE_LOAD_OK && sampleMemory_numLoaded() == 5 && !sampleMemory_hasChanged(), "5 AIFF files");
	CHECK(checkData(0, 0, 5001, 1, 2) && checkData(1, 3, 20001, 2, 3) && checkData(2, 4, 3001, 1, 3) && checkData(3, 5, 3001, 1, 3) && checkData(4, 6, 3001, 2, 2), "every frame: AIFF with 16, 24, 32 bit, float and sowt");
	//not all can be loaded
	clearFolder();
	putFile("/WAVETA~1/000MONO.WAV", 0, 100000, 1, 2, 44140);
	putFile("/WAVETA~1/004LONG.WAV", 4, 200000, 1, 2, 44140);
	putFile("/WAVETA~1/005THREE.WAV", 5, 1000, 3, 2, 44140);
	putWide("/WAVETA~1/020FLOAT.WAV", 4, 3001, 1, 48000);
	putWide("/WAVETA~1/021WIDE.WAV", 3, 3001, 0, 96000);
	CHECK(sampleMemory_load(progress) == SAMPLE_LOAD_OK && !flashErrors && (sampleMemory_info(&info), info.files == 5 && info.loaded == 3), "loaded %d of %d files, %d %% full", info.loaded, info.files, info.percent);
	CHECK(checkData(1, 4, 3001, 1, 3) && checkData(2, 3, 3001, 1, 3), "every frame: float and 32 bit, behind files that failed");
	sampleMemory_name(4, c);
	CHECK(sampleMemory_numLoaded() == 3 && !sampleMemory_get(3, &s) && !sampleMemory_get(4, &s), "3 to choose from");
	CHECK(!sampleMemory_failed(0, a, b) && !sampleMemory_failed(5, a, b) && sampleMemory_failed(3, a, b) && !strcmp(a, "004LONG") && !strcmp(b, "no space") && !strcmp(c, "bad format"), "why not loaded: %s, %s; %s", a, b, c);
	//those to listen to
	clearFolder();
	putWave("/WAVETA~1/006SAW.WAV", 600, 44140, saw600);
	putWave("/WAVETA~1/007MORPH.WAV", 40000, 44140, morph);
	putWave("/WAVETA~1/008SINE.WAV", 20000, 44140, sine1000);
	putFile("/WAVETA~1/009TINY.WAV", 5, 9, 1, 2, 44140);
	{
		//ready-made: 40 cycles of 2048 samples, from a sine to its 5th harmonic
		size_t size;
		uint8_t* const w = makeWav(0, 40 * 2048, 1, 2, 44100, 0, 0, &size);
		int16_t* const x = (int16_t*)(w + size) - 40 * 2048;
		for(int i = 0; i < 40 * 2048; i++) x[i] = (int16_t)lrint(20000 * (i / 2048 / 39. * sin(10 * M_PI * (i + .5) / 2048) + (1 - i / 2048 / 39.) * sin(2 * M_PI * (i + .5) / 2048)));
		writeFile("/WAVETA~1/022READY.WAV", w, size);
		free(w);
	}
	CHECK(sampleMemory_load(progress) == SAMPLE_LOAD_OK && !flashErrors && (sampleMemory_info(&info), info.files == 5 && info.loaded == 4), "loaded %d of %d files, %d %% full", info.loaded, info.files, info.percent);
	sampleStream_name(0, a);
	CHECK(!strcmp(a, "000MONO"), "the list of the streams is back: %s", a);

	{
		//the automation of the old engine's settings is removed from all steps, the rest stays
		static PatternSet want;
		uint8_t* const x = (uint8_t*)seq_patternSet.seq_subStepPattern;
		for(size_t i = 0; i < sizeof(seq_patternSet.seq_subStepPattern); i++) x[i] = HAL_RNG_GetRandomNumber(NULL) >> 13;
		want = seq_patternSet;
		int removed = 0;
		Step* st = &want.seq_subStepPattern[0][0][0];
		for(int i = 0; i < NUM_PATTERN * NUM_TRACKS * NUM_STEPS; i++, st++)
			for(int r = 0; r < NUM_SLOT_ROLES; r++)
			{
				if(seq_automationTarget(st->param1Nr) == role(r)) st->param1Nr = NO_AUTOMATION, st->param1Val = 0, removed++;
				if(seq_automationTarget(st->param2Nr) == role(r)) st->param2Nr = NO_AUTOMATION, st->param2Val = 0, removed++;
			}
		kitEngines_assign(SLOT, ENGINE_WAVETABLE);
		CHECK(removed > 100 && !memcmp(&want, &seq_patternSet, sizeof want), "engine changed: %d automations of its settings removed", removed);
		memset(&seq_patternSet, 0, sizeof seq_patternSet);
	}
	CHECK(activeParameters[PAR_FILTER_TYPE_1 + SLOT] == FILTER_OFF - 1 && activeParameters[PAR_DRIVE1 + SLOT] == initKit[8 + PAR_DRIVE1 + SLOT], "starts with the filter off and drive %d", activeParameters[PAR_DRIVE1 + SLOT]);
	//--- wavetable
	for(int note = 24; note <= 108; note += 28)
	{
		const double f0 = 440 * pow(2, (note - 69) / 12.) / REAL_FS;
		set(0, 0.5f, 3);
		renderSource(400, f0);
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
		set(1, 0, length);
		double still = 0, moving = 0;
		renderSource(400, f0);
		for(int i = N; i < 400 * N; i++) still = fmax(still, fabs(out[i] - out[i-1]));
		for(int k = 0; k < 400; k++) SRC.position = 0.5f + 0.5f * sinf(k * 0.1f), wavetable_render(&SRC, k == 0, f0, out + k * N);
		for(int i = N; i < 400 * N; i++) moving = fmax(moving, fabs(out[i] - out[i-1]));
		set(1, 1, length);
		renderSource(400, f0);
		for(int i = N; i < 400 * N; i++) still = fmax(still, fabs(out[i] - out[i-1]));
		CHECK(moving < 1.5 * still, "window of %d samples moved: largest step %.4f, at rest %.4f", 256 << length, moving, still);
	}
	//sta turned from one end to the other in 4 s: how much one cycle differs from the one before. (jumping from
	//window to window: 1.5 times the level)
	for(int length = 0; length < 4; length++)
	{
		enum { P = 400 };
		set(1, 0, length);
		static float last[P];
		double most = 0, level = 0, sum = 0;
		int n = 0;
		for(int b = 0; b < 2760; b++)
		{
			SRC.position = (int)(127. * b / 2760) / 127.f;
			wavetable_render(&SRC, b == 0, 1.f / P, out);
			for(int i = 0; i < N; i++)
			{
				sum += (out[i] - last[n]) * (out[i] - last[n]), level += out[i] * out[i], last[n] = out[i];
				if(++n == P) n = 0, most = b > 10 && sum > most ? sum : most, sum = 0;
			}
		}
		level = sqrt(level / (2760 * N));
		CHECK(sqrt(most / P) < 0.45 * level && level > 0.2, "window of %d samples through the whole sample: level %.2f, largest change from cycle to cycle %.2f", 256 << length, level, sqrt(most / P));
	}
	//--- a ready-made wavetable: its cycles, mixed as they are
	CHECK(sampleMemory_get(3, &s) && s.numFrames == 40 * 512 && s.cycle == 512 && sampleMemory_get(1, &s) && s.cycle == 0, "2048 samples per cycle: stored with 512");
	for(int k = 0; k <= 4; k++)
	{
		const float f0 = 1.f / 512;
		set(3, k / 4.f, 0);
		renderSource(400, f0);
		const double one = pow(10, level(out + 100 * N, 256 * N, f0) / 20), five = pow(10, level(out + 100 * N, 256 * N, 5 * f0) / 20);
		CHECK(fabs(one - (1 - k / 4.) * 0.61) < 0.01 && fabs(five - k / 4. * 0.61) < 0.01, "position %d of 4: fundamental %.3f, 5th %.3f", k, one, five);
	}
	//--- the sub octave
	{
		static float dry[400 * N], start[N];
		const float f0 = 1.f / 200;
		for(int shape = 0; shape < 3; shape++)
		{
			SRC.sub = 0; SRC.shape = shape; set(3, 0, 0);
			renderSource(400, f0);
			memcpy(dry, out, sizeof dry);
			const double none = level(out + 100 * N, 300 * N, f0 / 2);
			SRC.sub = 1;
			renderSource(400, f0);
			memcpy(start, out, sizeof start);
			double peak = 0, dc = 0, off = 0, one = 0;
			for(int i = 0; i < 300 * N; i++) peak = fmax(peak, fabs(out[i]));
			for(int i = 0; i < 400 * 48; i++) dc += out[i] / (400 * 48);
			//(the 2nd harmonic of the lopsided triangle adds to the note)
			//in phase: the sum starts at 0 and rises with the note
			for(int i = 0; i < 40; i++) one += start[i];
			//repeats after two cycles of the note
			for(int i = 0; i < 300 * N - 400; i++) off = fmax(off, fabs(out[i] - out[i + 400]));
			CHECK(none < -90 && level(out + 100 * N, 300 * N, f0 / 2) > -14 && fabs(level(out + 100 * N, 300 * N, f0) - level(dry + 100 * N, 300 * N, f0) + 6) < 3 && peak <= 1 && fabs(dc) < 0.002 && off < 0.002 && fabs(start[0]) < 0.05 && one > 4,
				"sub %d: octave below %.1f dB (without %.0f), note %.1f dB, peak %.2f, dc %.4f, repeats within %.4f", shape, level(out + 100 * N, 300 * N, f0 / 2), none, level(out + 100 * N, 300 * N, f0), peak, dc, off);
			//still there after a long time: no drift between the two
			for(int b = 1; b < 20000; b++) wavetable_render(&SRC, 0, 0.0123f, out);
			SRC.sub = 0.5f;
			const double high = 2000. / REAL_FS;
			set(2, 0, 3); renderSource(400, high);
			double alias = -200;
			for(double x = 0.002; x < 0.5; x += 0.0002)
			{
				if(fabs(x / (high / 2) - round(x / (high / 2))) * high / 2 < 0.0006) continue;
				alias = fmax(alias, level(out, 64 * N, x));
			}
			CHECK(alias < -40, "sub %d at 2 kHz: beside the harmonics %.1f dB", shape, alias);
		}
		//level and wave changed while it plays: no larger steps than with the settings at rest
		double still = 0, moving = 0;
		for(int shape = 0; shape < 3; shape++)
		{
			SRC.sub = 1; SRC.shape = shape; set(3, 0, 0); renderSource(400, f0);
			for(int i = 1; i < 400 * N; i++) still = fmax(still, fabs(out[i] - out[i-1]));
		}
		for(int k = 0; k < 400; k++) SRC.sub = k / 7 % 2, SRC.shape = k / 5 % 3, wavetable_render(&SRC, k == 0, f0, out + k * N);
		for(int i = 1; i < 400 * N; i++) moving = fmax(moving, fabs(out[i] - out[i-1]));
		CHECK(moving < 1.5 * still, "sub switched while playing: largest step %.4f, at rest %.4f", moving, still);
		SRC.sub = 0; SRC.shape = 0;
	}
	//--- as a voice
	sampleSource_stopAll();
	setPar(role(WAVETABLE_ROLE_SHAPE), 2); setPar(role(WAVETABLE_ROLE_SUB), 127);
	CHECK(SRC.shape == 2 && SRC.sub == 1.f, "the settings arrive");
	setPar(role(WAVETABLE_ROLE_SHAPE), 0); setPar(role(WAVETABLE_ROLE_SUB), 0);
	setPar(PAR_VOL1 + SLOT, 100);
	setPar(role(WAVETABLE_ROLE_NUMBER), 2); setPar(role(WAVETABLE_ROLE_POSITION), 0);
	play(200);
	double l;
	for(int how = 0; how < 3; how++)
	{
		voiceControl_noteOn(SLOT, 60, 127); play(1000); l = play(20);
		if(how == 0) voiceControl_noteOn(SLOT, 60, 0);
		else if(how == 1) sampleSource_stopTrack(SLOT);
		else sampleSource_stopAll();
		play(10);
		CHECK(l > 1000 && play(20) == 0, "level %.0f, stopped by %s", l, how == 0 ? "velocity 0" : how == 1 ? "mute" : "the sequencer");
	}
	setPar(PAR_VELOD3, 20);
	voiceControl_noteOn(SLOT, 60, 127); play(1500);
	CHECK(play(20) == 0, "ends with the envelope");
	setPar(PAR_VELOD3, 127);
	voiceControl_noteOn(SLOT, 60, 127); play(20);
	for(int i = 0; i < 1500; i++)
	{
		const uint32_t x = HAL_RNG_GetRandomNumber(NULL);
		setPar(role(1 + x % 5), (x >> 8) % (x % 5 == 4 ? 4 : x % 5 == 3 ? 3 : 128));
		if(x >> 16 & 1) setPar(PAR_COARSE1 + 2 * SLOT, x >> 24 & 127);
		if(x >> 17 & 1) voiceControl_noteOn(SLOT, 60, x >> 18 & 127);
		play(1);
	}
	CHECK(isfinite(play(5)), "1500 random settings and hits");
	setPar(PAR_COARSE1 + 2 * SLOT, 60); setPar(role(WAVETABLE_ROLE_SUB), 0);
	//--- trouble while loading
	setPar(role(WAVETABLE_ROLE_NUMBER), 0); setPar(role(WAVETABLE_ROLE_POSITION), 0);
	voiceControl_noteOn(SLOT, 60, 127); play(10);
	putFile("/WAVETA~1/000MONO.WAV", 9, 100000, 2, 2, 44140);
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
