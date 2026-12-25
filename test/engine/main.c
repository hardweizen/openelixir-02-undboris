/*
 * Host render harness for the OpenElixir-02 audio engine.
 *
 * Drives the engine only through entry points that stay stable while the
 * engine is refactored:
 *   soundengine_init()            engine start-up
 *   frontParser_parseUartData()   UI -> engine bytes: parameters, LFO and velocity targets
 *   voiceControl_noteOn()         triggers (tracks 1-7)
 *   mixer_calcNextSampleBlock()   rendering
 * and writes every rendered sample of both DACs to a file, so the output of two
 * source trees can be compared with cmp. Usage: render <output file>
 */
#if __has_include("Soundengine/DSPAudio/Scale.h")
#include "Soundengine/DSPAudio/Scale.h"
#include "Soundengine/DSPAudio/MasterFx.h"
#define HAVE_SCALE 1
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <math.h>
#include "stm32f7xx_hal.h"
#include "main.h"
#include "Soundengine/Soundengine.h"
#include "Soundengine/DSPAudio/mixer.h"
#include "Soundengine/FxBus.h"
#include "Soundengine/MIDI/MidiVoiceControl.h"
#include "Soundengine/MIDI/CortexParser.h"
#include "Soundengine/MIDI/MidiMessages.h"
#include "Parameters.h"
#include "menu/menu.h"
#include "Preset/InitKit.h"
#include "Soundengine/MIDI/ParameterArray.h"
#include "Soundengine/DSPAudio/wavetable.h"
#include "Soundengine/DSPAudio/transientTables.h"

#define NUM_KITS		32
#define BLOCKS_PER_KIT	400

//---------------------------------------------------------------- environment
static uint32_t rngState = 1;
static uint32_t rnd(uint32_t n)	//deterministic, independent of the engine's RNG
{
	rngState = rngState * 1103515245u + 12345u;
	return (rngState >> 8) % n;
}

static uint32_t hwRngState = 0x12345678;
uint32_t HAL_RNG_GetRandomNumber(RNG_HandleTypeDef *h)
{
	(void)h;
	hwRngState ^= hwRngState << 13;
	hwRngState ^= hwRngState >> 17;
	hwRngState ^= hwRngState << 5;
	return hwRngState;
}

static float faders[6];
float adc_getFaderVolume(uint8_t idx)
{
	return faders[idx];
}

//map the peripheral and core register ranges as plain memory (GPIO jack
//switches, DWT, FPU, timers are read/written by the engine)
static void mapPeripherals(void)
{
	const struct { uintptr_t base; size_t size; } regions[] = {
		{ 0x40000000u, 0x20000000u },
		{ 0xE0000000u, 0x00100000u },
	};
	for(unsigned i = 0; i < sizeof(regions) / sizeof(regions[0]); i++)
	{
		void* p = mmap((void*)regions[i].base, regions[i].size, PROT_READ | PROT_WRITE,
				MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
		if(p != (void*)regions[i].base)
		{
			perror("mmap peripheral region");
			exit(2);
		}
	}
}

static void setJackSwitches(uint32_t mask)
{
	*(volatile uint32_t*)&switch_l1_GPIO_Port->IDR = ((mask & 1) ? switch_l1_Pin : 0) | ((mask & 2) ? switch_r1_Pin : 0);
	*(volatile uint32_t*)&switch_l2_GPIO_Port->IDR = ((mask & 4) ? switch_l2_Pin : 0) | ((mask & 8) ? switch_r2_Pin : 0);
}

//---------------------------------------------------------------- UI messages
static void sendFront(uint8_t status, uint8_t data1, uint8_t data2)
{
	frontParser_parseUartData(status);
	frontParser_parseUartData(data1);
	frontParser_parseUartData(data2);
}

//--fx-wet: the effect without its dry signal, as since the voices have sends
static int fxWet;
static void sendParam(uint16_t par, uint8_t value)
{
	if(fxWet && par == PAR_FX_DRY_WET) value = 100;
	//the UI keeps the kit in activeParameters; the engine reads it back when it
	//resets modulation targets to the unmodulated values
	activeParameters[par] = value;
	if(par < 128)
	{
		sendFront(MIDI_CC, (uint8_t)par, value);
	}
	else
	{
		sendFront(FRONT_CC_2, (uint8_t)(par - 128), value);
	}
}

static void sendTarget(uint8_t status, uint8_t voice, uint8_t param)
{
	if(fxWet && param == PAR_FX_DRY_WET) param = 0;
	sendFront(status, (uint8_t)(((param & 0x80) >> 7) | (voice << 1)), param & 0x7f);
}

//parameters that are not plain sound parameters on the engine side
static int skipParam(uint16_t par)
{
	return par == PAR_NONE || par == PAR_NRPN_DATA_ENTRY_COARSE || par == PAR_NRPN_FINE
		|| par == PAR_NRPN_COARSE || par == PAR_BANK_CHANGE
		|| (par >= PAR_VEL_DEST_1 && par <= PAR_VEL_DEST_6)
		|| (par >= PAR_TARGET_LFO1 && par <= PAR_TARGET_LFO6)
		|| (par >= PAR_VOICE_LFO1 && par <= PAR_VOICE_LFO6);
}

//a random value in the range the UI allows for this parameter (ranges_gen.c)
void harness_valueRange(uint16_t par, uint8_t* min, uint8_t* max);
static uint8_t randomValue(uint16_t par)
{
	uint8_t min, max;
	harness_valueRange(par, &min, &max);
	return (uint8_t)(min + rnd(max - min + 1u));
}

//a random modulation target the UI could send (it only offers parameters the
//engine can modulate, i.e. with a parameterArray pointer)
static uint8_t randomTarget(void)
{
	uint16_t par;
	do { par = (uint16_t)(1 + rnd(END_OF_SOUND_PARAMETERS - 1)); } while(parameterArray[par].ptr == NULL);
	return (uint8_t)par;
}

static void loadKit(int kit)
{
	for(uint16_t par = 0; par < END_OF_SOUND_PARAMETERS; par++)
	{
		if(skipParam(par)) continue;
		const uint8_t init = par < INIT_KIT_SIZE - 8 ? initKit[8 + par] : 0;	//the init kit lacks the last parameter
		sendParam(par, kit == 0 ? init : randomValue(par));
	}
	for(uint8_t v = 0; v < 6; v++)
	{
		sendTarget(FRONT_CC_LFO_TARGET, v, randomTarget());
		sendTarget(FRONT_CC_VELO_TARGET, v, randomTarget());
	}
	for(uint8_t i = 0; i < 6; i++)
	{
		const float f = (float)rnd(128) / 127.f;
		faders[i] = kit == 0 ? 1.f : f * f;
	}
	setJackSwitches(kit == 0 ? 0xf : rnd(16));
}

//---------------------------------------------------------------- integrity
//the constant tables in DTCM are writable memory on the target: an out-of-bounds
//write from a neighbouring buffer would silently change them (and the sound)
static uint32_t fnv(const void* p, size_t n)
{
	const uint8_t* b = p;
	uint32_t h = 2166136261u;
	while(n--) h = (h ^ *b++) * 16777619u;
	return h;
}
static uint32_t tablesHash(void)
{
	return fnv(transientData, sizeof(transientData)) ^ fnv(transientVolumeTable, sizeof(transientVolumeTable)) * 3u
		^ fnv(sine_table, sizeof(sine_table)) * 7u;
}

//---------------------------------------------------------------- engine switching
#if __has_include("Soundengine/DSPAudio/VoiceSlot.h")
#include "Soundengine/DSPAudio/VoiceSlot.h"
#define HAVE_VOICE_SLOTS 1
#if __has_include("Preset/KitEngines.h")
#include "Preset/KitEngines.h"
#include "Soundengine/MIDI/MidiParser.h"
#ifdef KIT_ENGINES_BLOCK_SIZE	//the engine checks need the current KitEngines API (older trees only render)
#define HAVE_KIT_ENGINES 1
#endif

//the UI sends to the sound engine like this in the firmware too
void frontPanel_sendData(uint8_t status, uint8_t data1, uint8_t data2)
{
	sendFront(status, data1, data2);
}
#endif

static int16_t engOut[OUTPUT_DMA_SIZE * 2], engOut2[OUTPUT_DMA_SIZE * 2];

static int slotHasNan(void)
{
	for(int s = 0; s < NUM_VOICE_SLOTS; s++)
	{
		const VoiceCommon* c = &voiceSlots[s].u.c;
		if(isnan(c->egValueOscVol) || isnan(c->filter.s1) || isnan(c->filter.s2) || isnan(c->combinedVolume)) return 1;
	}
	return 0;
}

//render until silent; returns the number of blocks that had sound, peak in *peak
static int renderSound(int maxBlocks, int* peak, int* nan)
{
	int last = -1;
	*peak = 0;
	for(int b = 0; b < maxBlocks; b++)
	{
		mixer_calcNextSampleBlock(engOut, engOut2);
		for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++)
		{
			const int a = abs(engOut[i]) > abs(engOut2[i]) ? abs(engOut[i]) : abs(engOut2[i]);
			if(a > *peak) *peak = a;
			if(a > 32) last = b;
		}
		*nan |= slotHasNan();
	}
	return last + 1;
}

static int nrpnFail;
//the numbers have a gap (a removed engine)
static int engineExists(uint8_t engine)
{
#ifdef HAVE_ENGINE_SINEFM
	return slot_isEngine(engine);
#else
	return 1;
#endif
}
static void switchEngine(uint8_t slot, uint8_t engine)
{
#ifdef HAVE_KIT_ENGINES
	//like a received NRPN 98: the sound engine switches, then the UI applies the switch rules
	MidiMsg m = { 0 };
	m.status = MIDI_CC2;
	m.data1 = PAR_SLOT_ENGINE - 128;
	m.data2 = (uint8_t)(slot * 4 + engine);
#ifdef SLOT_ENGINE_EXT_BASE
	if(engine >= 4)	//engines added later: 24 + slot + 6*(engine-4)
		m.data2 = (uint8_t)(SLOT_ENGINE_EXT_BASE + slot + NUM_VOICE_SLOTS * (engine - 4));
#endif
	midiParser_ccHandler(m, 1, 0, 0.f);
	if(voiceSlots[slot].engine != engine)
	{
		printf("NRPN 98: slot %u didn't get engine %u\n", slot + 1, engine);
		nrpnFail = 1;
	}
	kitEngines_assign(slot, engine);
#else
	slot_setEngine(slot, engine);
#endif
}

#ifdef HAVE_KIT_ENGINES
//Voice level checks render a copy of a slot's voice directly (no mixer, FX or
//other voices), so every run starts from the same state (oscillator phases,
//noise sequence) and only the voice itself is measured.
static void voiceTrigger(VoiceSlot* c, uint8_t slot, uint8_t second)
{
	switch(c->engine)
	{
	case ENGINE_SNARE:	Snare_trigger(&c->u.snare, 127, 60);			break;
	case ENGINE_CYMBAL:	Cymbal_trigger(&c->u.cymbal, 127, 60);			break;
	case ENGINE_HIHAT:	HiHat_trigger(&c->u.hat, 127, second, 60);		break;
#ifdef HAVE_ENGINE_MODAL
	case ENGINE_MODAL:	Modal_trigger(&c->u.modal, 127, 60);			break;
#endif
#ifdef HAVE_ENGINE_SHARD
	case ENGINE_STRING:
	case ENGINE_PARTICLE:
#ifdef HAVE_ENGINE_SINEFM
	case ENGINE_SINE:
	case ENGINE_FM:
#ifdef HAVE_ENGINE_VA
	case ENGINE_VA:
#endif
#else
	case ENGINE_TRX_BD:
#endif
		Shard_trigger(&c->u.shard, 127, 60);			break;
#endif
	default:			Drum_trigger(&c->u.drum, 127, 60);				break;
	}
	if(slot == NUM_VOICE_SLOTS - 1) c->u.c.oscVolEg.decay = c->decay[second];	//as slot_trigger()
}

//render blocks; returns a hash of the output, *len = number of blocks with sound
static uint32_t voiceRender(VoiceSlot* c, int blocks, int* len)
{
	int16_t buf[OUTPUT_DMA_SIZE];
	uint32_t h = 2166136261u;
	int last = -1;
	for(int b = 0; b < blocks; b++)
	{
		SVF_recalcFreq(&c->u.c.filter);
		switch(c->engine)
		{
		case ENGINE_SNARE:	Snare_calcAsync(&c->u.snare);	Snare_calcSyncBlock(&c->u.snare, buf, OUTPUT_DMA_SIZE);		break;
		case ENGINE_CYMBAL:	Cymbal_calcAsync(&c->u.cymbal);	Cymbal_calcSyncBlock(&c->u.cymbal, buf, OUTPUT_DMA_SIZE);	break;
		case ENGINE_HIHAT:	HiHat_calcAsync(&c->u.hat);		HiHat_calcSyncBlock(&c->u.hat, buf, OUTPUT_DMA_SIZE);		break;
#ifdef HAVE_ENGINE_MODAL
		case ENGINE_MODAL:	Modal_calcAsync(&c->u.modal);	Modal_calcSyncBlock(&c->u.modal, buf, OUTPUT_DMA_SIZE);	break;
#endif
#ifdef HAVE_ENGINE_SHARD
		case ENGINE_STRING:
		case ENGINE_PARTICLE:
#ifdef HAVE_ENGINE_SINEFM
		case ENGINE_SINE:
		case ENGINE_FM:
#ifdef HAVE_ENGINE_VA
		case ENGINE_VA:
#endif
#else
		case ENGINE_TRX_BD:
#endif
			Shard_calcAsync(&c->u.shard);	Shard_calcSyncBlock(&c->u.shard, buf, OUTPUT_DMA_SIZE);	break;
#endif
		default:			calcDrumVoiceAsync(&c->u.drum);	calcDrumVoiceSyncBlock(&c->u.drum, buf, OUTPUT_DMA_SIZE);	break;
		}
		h = fnv(buf, sizeof(buf)) ^ h * 16777619u;
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++) if(abs(buf[i]) > 32) last = b;
	}
	if(len) *len = last + 1;
	return h;
}

static uint32_t slotSoundHash(uint8_t slot)
{
	static VoiceSlot c;
	c = voiceSlots[slot];
	hwRngState = 0x12345678;
	voiceTrigger(&c, slot, 0);
	return voiceRender(&c, 200, NULL);
}

//slot 6: track 7 must use decay B (longer here) and cut a sounding track 7 the
//other way round: track 6 after track 7 ends no later than track 6 alone
static int decayTest(void)
{
	static VoiceSlot c;
	int lenA, lenB, lenCut;
	const uint8_t slot = NUM_VOICE_SLOTS - 1;
	c = voiceSlots[slot]; hwRngState = 0x12345678;
	voiceTrigger(&c, slot, 0); voiceRender(&c, 3000, &lenA);
	c = voiceSlots[slot]; hwRngState = 0x12345678;
	voiceTrigger(&c, slot, 1); voiceRender(&c, 3000, &lenB);
	c = voiceSlots[slot]; hwRngState = 0x12345678;
	voiceTrigger(&c, slot, 1); voiceRender(&c, 5, NULL);
	voiceTrigger(&c, slot, 0); voiceRender(&c, 3000, &lenCut);
	printf("  slot 6 decay A %d, B %d, B cut by A %d", lenA, lenB, lenCut);
	int tolerance = 0;
#ifdef HAVE_ENGINE_VA
	if(c.engine == ENGINE_VA) tolerance = 6;	//its waves run on: the end of the tail depends on their phase
#endif
	return !(lenB > lenA && lenCut <= lenA + tolerance);
}

//every engine specific parameter of a slot must change the sound of the engine
//the slot runs, except the roles that engine doesn't have
static int roleTest(int round)
{
	int fail = 0;
	printf("  roles (x = changes the sound):");
	for(uint8_t s = 0; s < NUM_VOICE_SLOTS; s++)
	{
		const uint8_t engine = voiceSlots[s].engine;
		printf("  %d:", s + 1);
		//an active setting first, so that turning one role to 0 must change the
		//sound: roles 0-5 at 100 (FM amount > 0, waveform PWM, ...), role 6 at 1
		//(mix mode on, 1 repeat; many repeats can silence a short attack), and
		//the slot's PWM at 64 (PWM at pulse width 0 is silent) and its main
		//oscillator a sine (a noise carrier ignores the FM modulators)
		static const uint8_t oscWave[NUM_VOICE_SLOTS] = { PAR_OSC_WAVE_DRUM1, PAR_OSC_WAVE_DRUM2, PAR_OSC_WAVE_DRUM3, PAR_OSC_WAVE_SNARE, PAR_WAVE1_CYM, PAR_WAVE1_HH };
		uint8_t saved[NUM_SLOT_ROLES];
		const uint8_t savedPwm = activeParameters[PAR_PWM_1 + s];
		const uint8_t savedWave = activeParameters[oscWave[s]];
		sendParam(PAR_PWM_1 + s, 64);
		sendParam(oscWave[s], SINE);
		for(uint8_t role = 0; role < NUM_SLOT_ROLES; role++)
		{
			saved[role] = activeParameters[slot_rolePar[s][role]];
			sendParam(slot_rolePar[s][role], role == 6 ? 1 : 100);
		}
		for(uint8_t role = 0; role < NUM_SLOT_ROLES; role++)
		{
			const uint8_t par = slot_rolePar[s][role];
			const uint32_t a = slotSoundHash(s);
			sendParam(par, 0);
			const uint32_t b = slotSoundHash(s);
			sendParam(par, role == 6 ? 1 : 100);
			const int unused = (engine == ENGINE_SNARE && role == 0) || (engine == ENGINE_HIHAT && role == 6)
#ifdef HAVE_ENGINE_SHARD
				|| (engine == ENGINE_STRING && (role == 0 || role > 4)) || (engine == ENGINE_PARTICLE && (role == 0 || role > 3))
#ifdef HAVE_ENGINE_VA
				|| (engine == ENGINE_VA && role == 3)	//glide: from note to note, see vaTest
#endif
#ifndef HAVE_ENGINE_SINEFM
				|| (engine == ENGINE_TRX_BD && role == 6)
#endif
#endif
				;
			printf("%c", a != b ? 'x' : '.');
			if((a != b) == unused)
			{
				fail = 1;
			}
		}
		for(uint8_t role = 0; role < NUM_SLOT_ROLES; role++)
		{
			sendParam(slot_rolePar[s][role], saved[role]);
		}
		sendParam(PAR_PWM_1 + s, savedPwm);
		sendParam(oscWave[s], savedWave);
	}
	printf("\n");
	(void)round;
	return fail;
}
#endif

#ifdef HAVE_KIT_ENGINES
//the engine block in kit files: round trip, and stock engines for anything else
static int blockTest(void)
{
	static const uint8_t engines[NUM_VOICE_SLOTS] = { ENGINE_HIHAT, ENGINE_SNARE, ENGINE_DRUM, ENGINE_CYMBAL, ENGINE_DRUM, ENGINE_SNARE };
	uint8_t stock[NUM_VOICE_SLOTS], out[NUM_VOICE_SLOTS], block[32];
	int fail = 0;
	kitEngines_setStock(stock);
	const uint8_t size = kitEngines_encode(engines, block);
	kitEngines_decode(block, size, out);
	fail |= memcmp(out, engines, sizeof(out)) != 0;
	kitEngines_decode(block, (uint16_t)(size + 10), out);		//more bytes after the block
	fail |= memcmp(out, engines, sizeof(out)) != 0;
	kitEngines_decode(block, (uint16_t)(size - 1), out);		//truncated
	fail |= memcmp(out, stock, sizeof(out)) != 0;
	kitEngines_decode(block, 0, out);							//no block (stock firmware kit)
	fail |= memcmp(out, stock, sizeof(out)) != 0;
	block[1] = 'X';												//not a block
	kitEngines_decode(block, size, out);
	fail |= memcmp(out, stock, sizeof(out)) != 0;
	block[1] = 'E'; block[5] = NUM_ENGINES;					//invalid engine: that slot stock
	kitEngines_decode(block, size, out);
	fail |= out[0] != stock[0] || memcmp(&out[1], &engines[1], NUM_VOICE_SLOTS - 1) != 0;
	printf("engine block in kit files: %s\n", fail ? "FAILED" : "ok");
	return fail;
}

#if KIT_ENGINES_API >= 2
//parameter mapping between slots (menu pages and value types of switched
//slots): every parameter of a slot belongs to it and maps back and forth
static int mapTest(void)
{
	int fail = 0;
	for(uint16_t par = 1; par < END_OF_SOUND_PARAMETERS; par++)
	{
		const uint8_t slot = kitEngines_slotOfParam(par);
		if(slot >= NUM_VOICE_SLOTS)
			continue;
		for(uint8_t to = 0; to < NUM_VOICE_SLOTS; to++)
		{
			const uint16_t mapped = kitEngines_mapParam(par, slot, to);
			const uint16_t back = kitEngines_mapParam(mapped, to, slot);
			const uint16_t expect = (par == PAR_VELOD6_OPEN && to != slot) ? PAR_VELOD6_CLOSED : par;	//decay B -> decay
			if(kitEngines_slotOfParam(mapped) != to || back != expect)
			{
				printf("  map: par %u slot %u -> %u gives %u, back %u\n", par, slot + 1, to + 1, mapped, back);
				fail = 1;
			}
		}
	}
	printf("parameter mapping between slots: %s\n", fail ? "FAILED" : "ok");
	return fail;
}
#endif
#endif

#if KIT_ENGINES_API >= 3
//loading a voice from another kit (LOAD + voice): the slot gets the other kit's
//values and engine, the other voices stay as they are, the LFO target only
//comes along if that LFO modulated the voice itself
static int loadVoiceTest(void)
{
	static uint8_t kit[END_OF_SOUND_PARAMETERS], before[END_OF_SOUND_PARAMETERS];
	int fail = 0, peak, nan = 0;
	for(uint8_t slot = 0; slot < NUM_VOICE_SLOTS; slot++)
	{
		for(uint8_t engine = 0; engine < NUM_ENGINES; engine++)
		{
			if(!engineExists(engine)) continue;
			loadKit(0);
			kitEngines_setStock(kitEngines);
			kitEngines_apply();
			for(uint16_t par = 1; par < END_OF_SOUND_PARAMETERS; par++)
				kit[par] = skipParam(par) ? 0 : randomValue(par);
			const uint8_t lfoOnItself = (slot + engine) % 2;
			kit[PAR_VOICE_LFO1 + slot] = lfoOnItself ? slot + 1 : (slot + 1) % NUM_VOICE_SLOTS + 1;
			kit[PAR_TARGET_LFO1 + slot] = pgm_read_byte(&modTargetVoiceOffsets[kit[PAR_VOICE_LFO1 + slot] - 1].start) + 2;
			kit[PAR_VEL_DEST_1 + slot] = pgm_read_byte(&modTargetVoiceOffsets[slot].start) + 1;
			memcpy(before, activeParameters, sizeof(before));

#if KIT_ENGINES_API >= 5
			uint8_t masterFx[NUM_MASTER_FX];
			for(uint8_t i = 0; i < NUM_MASTER_FX; i++) masterFx[i] = (uint8_t)(i + 40);
			kitEngines_loadVoice(slot, engine, kit, masterFx);
			for(uint8_t i = 0; i < NUM_VOICE_SLOTS; i++)
			{
				const uint8_t fx = i == slot ? masterFx[MFX_SEND_FX1 + i] : 0, rvb = i == slot ? masterFx[MFX_SEND_RVB1 + i] : 0;
				if(masterFx_value[MFX_SEND_FX1 + i] != fx || activeParameters[PAR_SEND_FX1 + i] != fx
						|| masterFx_value[MFX_SEND_RVB1 + i] != rvb || activeParameters[PAR_SEND_RVB1 + i] != rvb)
				{
					printf("voice load, slot %u: sends of voice %u wrong\n", slot + 1, i + 1);
					fail = 1;
				}
				masterFx_set(MFX_SEND_FX1 + i, 0); masterFx_set(MFX_SEND_RVB1 + i, 0);
				activeParameters[PAR_SEND_FX1 + i] = activeParameters[PAR_SEND_RVB1 + i] = 0;
			}
#else
			kitEngines_loadVoice(slot, engine, kit);
#endif

			int bad = voiceSlots[slot].engine != engine || kitEngines[slot] != engine;
			for(uint16_t par = 1; par < END_OF_SOUND_PARAMETERS; par++)
			{
				const uint8_t owner = kitEngines_slotOfParam(par);
				if(par == PAR_TARGET_LFO1 + slot)
					bad |= activeParameters[par] != (lfoOnItself ? kit[par] : 0);
				else if(par == PAR_VOICE_LFO1 + slot)
					bad |= activeParameters[par] != slot + 1;
				else if(owner == slot)
					bad |= activeParameters[par] != kit[par];
				else if(!(par >= PAR_TARGET_LFO1 && par <= PAR_TARGET_LFO6) && !(par >= PAR_VEL_DEST_1 && par <= PAR_VEL_DEST_6))
					bad |= activeParameters[par] != before[par];	//other voices (their targets may be turned off)
			}
			voiceControl_noteOn(slot, 60, 127);
			bad |= renderSound(800, &peak, &nan) == 0 && kit[PAR_VOL1 + slot] > 10
#ifdef HAVE_ENGINE_MIDI
					&& engine != ENGINE_MIDI
#endif
#ifdef MIXER_USB_INPUT_OFF
					&& kit[PAR_AUDIO_OUT1 + slot] != MIXER_ROUTING_OFF
#endif
					;
			if(bad)
			{
				printf("  load voice: slot %u engine %u FAILED\n", slot + 1, engine);
				fail = 1;
			}
		}
	}
	printf("load voice from another kit: %s\n", fail || nan ? "FAILED" : "ok");
	return fail || nan;
}
#endif

#ifdef HAVE_ENGINE_MIDI
#define NUM_SHARD_ENGINES (ENGINE_VA + 1)
#else
#define NUM_SHARD_ENGINES NUM_ENGINES
#endif
#ifdef HAVE_ENGINE_SHARD
#ifdef HAVE_ENGINE_SINEFM
//string, particle, sine and fm: no click when a sounding voice is hit again, silent voices rest, and
//one of two particle voices gets the diffuser
static int shardTest(void)
{
	static const char* const names[] = { "string", "particle", "", "sine", "fm", "VA" };
	int fail = 0, peak, nan = 0;
	loadKit(0);
	kitEngines_setStock(kitEngines);
	kitEngines_apply();
	for(uint8_t e = ENGINE_STRING; e < NUM_SHARD_ENGINES; e++)
	{
		if(!engineExists(e)) continue;
		switchEngine(0, e);
		int16_t buf[OUTPUT_DMA_SIZE];
		VoiceSlot* c = &voiceSlots[0];
		ShardVoice* v = &c->u.shard;
		if(e == ENGINE_SINE)
			sendParam(slot_rolePar[0][3], 0);	//without its click
		if(e == ENGINE_STRING)
			sendParam(slot_rolePar[0][1], 20);	//the default rings for half a minute
		int last = 0, step = 0, stepHit = 0, loudest = 0;
		for(int b = 0; b < 200; b++)
		{
			const int hit = b % 37 == 0;
			if(hit) Shard_trigger(v, 127, 60);
			Shard_calcAsync(v);
			Shard_calcSyncBlock(v, buf, OUTPUT_DMA_SIZE);
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++)
			{
				const int d = abs(buf[i] - last);
				if(b && hit && i < 4) { if(d > stepHit) stepHit = d; }
				else if(d > step) step = d;
				if(abs(buf[i]) > loudest) loudest = abs(buf[i]);
				last = buf[i];
			}
		}
		int b = 0;
		for(; b < 20000 && v->sounding; b++)
		{
			Shard_calcAsync(v);
			Shard_calcSyncBlock(v, buf, OUTPUT_DMA_SIZE);
		}
		//sine and fm restart, the previous hit fades out within 1 ms (7 % per sample)
#ifdef HAVE_ENGINE_VA
		//the filter envelope lets the edges of va's waves through at a hit
		if(e == ENGINE_VA && stepHit < step * 3 / 2) stepHit = step;
#endif
		const int bad = (stepHit > step && ((e != ENGINE_SINE && e != ENGINE_FM) || stepHit > loudest / 10)) || loudest < 3000 || v->sounding;
		printf("  %s: peak %d, largest step %d, at a new hit %d, rests after %d blocks%s\n", names[e - ENGINE_STRING], loudest, step, stepHit, b, bad ? " FAILED" : "");
		fail |= bad;
	}
	//diffuser: slot 1 has it, slot 2 is dry, after slot 1 has ended slot 2 gets it
	uint32_t dry, wet, busy;
	switchEngine(0, ENGINE_PARTICLE);
	switchEngine(1, ENGINE_PARTICLE);
	sendParam(slot_rolePar[0][1], 0);
	sendParam(slot_rolePar[1][1], 0);
	wet = slotSoundHash(1);
	shardParticle_stop(&(ShardParticle){ .slot = 1, .active = 1 });
	{
		static VoiceSlot c;
		c = voiceSlots[0];
		voiceTrigger(&c, 0, 0);
		voiceRender(&c, 5, NULL);	//slot 1 sounds
		dry = slotSoundHash(1);
		shardParticle_stop(&c.u.shard.e.particle);
	}
	busy = slotSoundHash(1);
	const int bad = dry == wet || busy != wet;
	printf("  particle diffuser shared: %s\n", bad ? "FAILED" : "ok");
	fail |= bad;
	(void)peak; (void)nan;
	printf("string, particle, sine, fm: %s\n", fail ? "FAILED" : "ok");
	return fail;
}
#ifdef HAVE_ENGINE_MIDI
//the engine midi: notes and CCs instead of sound, USB audio as its input
extern uint8_t midiStub[256][3], usbStub_active;
extern int midiStub_num;
extern int16_t usbStub_sent[OUTPUT_DMA_SIZE * 6];
extern int16_t usbStub_host[OUTPUT_DMA_SIZE * 4];
static void midiBlocks(int n) { for(int b = 0; b < n; b++) mixer_calcNextSampleBlock(engOut, engOut2); }
static void midiKit(uint8_t slot)
{
	loadKit(0);
	for(uint8_t i = 0; i < NUM_MASTER_FX; i++) masterFx_set(i, masterFx_defaults[i]);
	kitEngines_setStock(kitEngines);
	kitEngines_apply();
	for(uint8_t v = 0; v < 6; v++)
	{
		sendTarget(FRONT_CC_LFO_TARGET, v, 0), sendTarget(FRONT_CC_VELO_TARGET, v, 0);
		sendParam(PAR_AUDIO_OUT1 + v, MIXER_ROUTING_DAC1_STEREO);
		midi_MidiChannels[v] = v + 3;
	}
	midi_MidiChannels[6] = 9;
	midiBlocks(1500);
	kitEngines_assign(slot, ENGINE_MIDI);
	masterFx_set(MFX_SEND_FX1 + slot, 0);
	masterFx_set(MFX_SEND_RVB1 + slot, 0);
	midiStub_num = 0;
	midiBlocks(200);
}
//plays a note like the sequencer, returns the blocks until the note off (0: none)
static int midiPlay(uint8_t track, uint8_t note, uint8_t vel, uint8_t* sent)
{
	midiStub_num = 0;
	voiceControl_noteOn(track, note, vel);
	midiVoice_noteOn(track, note, vel);
	*sent = midiStub[midiStub_num - 1][0] == (0x90 | midi_MidiChannels[track]) && midiStub[midiStub_num - 1][2] == vel ? midiStub[midiStub_num - 1][1] : 255;
	const int num = midiStub_num;
	for(int b = 1; b < 12000; b++)
	{
		midiBlocks(1);
		if(midiStub_num > num) return midiStub[num][0] == (0x80 | midi_MidiChannels[track]) ? b : -1;
	}
	return 0;
}
static int midiVoiceTest(void)
{
	int fail = 0, bad = 0;
	uint8_t sent;
	for(uint8_t slot = 0; slot < NUM_VOICE_SLOTS; slot++)
	{
		//choosing the engine sends nothing, every CC setting sends its number once
		midiKit(slot);
		if(midiStub_num) bad = 1, printf("  slot %d: %d messages after the choice\n", slot + 1, midiStub_num);
		for(uint16_t par = 1; par < END_OF_SOUND_PARAMETERS; par++)
		{
			const uint8_t setting = kitEngines_midiSetting(par);
			if(setting >= NUM_MIDI_CCS || kitEngines_slotOfParam(par) != slot) continue;
			const uint8_t cc = midiVoice_cc(setting), want = cc == 74 ? 127 : cc == 73 || cc == 71 || cc == 1 ? 0 : 64;
			if(activeParameters[par] != want || voiceSlots[slot].u.midi.value[setting] != want) bad = 1, printf("  slot %d cc %d: default %d\n", slot + 1, cc, activeParameters[par]);
		}
		uint8_t seen[128] = { 0 }, count = 0;
		for(uint16_t par = 1; par < END_OF_SOUND_PARAMETERS; par++)
		{
			const uint8_t setting = kitEngines_midiSetting(par);
			midiStub_num = 0;
			if(skipParam(par) || kitEngines_slotOfParam(par) != slot) continue;
			sendParam(par, par == PAR_AUDIO_OUT1 + slot ? 0 : 101);
			midiBlocks(20);
			if(setting < NUM_MIDI_CCS)
			{
				const uint8_t cc = midiVoice_cc(setting);
				if(midiStub_num != 1 || midiStub[0][0] != (0xb0 | (slot + 3)) || midiStub[0][1] != cc || midiStub[0][2] != 101 || seen[cc]) bad = 1, printf("  slot %d par %d cc %d: %d\n", slot + 1, par, cc, midiStub_num);
				seen[cc] = 1;
				count++;
			}
			else if(midiStub_num) bad = 1, printf("  slot %d par %d sends\n", slot + 1, par);
		}
		if(count != NUM_MIDI_CCS) bad = 1;

		//a kit with the same values sends nothing, another value only this one
		midiStub_num = 0;
		kitEngines_apply();
		for(uint16_t par = 1; par < END_OF_SOUND_PARAMETERS; par++) if(kitEngines_midiSetting(par) < NUM_MIDI_CCS) sendParam(par, par == PAR_RESO_1 + slot ? 5 : 101);
		midiBlocks(100);
		if(midiStub_num != 1 || midiStub[0][1] != 71 || midiStub[0][2] != 5) bad = 1;

		//notes: as written, transposed, in the scale, folded into the range
		midiKit(slot);
		if(!midiPlay(slot, 60, 100, &sent) || sent != 60) bad = 1, printf("  slot %d note %d\n", slot + 1, sent);
		if(midiPlay(slot, 72, 1, &sent) < 1 || sent != 72) bad = 1;
		sendParam(PAR_COARSE1 + 2 * slot, 53);
		midiPlay(slot, 60, 100, &sent);
		if(sent != 53) bad = 1;
		sendParam(PAR_COARSE1 + 2 * slot, 127);
		midiPlay(slot, 127, 100, &sent);
		if(sent > 127 || sent % 12 != 194 % 12) bad = 1;
		sendParam(PAR_COARSE1 + 2 * slot, 60);
		masterFx_set(MFX_SCALE_ROOT, 0);
		masterFx_set(MFX_SCALE_TYPE, 0);		//C major
		masterFx_set(MFX_QUANT1 + slot, 1);
		static const uint8_t major[12] = { 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1 };
		for(uint8_t n = 48; n < 72; n++)
		{
			midiPlay(slot, n, 100, &sent);
			if(!major[sent % 12] || abs(sent - n) > 1) bad = 1, printf("  slot %d scale %d -> %d\n", slot + 1, n, sent);
		}
		masterFx_set(MFX_QUANT1 + slot, 0);
	}
	printf("  midi notes and CCs in every slot: %s\n", bad ? "FAILED" : "ok");
	fail |= bad;

	//gate time: at 120 BPM a step is 125 ms = 86.2 blocks
	bad = 0;
	midiKit(5);
	sendParam(PAR_VELOD6_CLOSED, 28);
	sendParam(PAR_VELOD6_OPEN, 56);
	const int a = midiPlay(5, 60, 100, &sent), b = midiPlay(6, 60, 100, &sent);
	sendParam(PAR_VELOD6_CLOSED, 0);
	const int shortest = midiPlay(5, 60, 100, &sent);
	sendParam(PAR_VELOD6_CLOSED, 127);
	const int hold = midiPlay(5, 60, 100, &sent);
	midiStub_num = 0;
	kitEngines_assign(5, ENGINE_DRUM);
	bad = abs(a - 43) > 1 || abs(b - 172) > 1 || shortest != 11 || hold != 0 || midiStub_num < 1 || midiStub[0][0] != 0x88;
	printf("  midi gate 1/2, 2, 1/8 step, hold: %d, %d, %d, %d blocks: %s\n", a, b, shortest, hold, bad ? "FAILED" : "ok");
	fail |= bad;

	//velocity on a CC: before the note. LFO: steady stream below the limit
	bad = 0;
	midiKit(1);
	sendParam(PAR_FILTER_FREQ_1 + 1, 64);
	midiBlocks(20);
	activeParameters[PAR_VELO_MOD_AMT_1 + 1] = 127;
	sendParam(PAR_VELO_MOD_AMT_1 + 1, 127);
	sendTarget(FRONT_CC_VELO_TARGET, 1, PAR_FILTER_FREQ_1 + 1);
	midiPlay(1, 60, 127, &sent);
	bad |= midiStub[0][0] != 0xb4 || midiStub[0][1] != 74 || midiStub[0][2] != 127 || midiStub[1][0] != 0x94;
	sendTarget(FRONT_CC_VELO_TARGET, 1, 0);
	sendTarget(FRONT_CC_LFO_TARGET, 1, slot_rolePar[1][2]);
	sendParam(PAR_AMOUNT_LFO1 + 1, 127);
	sendParam(PAR_FREQ_LFO1 + 1, 60);
	midiBlocks(200);
	midiStub_num = 0;
	int low = 127, high = 0;
	for(int k = 0; k < 30; k++)
	{
		midiStub_num = 0;
		midiBlocks(100);
		if(midiStub_num > 100 / 3 + 1) bad = 1;
		for(int m = 0; m < midiStub_num; m++)
		{
			if(midiStub[m][1] != 16) bad = 1;
			if(midiStub[m][2] < low) low = midiStub[m][2];
			if(midiStub[m][2] > high) high = midiStub[m][2];
		}
	}
	bad |= low > 5 || high < 122;
	printf("  midi CC by velocity and LFO (%d - %d): %s\n", low, high, bad ? "FAILED" : "ok");
	fail |= bad;

	//audio input: every slot, stereo and mono, middle and hard left; volume; sends
	bad = 0;
	for(uint8_t slot = 0; slot < NUM_VOICE_SLOTS; slot++)
	{
		midiKit(slot);
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++) usbStub_host[4 * i] = 8000, usbStub_host[4 * i + 1] = -4000;
		usbStub_active = 1;
		mixer_usbInput[0] = mixer_usbInput[1] = MIXER_USB_INPUT_OFF;		//channels 1+2 only through the track
		static const int want[2][2] = { { 0, 0 }, { 8000, -4000 } };
		for(uint8_t input = 0; input < 2; input++)
		{
			sendParam(slot_rolePar[slot][MIDI_ROLE_INPUT], input);
			midiBlocks(100);
			if(midiVoice_inputTrack() != (input ? slot + 1 : 0) || abs(engOut2[126] - want[input][0]) > 60 || abs(engOut2[127] - want[input][1]) > 60)
				bad = 1, printf("  slot %d input %d: %d %d, track %d\n", slot + 1, input, engOut2[126], engOut2[127], midiVoice_inputTrack());
		}
		//drive and sample rate, the same on both sides
		sendParam(slot_rolePar[slot][MIDI_ROLE_INPUT], MIDI_INPUT_USB);
		sendParam(PAR_DRIVE1 + slot, 100);
		midiBlocks(100);
		const float shape = voiceSlots[slot].u.c.distortion.shape;
		for(int side = 0; side < 2; side++)
		{
			const float x = (side ? -4000 : 8000) / 32767.f, want = 32767.f * (1 + shape) * x / (1 + shape * fabsf(x));
			if(shape < 1.f || fabsf(engOut2[126 + side] - want) > 200.f) bad = 1, printf("  slot %d drive: %d, not %.0f\n", slot + 1, engOut2[126 + side], want);
		}
		sendParam(PAR_DRIVE1 + slot, 0);
		sendParam(PAR_VOICE_DECIMATION1 + slot, 60);
		midiBlocks(100);
		int changes[2] = { 0, 0 }, apart = 0;
		static int16_t before[2];
		for(int k = 0; k < 50; k++)
		{
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++) usbStub_host[4 * i] = (k * OUTPUT_DMA_SIZE + i) * 9 % 9000, usbStub_host[4 * i + 1] = -usbStub_host[4 * i];
			midiBlocks(1);
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++)
			{
				for(int side = 0; side < 2; side++) changes[side] += engOut2[2 * i + side] != before[side], before[side] = engOut2[2 * i + side];
				if(k && abs(before[0] + before[1]) > 2) apart++;	//(k = 0: still holds the last signal)
			}
		}
		if(changes[0] < 50 || changes[0] > 50 * OUTPUT_DMA_SIZE * 3 / 4 || changes[0] != changes[1] || apart) bad = 1, printf("  slot %d sample rate: %d, %d changes, %d apart\n", slot + 1, changes[0], changes[1], apart);
		sendParam(PAR_VOICE_DECIMATION1 + slot, 127);
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++) usbStub_host[4 * i] = 8000, usbStub_host[4 * i + 1] = -4000;
		sendParam(PAR_PAN1 + slot, 0);		//(slots 1-6 in a row? see kitEngines_slotParams)
		midiBlocks(100);
		if(voiceSlots[slot].u.c.pan == 0 && (abs(engOut2[126] - 8000) > 60 || abs(engOut2[127]) > 60)) bad = 1, printf("  slot %d pan: %d %d\n", slot + 1, engOut2[126], engOut2[127]);
		sendParam(PAR_AUDIO_OUT1 + slot, MIXER_ROUTING_DAC1_R);
		midiBlocks(100);
		if(engOut2[126] || abs(engOut2[127] - 2000) > 20) bad = 1, printf("  slot %d mono output: %d %d\n", slot + 1, engOut2[126], engOut2[127]);
		sendParam(PAR_AUDIO_OUT1 + slot, MIXER_ROUTING_DAC2_STEREO);
		sendParam(PAR_VOL1 + slot, 0);
		midiBlocks(100);
		if(engOut[126] || engOut[127] || engOut2[126] || engOut2[127]) bad = 1;

		//the reverb, with the voice's own sound on output 2: only the send is on output 1
		sendParam(PAR_VOL1 + slot, 127);
		sendParam(PAR_FX_ROUTING, MIXER_ROUTING_DAC1_STEREO);
		int peak[2];
		for(int s = 0; s < 2; s++)
		{
			masterFx_set(MFX_SEND_RVB1 + slot, s ? 127 : 0);
			peak[s] = 0;
			for(int k = 0; k < 600; k++)
			{
				for(int i = 0; i < OUTPUT_DMA_SIZE; i++) usbStub_host[4 * i] = usbStub_host[4 * i + 1] = (i / 16) % 2 ? 8000 : -8000;
				midiBlocks(1);
				for(int i = 0; i < 2 * OUTPUT_DMA_SIZE; i++) if(abs(engOut2[i]) > peak[s]) peak[s] = abs(engOut2[i]);
			}
		}
		masterFx_set(MFX_SEND_RVB1 + slot, 0);
		if(peak[0] || peak[1] < 100) bad = 1, printf("  slot %d reverb send: %d, %d\n", slot + 1, peak[0], peak[1]);
		//out "off": only the sends, in stereo
		usbStub_active = 0;
		midiBlocks(20000);
		usbStub_active = 1;
		sendParam(PAR_AUDIO_OUT1 + slot, MIXER_ROUTING_OFF);
		sendParam(PAR_PAN1 + slot, 63);
		sendParam(PAR_FX_TYPE, FX_OFF + 1);
		masterFx_set(MFX_SEND_RVB1 + slot, 127);
		sendParam(PAR_FX_ROUTING, MIXER_ROUTING_DAC2_STEREO);
		int most = 0, sent = 0;
		for(int k = 0; k < 400; k++)
		{
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++) usbStub_host[4 * i] = usbStub_host[4 * i + 1] = (i / 16) % 2 ? 8000 : -8000;
			midiBlocks(1);
			for(int i = 0; i < 2 * OUTPUT_DMA_SIZE; i++) if(abs(engOut[i]) > most) most = abs(engOut[i]);
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++) sent |= usbStub_sent[6 * i + slot];
		}
		if(engOut2[126] || engOut2[127] || most < 100 || sent) bad = 1, printf("  slot %d off: %d %d, reverb %d, sent back %d\n", slot + 1, engOut2[126], engOut2[127], most, sent);
		masterFx_set(MFX_SEND_RVB1 + slot, 0);
		sendParam(PAR_FX_TYPE, FX_OFF);
		sendParam(PAR_FX_ROUTING, MIXER_ROUTING_DAC1_STEREO);
		mixer_usbInput[0] = mixer_usbInput[1] = 0;
		usbStub_active = 0;
		midiBlocks(1500);
	}
	printf("  midi audio input with pan, output, volume and send: %s\n", bad ? "FAILED" : "ok");
	fail |= bad;

	//kits: saved and loaded; the reserved number is the stock engine
	uint8_t block[64], engines[NUM_VOICE_SLOTS] = { ENGINE_MIDI, ENGINE_RESERVED, ENGINE_VA, ENGINE_MIDI, ENGINE_CYMBAL, ENGINE_MIDI }, decoded[NUM_VOICE_SLOTS];
	kitEngines_decode(block, kitEngines_encode(engines, block), decoded);
	bad = decoded[0] != ENGINE_MIDI || decoded[1] != ENGINE_DRUM || decoded[3] != ENGINE_MIDI || decoded[5] != ENGINE_MIDI
			|| slot_engineCommandEngine(72) != ENGINE_MIDI || slot_engineCommandSlot(77) != 5;
	fail |= bad;
	printf("midi: %s\n", fail ? "FAILED" : "ok");
	for(uint8_t v = 0; v < 8; v++) midi_MidiChannels[v] = 0;
	kitEngines_setStock(kitEngines);
	kitEngines_apply();
	return fail;
}
#endif
//kits with the removed engine trx-bd get the sine engine with similar settings, in every slot
static int trxBdKitTest(void)
{
	int fail = 0;
	for(uint8_t slot = 0; slot < NUM_VOICE_SLOTS; slot++)
	{
		uint8_t block[64], engines[NUM_VOICE_SLOTS], params[END_OF_SOUND_PARAMETERS], before[END_OF_SOUND_PARAMETERS];
		loadKit(0);
		kitEngines_setStock(engines);
		engines[slot] = ENGINE_REMOVED;
		memcpy(params, activeParameters, sizeof(params));
		for(uint8_t i = 0; i < NUM_VOICE_SLOTS; i++) params[PAR_VOICE_LFO1 + i] = i + 1, params[PAR_TARGET_LFO1 + i] = 0;
		const uint8_t trx[NUM_SLOT_ROLES] = { 20, 40, 50, 0, 40, 60, 0 };	//its defaults
		for(uint8_t role = 0; role < NUM_SLOT_ROLES; role++) params[slot_rolePar[slot][role]] = trx[role];
		params[PAR_VELOD1 + 2 * slot] = 127;
		if(slot == NUM_VOICE_SLOTS - 1) params[PAR_VELOD6_OPEN] = 127;
		memcpy(before, params, sizeof(params));
		const uint8_t size = kitEngines_encodeKit(engines, params, masterFx_defaults, block);
		uint8_t out[NUM_VOICE_SLOTS];
		kitEngines_decodeKit(block, size, out, params);
		int bad = out[slot] != ENGINE_SINE || params[slot_rolePar[slot][2]] != 62 || params[slot_rolePar[slot][3]] != 40
				|| params[slot_rolePar[slot][6]] || params[PAR_VELOD1 + 2 * slot] > 20 || params[PAR_VELOD1 + 2 * slot] < 3;
		for(uint16_t par = 1; par < END_OF_SOUND_PARAMETERS; par++)
			if(kitEngines_slotOfParam(par) != slot && params[par] != before[par]) bad = 1;
		for(uint8_t i = 0; i < NUM_VOICE_SLOTS; i++)
			if(i != slot && out[i] != engines[i]) bad = 1;
		if(slot == 0) printf("  trx-bd kit: sweep decay %d, decay %d\n", params[slot_rolePar[0][1]], params[PAR_VELOD1]);
		fail |= bad;
	}
	//by NRPN the old number does nothing
	loadKit(0);
	kitEngines_setStock(kitEngines);
	kitEngines_apply();
	kitEngines_assign(0, ENGINE_REMOVED);
	slot_setEngine(0, ENGINE_REMOVED);
	fail |= kitEngines[0] != ENGINE_DRUM || voiceSlots[0].engine != ENGINE_DRUM;
	printf("kits with trx-bd load as sine: %s\n", fail ? "FAILED" : "ok");
	return fail;
}
//another engine starts from its defaults, but the voice keeps its output
static int engineOutputTest(void)
{
	int fail = 0;
	for(uint8_t slot = 0; slot < NUM_VOICE_SLOTS; slot++)
	{
		loadKit(0);
		kitEngines_setStock(kitEngines);
		kitEngines_apply();
		for(uint8_t i = 0; i < NUM_VOICE_SLOTS; i++) sendParam(PAR_AUDIO_OUT1 + i, i + 1), activeParameters[PAR_AUDIO_OUT1 + i] = i + 1;
		sendParam(PAR_AUDIO_OUT1 + slot, MIXER_ROUTING_FX_BUS);
		activeParameters[PAR_AUDIO_OUT1 + slot] = MIXER_ROUTING_FX_BUS;
		for(uint8_t engine = 0; engine < NUM_ENGINES; engine++)
		{
			if(!slot_isEngine(engine)) continue;
			kitEngines_assign(slot, engine);
			fail |= kitEngines[slot] != engine;
			for(uint8_t i = 0; i < NUM_VOICE_SLOTS; i++)
			{
				const uint8_t out = i == slot ? MIXER_ROUTING_FX_BUS : i + 1;
				fail |= activeParameters[PAR_AUDIO_OUT1 + i] != out || mixer_audioRouting[i] != out;
			}
		}
	}
	printf("output stays with another engine: %s\n", fail ? "FAILED" : "ok");
	return fail;
}
//every setting at its limits, all pitches: finite, within 16 bit, and the drum's level at most
static int sineFmTest(void)
{
	int fail = 0;
	float out[SINEFM_BLOCK_SIZE];
	for(int k = 0; k < 20000; k++)
	{
		SineSource s;
		FmSource f;
		sineSource_init(&s);
		fmSource_init(&f);
		float* const a[7] = { &s.fold, &s.sub, &s.harmonic, &s.noiseLevel, &s.sweep, &s.sweepDecay, &s.click };
		float* const b[7] = { &f.ratio1, &f.fine1, &f.depth1, &f.feedback1, &f.ratio2, &f.depth2, &f.tone };
		for(int i = 0; i < 7; i++)
		{
			const int limit = rand() % 3;
			*a[i] = limit == 0 ? 0.f : limit == 1 ? 127.f : (rand() % 1270) * 0.1f;
			*b[i] = *a[i];
		}
		const float f0 = 0.0001f * powf(4500.f, (rand() % 1001) / 1000.f);
		for(int n = 0; n < 4; n++)
		{
			sineSource_render(&s, n == 0, f0, out);
			for(int i = 0; i < SINEFM_BLOCK_SIZE; i++) if(!(fabsf(out[i]) <= 1.f)) fail = 1;
			fmSource_render(&f, n == 0, f0, out);
			for(int i = 0; i < SINEFM_BLOCK_SIZE; i++) if(!(fabsf(out[i]) <= 1.001f)) fail = 1;
		}
	}
	printf("sine, fm with extreme settings: %s\n", fail ? "FAILED" : "ok");
	return fail;
}

#ifdef HAVE_ENGINE_VA
//level of a frequency (relative to the sample rate) in a signal, Hann window
static double toneLevel(const float* x, int n, double f)
{
	double re = 0, im = 0;
	for(int i = 0; i < n; i++)
	{
		const double w = 1. - cos(2. * M_PI * i / n);
		re += w * x[i] * cos(2. * M_PI * f * i);
		im += w * x[i] * sin(2. * M_PI * f * i);
	}
	return 2. * sqrt(re * re + im * im) / n;
}
//VA: extreme settings, spectrum of the waves, detuning, sub, glide, filter envelope, defaults
static int vaTest(void)
{
	enum { LEN = 256 * VA_BLOCK_SIZE };
	static float x[LEN];
	int fail = 0, bad = 0;
	float peak = 0.f;
	VaSource s;
	for(int k = 0; k < 20000; k++)
	{
		vaSource_init(&s);
		float* const a[7] = { &s.shape, &s.width, &s.detune, &s.sub, &s.envAmount, &s.envDecay, &s.glide };
		for(int n = 0; n < 6; n++)
		{
			//all settings jump while it plays
			for(int i = 0; i < 7; i++) *a[i] = rand() % 3 == 0 ? 0.f : rand() % 2 ? 127.f : (rand() % 1270) * 0.1f;
			s.dirty = 1;
			const float f0 = 0.0001f * powf(4500.f, (rand() % 1001) / 1000.f);
			vaSource_render(&s, n % 3 == 0, n == 0, f0, x);
			for(int i = 0; i < VA_BLOCK_SIZE; i++)
			{
				if(!(fabsf(x[i]) <= 4.f)) bad = 1;
				if(fabsf(x[i]) > peak) peak = fabsf(x[i]);
			}
			const float g = vaSource_glide(&s, 440.f), c = vaSource_filterStep(&s);
			if(!(g > 0.f && g < 20000.f && c >= 1.f && c <= 129.f)) bad = 1;
		}
	}
	printf("  va with extreme settings: peak %.3f %s\n", peak, bad ? "FAILED" : "ok");
	fail |= bad;

	//harmonics of saw, square and triangle (relative to the first), and the largest alias in between
	const double f0 = 1000.3 / REAL_FS;
	for(int wave = 0; wave < 3; wave++)
	{
		vaSource_init(&s);
		s.shape = wave == 0 ? 64.f : wave == 1 ? 127.f : 0.f;
		for(int i = 0; i < LEN; i += VA_BLOCK_SIZE) vaSource_render(&s, i == 0, i == 0, f0, &x[i]);
		double mean = 0;
		for(int i = 0; i < LEN; i++) mean += x[i] / LEN;
		const double h1 = toneLevel(x, LEN, f0), h2 = toneLevel(x, LEN, 2 * f0) / h1, h3 = toneLevel(x, LEN, 3 * f0) / h1;
		const double expect2 = wave == 0 ? 0.5 : 0., expect3 = wave == 2 ? 1 / 9. : 1 / 3.;
		double alias = 0;
		for(int h = 23; h < 60; h++)	//harmonics above half the sample rate, folded back below 5 kHz
		{
			const double folded = fabs(h * f0 - round(h * f0));
			if(folded * REAL_FS < 5000. && toneLevel(x, LEN, folded) > alias) alias = toneLevel(x, LEN, folded);
		}
		bad = fabs(h2 - expect2) > 0.02 || fabs(h3 - expect3) > 0.02 || fabs(mean) > 0.01 || 20. * log10(alias / h1) > -50.;
		printf("  va %s: level %.2f, 2nd %.3f, 3rd %.3f, mean %.4f, alias %.0f dB %s\n", wave == 0 ? "saw" : wave == 1 ? "square" : "triangle",
				h1, h2, h3, mean, 20. * log10(alias / h1), bad ? "FAILED" : "ok");
		fail |= bad;
	}
	//sub an octave below, detuned pair around the pitch, narrow pulse without offset
	vaSource_init(&s);
	s.shape = 127.f; s.sub = 127.f; s.width = 127.f; s.detune = 127.f;
	for(int i = 0; i < LEN; i += VA_BLOCK_SIZE) vaSource_render(&s, i == 0, i == 0, f0, &x[i]);
	double mean = 0;
	for(int i = 0; i < LEN; i++) mean += x[i] / LEN;
	const double low = f0 * pow(2., -50. / 1200.), up = f0 * pow(2., 50. / 1200.);
	bad = toneLevel(x, LEN, low / 2) < 0.3 || fabs(toneLevel(x, LEN, low) / toneLevel(x, LEN, up) - 1.) > 0.1
			|| toneLevel(x, LEN, f0) > 0.2 * toneLevel(x, LEN, up) || fabs(mean) > 0.01;
	printf("  va sub %.2f, lower %.3f, middle %.3f, upper %.3f, mean %.4f\n", toneLevel(x, LEN, low / 2), toneLevel(x, LEN, low), toneLevel(x, LEN, f0), toneLevel(x, LEN, up), mean);
	printf("  va sub and detune: %s\n", bad ? "FAILED" : "ok");
	fail |= bad;

	//in a voice: defaults, glide, filter envelope
	loadKit(0);
	kitEngines_setStock(kitEngines);
	kitEngines_apply();
	bad = 0;
	for(uint8_t slot = 0; slot < NUM_VOICE_SLOTS; slot++)
	{
		kitEngines_assign(slot, ENGINE_VA);
		bad |= voiceSlots[slot].u.c.filterType != FILTER_NAIVE_2_POLE || activeParameters[PAR_FILTER_TYPE_1 + slot] != FILTER_NAIVE_2_POLE - 1;
	}
	printf("  va starts with the filter LP2: %s\n", bad ? "FAILED" : "ok");
	fail |= bad;
	ShardVoice* v = &voiceSlots[0].u.shard;
	int16_t buf[OUTPUT_DMA_SIZE];
	sendParam(slot_rolePar[0][3], 64);
	const int blocks = (int)(vaSource_glideTime(64) * REAL_FS / OUTPUT_DMA_SIZE);
	slot_trigger(0, 127, 60);
	for(int b = 0; b < 4; b++) Shard_calcAsync(v), Shard_calcSyncBlock(v, buf, OUTPUT_DMA_SIZE);
	const float start = v->f0;
	slot_trigger(0, 127, 72);
	float last = start;
	bad = 0;
	for(int b = 0; b <= blocks; b++)
	{
		Shard_calcAsync(v), Shard_calcSyncBlock(v, buf, OUTPUT_DMA_SIZE);
		if(v->f0 < last || v->f0 > 2.0001f * start) bad = 1;
		if(b == 0 && v->f0 > 1.3f * start) bad = 1;
		last = v->f0;
	}
	bad |= last < 1.98f * start;
	sendParam(slot_rolePar[0][3], 0);
	slot_trigger(0, 127, 60);
	Shard_calcAsync(v), Shard_calcSyncBlock(v, buf, OUTPUT_DMA_SIZE);
	bad |= fabsf(v->f0 / start - 1.f) > 1e-4f;
	printf("  va glide: %s\n", bad ? "FAILED" : "ok");
	fail |= bad;
	//louder highs at the start of a hit, the voice's cutoff stays, no blow-up
	bad = 0;
	for(int type = 0; type < FILTER_OFF; type++)
	{
		sendParam(PAR_FILTER_TYPE_1, type);
		for(int reso = 0; reso < 128; reso += 127) for(int cut = 0; cut < 128; cut += 127)
		{
			sendParam(PAR_RESO_1, reso);
			sendParam(PAR_FILTER_FREQ_1, cut);
			sendParam(PAR_FILTER_DRIVE_1, 127);
			sendParam(slot_rolePar[0][2], 127);
			const float f = v->filter.f;
			for(int b = 0; b < 400; b++)
			{
				if(b % 60 == 0) slot_trigger(0, 127, 60);
				SVF_recalcFreq(&v->filter);
				Shard_calcAsync(v), Shard_calcSyncBlock(v, buf, OUTPUT_DMA_SIZE);
				if(!isfinite(v->filter.s1) || !isfinite(v->filter.s2) || !isfinite(v->filter.a) || !isfinite(v->filter.b)) bad = 1;
			}
			if(v->filter.f != f) bad = 1;
		}
	}
	sendParam(PAR_FILTER_TYPE_1, FILTER_NAIVE_2_POLE - 1);
	sendParam(PAR_RESO_1, 0);
	sendParam(PAR_FILTER_FREQ_1, 30);
	sendParam(PAR_FILTER_DRIVE_1, 0);
	double highs[2];
	for(int on = 0; on < 2; on++)
	{
		sendParam(slot_rolePar[0][2], on ? 80 : 0);
		for(int b = 0; b < 5000 && (v->sounding || !b); b++) Shard_calcAsync(v), Shard_calcSyncBlock(v, buf, OUTPUT_DMA_SIZE);
		slot_trigger(0, 127, 60);
		int before = 0, slope = 0;
		highs[on] = 0;
		for(int b = 0; b < 10; b++)
		{
			Shard_calcAsync(v), Shard_calcSyncBlock(v, buf, OUTPUT_DMA_SIZE);
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++) 
			{
				highs[on] += abs(buf[i] - before - slope);	//curvature
				slope = buf[i] - before;
				before = buf[i];
			}
		}
	}
	bad |= highs[1] < 1.5 * highs[0];
	printf("  va filter envelope: highs x %.1f %s\n", highs[1] / highs[0], bad ? "FAILED" : "ok");
	fail |= bad;
	printf("va: %s\n", fail ? "FAILED" : "ok");
	return fail;
}
#endif
#endif
#endif

#ifdef HAVE_SCALE
//the kit's scale: with any coarse, fine and played note a voice sounds a note of the scale, for every
//engine; the FM modulators keep their interval; switched off everything is as before
static int scaleTest(void)
{
	static const char* const steps[NUM_SCALES] = { "024579B", "023578A", "0357A", "02479", "03567A", "023579A", "013578A", "023578B", "07" };
	int fail = 0;
	loadKit(0);
	kitEngines_setStock(kitEngines);
	kitEngines_apply();
	for(uint8_t root = 0; root < 12; root++)
	{
		for(uint8_t type = 0; type < NUM_SCALES; type++)
		{
			masterFx_set(MFX_SCALE_ROOT, root);
			masterFx_set(MFX_SCALE_TYPE, type);
			int in[128];
			for(int n = 0; n < 128; n++)
				in[n] = strchr(steps[type], "0123456789AB"[(n + 12 - root) % 12]) != NULL;
			for(int n = -60; n < 195; n++)
			{
				const int c = n < 0 ? 0 : n > 127 ? 127 : n, q = scale_quantize(n);
				int best = 99;
				for(int m = 0; m < 128; m++) if(in[m] && abs(m - c) < best) best = abs(m - c);
				if(q > 127 || !in[q] || abs(q - c) != best) fail = 1;
			}
		}
	}
	printf("  scales: %s\n", fail ? "FAILED" : "ok");
	masterFx_set(MFX_SCALE_ROOT, 9);
	masterFx_set(MFX_SCALE_TYPE, SCALE_MINOR);
	for(uint8_t e = 0; e < NUM_ENGINES; e++)
	{
		if(!engineExists(e)) continue;
		int bad = 0;
		for(uint8_t s = 0; s < NUM_VOICE_SLOTS; s++)
		{
			switchEngine(s, e);
			OscInfo* osc = &voiceSlots[s].u.c.osc;
			OscInfo* mod = e == ENGINE_DRUM ? &voiceSlots[s].u.drum.modOsc : e == ENGINE_CYMBAL ? &voiceSlots[s].u.cymbal.modOsc2 :
					e == ENGINE_HIHAT ? &voiceSlots[s].u.hat.modOsc : NULL;
			for(int k = 0; k < 300; k++)
			{
				const int coarse = 30 + rand() % 60, fine = rand() % 128, note = 48 + rand() % 24, sum = coarse + note - 60;
				sendParam(PAR_COARSE1 + 2 * s, coarse);
				sendParam(PAR_FINE1 + 2 * s, fine);
				masterFx_set(MFX_QUANT1 + s, 0);
				slot_trigger(s, 100, note);
				const float freeFreq = osc->freq, freeMod = mod ? mod->freq : 1.f;
				const float plain = 440.f * powf(2.f, (sum - 69) / 12.f) * midiParser_calcDetune(fine);
				masterFx_set(MFX_QUANT1 + s, 1);
				slot_trigger(s, 100, note);
				const float expect = 440.f * powf(2.f, (scale_quantize(sum) - 69) / 12.f);
				if(fabsf(osc->freq / expect - 1.f) > 1e-3f || fabsf(freeFreq / plain - 1.f) > 1e-3f) bad = 1;
				if(mod && fabsf(mod->freq / freeMod / (expect / (440.f * powf(2.f, (sum - 69) / 12.f))) - 1.f) > 1e-3f
						&& mod->midiFreq >> 8 > 12 && mod->midiFreq >> 8 < 100) bad = 2;
				//turning coarse while it sounds
				sendParam(PAR_COARSE1 + 2 * s, coarse + 1);
				if(fabsf(osc->freq / (440.f * powf(2.f, (scale_quantize(sum + 1) - 69) / 12.f)) - 1.f) > 1e-3f) bad = 3;
			}
			masterFx_set(MFX_QUANT1 + s, 0);
		}
		if(bad) printf("  engine %u in scale: FAILED (%d)\n", e, bad);
		fail |= bad != 0;
	}
	for(uint8_t i = 0; i < NUM_MASTER_FX; i++) masterFx_set(i, masterFx_defaults[i]);
	printf("kit scale: %s\n", fail ? "FAILED" : "ok");
	return fail;
}
#endif

#ifdef CC_DJ_FILTER
//DJ filter: CC 1, NRPN 138 and 139 (resonance)
extern int stub_djFilter, stub_djReso, stub_recorded;
static void midiCc(uint8_t channel, uint8_t cc, uint8_t value)
{
	MidiMsg m = { 0 };
	m.status = MIDI_CC | channel;
	m.data1 = cc;
	m.data2 = value;
	m.bits.length = 2;
	midiParser_parseMidiMessage(m);
}
static int djMidiTest(void)
{
	extern uint8_t midi_MidiChannels[8];
	int fail = 0;
	for(int i = 0; i < 8; i++) midi_MidiChannels[i] = 3;
	stub_djFilter = stub_djReso = -1;
	stub_recorded = 0;
	midiCc(3, 1, 20);
	fail |= stub_djFilter != 20 || activeParameters[PAR_DJ_FILTER] != 20 || stub_djReso != -1 || stub_recorded;
	midiCc(4, 1, 99);	//another channel
	fail |= stub_djFilter != 20;
	static const uint8_t nrpn[2][2] = { { 138, 77 }, { 139, 55 } };
	for(int i = 0; i < 2; i++)
	{
		midiCc(3, 99, nrpn[i][0] >> 7);
		midiCc(3, 98, nrpn[i][0] & 0x7f);
		midiCc(3, 6, nrpn[i][1]);
	}
	fail |= stub_djFilter != 77 || stub_djReso != 55 || activeParameters[PAR_DJ_RESO] != 55;
	printf("DJ filter by MIDI (CC 1, NRPN 138/139): %s\n", fail ? "FAILED" : "ok");
	return fail;
}
#endif

//every slot gets every engine: each track must sound, track 7 must use decay B,
//track 6 must cut track 7, and the engine specific parameters must reach the engine
//a note played while the one before still sounds must not click: compare the part above 1.5 kHz
//with that of a note from silence (without attack: the overlapping note starts at full level too)
//and of the held note. Sine and triangle, two pitches, trigger at 40 places.
enum { CLICK_OVERLAP, CLICK_SILENCE, CLICK_HELD };
#ifdef HAVE_KIT_ENGINES
static float drumTail;	//the loudest fading rest of a cut off note
static double drumClick(uint8_t wave, uint8_t pitch, uint8_t attack, uint8_t drive, int what, int at)
{
	const double a = exp(-2 * M_PI * 1500 / REAL_FS);
	double p[4] = { 0 }, q[4] = { 0 }, peak = 0;
	slot_setEngine(0, ENGINE_SNARE);	//start again
	slot_setEngine(0, ENGINE_DRUM);
	DrumVoice* const v = &voiceSlots[0].u.drum;
	v->osc.waveform = wave;
	v->osc.midiFreq = pitch << 8 | 64;
	v->fmModAmount = v->egPitchModAmount = 0.f;
	v->transGen.volume = 0.f;
	v->vol = 1.f;
	v->pan = 64;
	setDistortionShape(&v->distortion, drive);
	slopeEg2_setAttack(&v->oscVolEg, attack, 0);
	slopeEg2_setDecay(&v->oscVolEg, 110, 0);
	slopeEg2_setSlope(&v->oscVolEg, 64);
	int16_t b[OUTPUT_DMA_SIZE];
	for(int k = 0; k < at + 12; k++)
	{
		if(what != CLICK_SILENCE && k == 5) Drum_trigger(v, 127, 60);
		if(what != CLICK_HELD && k == at) Drum_trigger(v, 127, 65);
		SVF_recalcFreq(&v->filter);
		calcDrumVoiceAsync(v);
		calcDrumVoiceSyncBlock(v, b, OUTPUT_DMA_SIZE);
		if(fabsf(v->tail) > drumTail) drumTail = fabsf(v->tail);
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++)
		{
			double y = b[i];
			for(int j = 0; j < 4; j++) { const double o = a * (q[j] + y - p[j]); p[j] = y; q[j] = o; y = o; }
			if(k >= at && fabs(y) > peak) peak = fabs(y);
		}
	}
	return peak;
}
static int drumOverlapTest(void)
{
	int fail = 0;
	for(int c = 0; c < 16; c++)
	{
		const uint8_t wave = c & 1 ? TRI : SINE, pitch = c & 2 ? 45 : 28, attack = c & 4 ? 20 : 0, drive = c & 8 ? 60 : 0;
		double over = 0, silence = 0, held = 0;
		for(int at = 60; at < 100; at++)
		{
			const double o = drumClick(wave, pitch, attack, drive, CLICK_OVERLAP, at), s = drumClick(wave, pitch, 0, drive, CLICK_SILENCE, at),
					h = drumClick(wave, pitch, attack, drive, CLICK_HELD, at);
			if(o > over) over = o;
			if(s > silence) silence = s;
			if(h > held) held = h;
		}
		const int bad = over > (silence > held ? silence : held) * 1.25 + (drive ? 327 : 20);	//1% of full scale with drive (31% without the fade)
		printf("drum overlap %s pitch %d attack %d drive %d: click %.0f, from silence %.0f, held note %.0f%s\n", c & 1 ? "tri " : "sine", pitch, attack, drive, over, silence, held, bad ? " FAILED" : "");
		fail |= bad;
	}
	drumTail = 0.f;
	for(int c = 0; c < 16; c++)
		for(int at = 60; at < 100; at++)
			drumClick(SINE + (c & 3), c & 4 ? 52 : 40, 0, c & 8 ? 60 : 0, CLICK_OVERLAP, at);
	printf("drum overlap: loudest tail %.0f%s\n", drumTail, drumTail > 32767.f ? " FAILED" : "");
	return fail || drumTail > 32767.f;
}
#endif

static int engineTest(void)
{
	static const char* const names[NUM_ENGINES] = { "drum", "snare", "cymbal", "hihat",
#ifdef HAVE_ENGINE_MODAL
			"modal",
#endif
#ifdef HAVE_ENGINE_SHARD
			"string", "particle", "trx-bd",
#endif
#ifdef HAVE_ENGINE_SINEFM
			"sine", "fm",
#endif
#ifdef HAVE_ENGINE_VA
			"VA",
#endif
	};
	int fail = 0, peak, nan = 0;
#if KIT_ENGINES_API >= 3
	fail |= loadVoiceTest();
#endif
#ifdef HAVE_ENGINE_SINEFM
	fail |= shardTest();
	fail |= trxBdKitTest();
	fail |= engineOutputTest();
	fail |= sineFmTest();
#ifdef HAVE_ENGINE_VA
	fail |= vaTest();
#ifdef HAVE_ENGINE_MIDI
	fail |= midiVoiceTest();
#endif
#endif
#endif
#ifdef HAVE_SCALE
	fail |= scaleTest();
#endif
#ifdef CC_DJ_FILTER
	fail |= djMidiTest();
#endif
#ifdef HAVE_KIT_ENGINES
	fail |= drumOverlapTest();
#endif
	//pitch EG slope 127 made the EG output NaN and stopped the oscillator
	{
#ifdef HAVE_KIT_ENGINES
		kitEngines_setStock(kitEngines);	//(a test before may have left another engine)
		kitEngines_apply();
#endif
		loadKit(0);
		sendParam(PAR_PITCH_SLOPE1, 127);
		sendParam(PAR_MODAMNT1, 100);
		renderSound(400, &peak, &nan);
		voiceControl_noteOn(0, 60, 127);
		const int len = renderSound(800, &peak, &nan);
		const int bad = len == 0 || isnan(voiceSlots[0].u.drum.oscPitchEg.value) || isnan(voiceSlots[0].u.drum.osc.pitchMod);
		printf("pitch EG slope 127: %s\n", bad ? "FAILED" : "ok");
		fail |= bad;
	}
#ifdef HAVE_KIT_ENGINES
	fail |= blockTest();
#if KIT_ENGINES_API >= 2
	fail |= mapTest();
#endif
#endif
	for(int round = 0; round < NUM_ENGINES; round++)
	{
#ifdef HAVE_KIT_ENGINES
		kitEngines_setStock(kitEngines);	//like loading a stock kit
		kitEngines_apply();
#endif
		loadKit(0);
		for(uint8_t v = 0; v < 6; v++)
		{
			sendTarget(FRONT_CC_LFO_TARGET, v, 0);
			sendTarget(FRONT_CC_VELO_TARGET, v, 0);
		}
		for(uint8_t s = 0; s < NUM_VOICE_SLOTS; s++)
		{
			uint8_t engine = (s + round) % NUM_ENGINES;
#ifdef HAVE_ENGINE_MIDI
			if(!engineExists(engine) || engine == ENGINE_MIDI) engine = ENGINE_VA;	//(midi has no sound: midiVoiceTest)
#else
			if(!engineExists(engine)) engine = NUM_ENGINES - 1;
#endif
			switchEngine(s, engine);
#ifdef HAVE_ENGINE_SHARD
			//a short string: its tail would hide a silent track
			if(voiceSlots[s].engine == ENGINE_STRING)
				sendParam(slot_rolePar[s][1], 0);
#endif
		}
		sendParam(PAR_VELOD6_CLOSED, 40);
		sendParam(PAR_VELOD6_OPEN, 90);
		renderSound(400, &peak, &nan);

		printf("round %d:", round);
		int len[7];
		for(uint8_t track = 0; track < 7; track++)
		{
			voiceControl_noteOn(track, 60, 127);
			len[track] = renderSound(1500, &peak, &nan);
			printf("  %d %s %d/%d", track + 1, names[voiceSlots[track < 6 ? track : 5].engine], len[track], peak);
			if(len[track] == 0) fail = 1;
		}
		printf("\n");
#ifdef HAVE_KIT_ENGINES
		fail |= decayTest();
		fail |= roleTest(round);
#endif
	}
	if(nan) printf("NaN in a voice\n");
	fail |= nrpnFail;
	printf(fail || nan ? "ENGINE TEST FAILED\n" : "engine test passed\n");
	return fail || nan;
}
#endif

//---------------------------------------------------------------- reverb and master compressor
#if __has_include("Soundengine/DSPAudio/FX/TailReverb.h")
#include "Soundengine/DSPAudio/FX/TailReverb.h"
#endif
#if TAILREVERB_API >= 3 && defined(MIXER_USB_INPUT_OFF)	//older trees only render
#include "Soundengine/DSPAudio/MasterFx.h"
#include "Soundengine/DSPAudio/MasterComp.h"
#ifdef EQ_CENTER
#include "Soundengine/DSPAudio/MasterEq.h"
#endif
#include "Soundengine/FxBus.h"
#define HAVE_MASTER_FX 1
extern uint8_t usbStub_active;
extern int16_t usbStub_host[OUTPUT_DMA_SIZE * 4], usbStub_sent[OUTPUT_DMA_SIZE * 6];
extern int usbStub_numSent;
#define USB_LEVEL 30000	//the host plays this, on output 2

#if TAILREVERB_API >= 4
#define RVB_PROCESS(in, out, channels)	tailReverb_process(in, NULL, out, channels)
#else
#define RVB_PROCESS	tailReverb_process
#endif
static int mfxCheck(const char* what, int ok)
{
	printf("%-62s %s\n", what, ok ? "ok" : "FAILED");
	return !ok;
}
static void mfxDefaults(void)
{
	for(uint8_t i = 0; i < NUM_MASTER_FX; i++) masterFx_set(i, masterFx_defaults[i]);
}
//sum of squares of the reverb alone for a block; amp > 0: noise input
static double rvbBlock(float amp, uint8_t channels, int* peak)
{
	int32_t bus[OUTPUT_DMA_SIZE * 2], in[OUTPUT_DMA_SIZE * 2];
	double sum = 0;
	for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++)
		in[i] = amp > 0 && (channels == 2 || !(i & 1)) ? (int32_t)(amp * ((int)rnd(65535) - 32767)) : 0;
	memset(bus, 0, sizeof(bus));
	RVB_PROCESS(in, bus, channels);
	for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++)
	{
		const double w = bus[i] - in[i];
		sum += w * w;
		if(peak && fabs(w) > *peak) *peak = (int)fabs(w);
	}
	return sum;
}
static double rvbLevel(int blocks)	//dB
{
	double sum = 0;
	for(int b = 0; b < blocks; b++) sum += rvbBlock(0, 2, NULL);
	return 10 * log10(sum / blocks + 1e-9);
}
static int reverbTest(void)
{
	int fail = 0;
	const double blocksPerSecond = REAL_FS / OUTPUT_DMA_SIZE;
	mfxDefaults();
	fail |= mfxCheck("reverb off by default", !tailReverb_isActive());
	masterFx_set(MFX_RVB_SEND, 127);
	masterFx_set(MFX_RVB_DAMP, 0);
	tailReverb_isActive();
	const uint8_t knobs[] = { 40, 80, 110, 127 };
	for(unsigned k = 0; k < sizeof(knobs); k++)
	{
		masterFx_set(MFX_RVB_DECAY, knobs[k]);
		const double rt = masterFx_unit(MFX_RVB_DECAY, knobs[k]);
		for(int b = 0; b < 300; b++) rvbBlock(0.25f, 2, NULL);
		rvbLevel(100);
		//decay over a third of the decay time: 20 dB
		const int win = 60;
		const double a = rvbLevel(win);
		rvbLevel((int)(rt / 3 * blocksPerSecond) - win);
		const double measured = 20. / (a - rvbLevel(win)) * rt;
		printf("  decay knob %3d: %5.2f s, measured %5.2f s\n", knobs[k], rt, measured);
		//the interpolated lines add a little damping
		fail |= mfxCheck("  decay time", measured > rt * 0.6 && measured < rt * 1.2);
		rvbLevel((int)(rt * 2 * blocksPerSecond));
	}
	int peak = 0;
	double sum = 0;
	for(int b = 0; b < 60 * blocksPerSecond; b++) sum = rvbBlock(0.5f, 2, &peak);
	printf("  60 s full decay with loud noise: peak %d\n", peak);
	fail |= mfxCheck("reverb stays stable", isfinite(sum) && peak < 32768 * 8);
	masterFx_set(MFX_RVB_SEND, 0);
	masterFx_set(MFX_RVB_DECAY, 40);
	rvbBlock(0, 2, NULL);
	fail |= mfxCheck("tail goes on after send 0", tailReverb_isActive());
	int blocks = 0;
	while(tailReverb_isActive() && blocks < 100000) { rvbBlock(0, 2, NULL); blocks++; }
	printf("  stopped after %.1f s\n", blocks / blocksPerSecond);
	fail |= mfxCheck("reverb switches off after the tail", blocks < 100000);
	//asleep with the send up: silent input gives nothing, a sound wakes it up
	masterFx_set(MFX_RVB_SEND, 127);
	fail |= mfxCheck("sleeps without input", rvbLevel(50) < -80);
	rvbBlock(0.25f, 2, NULL);
	fail |= mfxCheck("a sound wakes it up", rvbLevel(100) > 20);
	for(int b = 0; b < 4000; b++) rvbBlock(0, 2, NULL);
	fail |= mfxCheck("sleeps again after the tail", rvbLevel(50) < -80);
	int32_t mono[OUTPUT_DMA_SIZE * 2], monoOut[OUTPUT_DMA_SIZE * 2];
	int right = 0, left = 0;
	for(int b = 0; b < 200; b++)
	{
		memset(mono, 0, sizeof(mono));
		memset(monoOut, 0, sizeof(monoOut));
		if(b < 10) for(int i = 0; i < OUTPUT_DMA_SIZE; i++) mono[2 * i] = (int)rnd(20000) - 10000;
		RVB_PROCESS(mono, monoOut, 1);
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++) { right |= monoOut[2 * i + 1]; if(b >= 10) left |= monoOut[2 * i]; }
	}
	fail |= mfxCheck("mono: only the left samples", left && !right);
	return fail;
}
//level of a voice through delay + reverb on output 1, by send
static long long fxTail(uint8_t send, uint8_t routing)
{
	int16_t o[OUTPUT_DMA_SIZE * 2], o2[OUTPUT_DMA_SIZE * 2];
	int peak, nan = 0;
	mfxDefaults();
	masterFx_set(MFX_RVB_SEND, send);
	loadKit(0);
	sendParam(PAR_AUDIO_OUT2, MIXER_ROUTING_FX_BUS);
	sendParam(PAR_FX_TYPE, FX_DELAY);
	sendParam(PAR_FX_ROUTING, routing);
	sendParam(PAR_FX_DRY_WET, 50);
	sendParam(PAR_FX_P1, 30); sendParam(PAR_FX_P2, 30); sendParam(PAR_FX_P3, 127); sendParam(PAR_FX_P4, 0);
	renderSound(3000, &peak, &nan);
	voiceControl_noteOn(1, 60, 127);
	long long sum = 0;
	for(int b = 0; b < 2000; b++)
	{
		mixer_calcNextSampleBlock(o, o2);
		if(b > 1200) for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++) sum += abs(o[i]) + abs(o2[i]);
	}
	return sum;
}
//voice 1 and a long note of voice 2: output 1 and the smallest gain of the USB input
static void duckRun(uint8_t level, uint8_t routing1, int16_t* out, float* minGain, int withOther)
{
	int16_t o[OUTPUT_DMA_SIZE * 2];
	int peak, nan = 0;
	rngState = 99; hwRngState = 77;
	mfxDefaults();
	loadKit(0);
	for(uint8_t v = 0; v < 6; v++) { sendTarget(FRONT_CC_LFO_TARGET, v, 0); sendTarget(FRONT_CC_VELO_TARGET, v, 0); }
	renderSound(4000, &peak, &nan);
	sendParam(PAR_AUDIO_OUT1, routing1);
	sendParam(PAR_AUDIO_OUT2, MIXER_ROUTING_DAC1_R);
	sendParam(PAR_VELOD2, 120);
	masterFx_set(MFX_DUCK_LEVEL, level);
	usbStub_active = 1;
	mixer_usbInput[0] = 1;
	for(int i = 0; i < OUTPUT_DMA_SIZE * 4; i++) usbStub_host[i] = i % 4 < 2 ? USB_LEVEL : 0;
	if(withOther) voiceControl_noteOn(1, 60, 127);
	voiceControl_noteOn(0, 60, 127);
	*minGain = 1.f;
	for(int b = 0; b < 200; b++)
	{
		mixer_calcNextSampleBlock(o, out + b * OUTPUT_DMA_SIZE * 2);	//output 1
		for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++) if(o[i] < *minGain * USB_LEVEL) *minGain = o[i] / (float)USB_LEVEL;
	}
	usbStub_active = mixer_usbInput[0] = 0;
}
static int masterCompTest(void)
{
	static int16_t a[200 * OUTPUT_DMA_SIZE * 2], b[200 * OUTPUT_DMA_SIZE * 2];
	int fail = 0;
	float gain;
	duckRun(0, MIXER_ROUTING_DAC1_L, a, &gain, 1);
	fail |= mfxCheck("compressor off by default: USB input at unity gain", gain == 1.f);
	duckRun(101, MIXER_ROUTING_DAC1_L, b, &gain, 1);
	const float want = powf(10.f, -masterFx_unit(MFX_DUCK_LEVEL, 101) / 20.f);
	printf("  ducking level %.1f dB: USB input down to %.1f dB\n", -masterFx_unit(MFX_DUCK_LEVEL, 101), 20 * log10f(gain));
	fail |= mfxCheck("USB input ducked by the ducking level", fabsf(gain / want - 1.f) < 0.05f);
	int sameL = 1; double sa = 0, sb = 0;
	for(int i = 0; i < 200 * OUTPUT_DMA_SIZE; i++)
	{
		if(a[2 * i] != b[2 * i]) sameL = 0;
		if(i > 30 * OUTPUT_DMA_SIZE && i < 40 * OUTPUT_DMA_SIZE) { sa += abs(a[2 * i + 1]); sb += abs(b[2 * i + 1]); }
	}
	printf("  other voice: %.1f dB\n", 20 * log10(sb / sa));
	fail |= mfxCheck("other voice ducked", sa > 0 && sb < sa * 0.1);
	fail |= mfxCheck("voice 1 on an output keeps its level (bit-identical)", sameL);
	duckRun(101, MIXER_ROUTING_OFF, b, &gain, 1);
	fail |= mfxCheck("voice 1 with out off still ducks", fabsf(gain / want - 1.f) < 0.05f);
	duckRun(101, MIXER_ROUTING_FX_BUS, b, &gain, 1);
	fail |= mfxCheck("voice 1 on the FX bus still ducks", fabsf(gain / want - 1.f) < 0.05f);
	int peak, nan = 0;
	usbStub_active = mixer_usbInput[0] = 1;
	renderSound(4000, &peak, &nan);
	fail |= mfxCheck("gain recovers", engOut[126] > 0.999f * USB_LEVEL);
	usbStub_active = mixer_usbInput[0] = 0;
	return fail;
}
//level of voice 1 (kick) and another voice (other, 0 = none) on both outputs, by ducking level
static long long routeLevel(uint8_t level, uint8_t routing1, uint8_t other, uint8_t routing, int kick)
{
	int16_t o[OUTPUT_DMA_SIZE * 2], o2[OUTPUT_DMA_SIZE * 2];
	int peak, nan = 0;
	rngState = 99; hwRngState = 77;
	mfxDefaults();
	loadKit(0);
	for(uint8_t v = 0; v < 6; v++) { sendTarget(FRONT_CC_LFO_TARGET, v, 0); sendTarget(FRONT_CC_VELO_TARGET, v, 0); }
	sendParam(PAR_FX_TYPE, FX_OFF);
	sendParam(PAR_FX_ROUTING, MIXER_ROUTING_DAC1_STEREO);
	renderSound(4000, &peak, &nan);
	sendParam(PAR_AUDIO_OUT1, routing1);
	sendParam((uint16_t)(PAR_AUDIO_OUT1 + other), routing);
	masterFx_set(MFX_DUCK_LEVEL, level);
	if(other) voiceControl_noteOn(other, 60, 127);
	if(kick) voiceControl_noteOn(0, 60, 127);
	long long sum = 0;
	for(int b = 0; b < 25; b++)
	{
		mixer_calcNextSampleBlock(o, o2);
		if(b >= 8) for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++) sum += abs(o[i]) + abs(o2[i]);
	}
	return sum;
}
static int routeTest(void)
{
	const uint8_t r[] = { MIXER_ROUTING_DAC1_STEREO, MIXER_ROUTING_DAC2_STEREO, MIXER_ROUTING_FX_BUS };
	const char* n[] = { "St1", "St2", "FX" };
	int fail = 0;
	for(int k = 0; k < 3; k++)
	{
		const long long kick0 = routeLevel(0, r[k], 0, r[k], 1), kick1 = routeLevel(110, r[k], 0, r[k], 1);
		printf("  voice 1 on %-3s: itself %.1f dB, voices 2-6 on St1, St2 and FX\n", n[k], 20 * log10((double)kick1 / kick0));
		fail |= mfxCheck("  voice 1 keeps its level", llabs(kick1 - kick0) <= kick0 / 100);
		for(int v = 1; v < 6; v++) for(int i = 0; i < 3; i++)
		{
			const long long a = routeLevel(0, r[k], v, r[i], 0), all = routeLevel(110, r[k], v, r[i], 1);
			//upper bound: what is left besides voice 1
			if(a < 50000 || all - kick1 > a / 10)
			{
				printf("    voice %d on %-3s: alone %lld, ducked %lld\n", v + 1, n[i], a, all - kick1);
				fail |= mfxCheck("    other voice ducked", 0);
			}
		}
	}
	return fail;
}
static int kitBlockTest(void)
{
	int fail = 0;
	uint8_t engines[NUM_VOICE_SLOTS], params[END_OF_SOUND_PARAMETERS] = { 0 }, block[64], out[NUM_MASTER_FX];
	const uint8_t fx[NUM_MASTER_FX] = { 1, 2, 3, 4, 5, 127, 7, 127, 100
#ifdef HAVE_SCALE
			, 9, 1, 0, 1, 0, 0, 1, 0
#endif
#if TAILREVERB_API >= 4
			, 10, 20, 30, 40, 50, 60, 127, 0, 1, 2, 3, 4
#endif
#ifdef EQ_CENTER
			, 5, 60, 70, 80, 90
#endif
#ifdef CLAUDIA_PITCH_CENTER
			, 12, 30, 90, 1
#endif
	};
	kitEngines_setStock(engines);
	for(uint8_t i = 0; i < 6; i++) params[PAR_VOICE_LFO1 + i] = LFO_VOICE_PERF, params[PAR_TARGET_LFO1 + i] = MOD_TARGET_PERF_START;
	const uint8_t size = kitEngines_encodeKit(engines, params, fx, block);
	kitEngines_decodeMasterFx(block, size, out);
	fail |= mfxCheck("kit block: values restored", size <= sizeof(block) && !memcmp(out, fx, sizeof(out)));
	//blocks of older versions and stock kits
	kitEngines_decodeMasterFx(block, 0, out);
	fail |= mfxCheck("stock kit: both off", !memcmp(out, masterFx_defaults, sizeof(out)));
#ifdef HAVE_SCALE
	//0.3: 9 values, without the scale
	block[4] = KIT_PERF_BLOCK_SIZE + 9 - 5;
	kitEngines_decodeMasterFx(block, KIT_PERF_BLOCK_SIZE + 9, out);
	fail |= mfxCheck("kit of 0.3: reverb and compressor, all voices free", !memcmp(out, fx, 9)
			&& !memcmp(&out[9], &masterFx_defaults[9], NUM_MASTER_FX - 9));
	block[4] = size - 5;
	block[KIT_PERF_BLOCK_SIZE + MFX_SCALE_ROOT] = 12;
	block[KIT_PERF_BLOCK_SIZE + MFX_SCALE_TYPE] = NUM_SCALES;
	kitEngines_decodeMasterFx(block, size, out);
	fail |= mfxCheck("invalid scale: default", out[MFX_SCALE_ROOT] == 0 && out[MFX_SCALE_TYPE] == masterFx_defaults[MFX_SCALE_TYPE]
			&& out[MFX_QUANT1 + 1] == 1);
#endif
	//ratio and dry/wet of older kits: a ducking level as deep
	const struct { uint8_t duck, thresh, amount, mix; float dB; } rm[] = {
		{ 101, 42, 127, 100, 24.14f },		//the defaults: unchanged
		{ 101, 42, 127, 50, 5.49f }, { 127, 0, 127, 50, 5.99f }, { 127, 42, 127, 0, 0.f },
		{ 101, 42, 95, 100, 24.14f },		//4:1 doesn't limit it
		{ 127, 42, 64, 100, 20.24f }, { 127, 42, 0, 100, 0.f }, { 0, 42, 64, 50, 0.f } };
	for(unsigned i = 0; i < sizeof(rm) / sizeof(rm[0]); i++)
	{
		uint8_t old[NUM_MASTER_FX];
		memcpy(old, fx, sizeof(old));
		old[MFX_DUCK_LEVEL] = rm[i].duck; old[MFX_COMP_THRESH] = rm[i].thresh; old[MFX_COMP_AMOUNT] = rm[i].amount; old[MFX_COMP_MIX] = rm[i].mix;
		uint8_t b[64];
		const uint8_t n = kitEngines_encodeKit(engines, params, old, b);
		kitEngines_decodeMasterFx(b, n, out);
		const float dB = masterFx_unit(MFX_DUCK_LEVEL, out[MFX_DUCK_LEVEL]);
		printf("  duc %d thr %d amt %d d/w %d -> duc %d (%.1f dB)\n", rm[i].duck, rm[i].thresh, rm[i].amount, rm[i].mix, out[MFX_DUCK_LEVEL], dB);
		old[MFX_DUCK_LEVEL] = out[MFX_DUCK_LEVEL]; old[MFX_COMP_AMOUNT] = 127; old[MFX_COMP_MIX] = 100;
		fail |= mfxCheck("  as deep, everything else unchanged", fabsf(dB - rm[i].dB) < 0.3f && !memcmp(out, old, sizeof(out))
				&& (i || out[MFX_DUCK_LEVEL] == rm[0].duck));
	}
	//first version: 8 values with other curves (ducking level 10 = 3.8 dB, release 3 = 11.3 ms, 70 = 186 ms)
	const uint8_t v1[2][2] = { { 10, 3 }, { 127, 70 } };
	for(int i = 0; i < 2; i++)
	{
		block[4] = KIT_MASTER_FX_V1_SIZE - 5;
		block[KIT_PERF_BLOCK_SIZE + MFX_DUCK_LEVEL] = v1[i][0];
		block[KIT_PERF_BLOCK_SIZE + MFX_COMP_RELEASE] = v1[i][1];
		kitEngines_decodeMasterFx(block, KIT_MASTER_FX_V1_SIZE, out);
		const float duck = masterFx_unit(MFX_DUCK_LEVEL, out[MFX_DUCK_LEVEL]), rel = masterFx_unit(MFX_COMP_RELEASE, out[MFX_COMP_RELEASE]);
		printf("  first version: level %d release %d -> %d (%.1f dB), %d (%.1f ms)\n", v1[i][0], v1[i][1], out[MFX_DUCK_LEVEL], duck, out[MFX_COMP_RELEASE], rel);
		fail |= mfxCheck("  same settings, dry/wet 100", fabsf(duck - v1[i][0] / 127.f * 48.f) < 0.3f
				&& fabsf(rel / (10.f * powf(200.f, v1[i][1] / 127.f)) - 1.f) < 0.04f && out[MFX_COMP_MIX] == 100 && out[0] == 1);
	}
	block[4] = 2 * NUM_VOICE_SLOTS;
	kitEngines_decodeMasterFx(block, KIT_PERF_BLOCK_SIZE, out);
	uint8_t p2[END_OF_SOUND_PARAMETERS] = { 0 };
	kitEngines_decodeKit(block, KIT_PERF_BLOCK_SIZE, engines, p2);
	fail |= mfxCheck("kit of 1.5: both off, Perf LFO targets restored", !memcmp(out, masterFx_defaults, sizeof(out))
			&& p2[PAR_VOICE_LFO1] == LFO_VOICE_PERF && p2[PAR_TARGET_LFO1] == MOD_TARGET_PERF_START);
	return fail;
}
#if TAILREVERB_API >= 4
#include <sys/wait.h>
#include <unistd.h>
//The sends. A hit of voice v (and voice 1 as well if kick) with short delay and reverb: both outputs
#define SEND_BLOCKS		500
typedef struct { uint8_t type, out1, out, fx, rvb, fxToRvb, duck, volume; int kick, other; } SendRun;
#define SEND_BYTES		(SEND_BLOCKS * OUTPUT_DMA_SIZE * 4 * sizeof(int16_t))
static void sendRenderTo(int16_t* buf, const SendRun* r, uint8_t v)
{
	int peak, nan = 0;
	mfxDefaults();
	loadKit(0);
	for(uint8_t i = 0; i < 6; i++) { sendTarget(FRONT_CC_LFO_TARGET, i, 0); sendTarget(FRONT_CC_VELO_TARGET, i, 0); }
	sendParam(PAR_FX_TYPE, r->type);
	sendParam(PAR_FX_DELAY_TYPE, 0);
	sendParam(PAR_FX_ROUTING, MIXER_ROUTING_DAC2_STEREO);
	sendParam(PAR_FX_P1, 30); sendParam(PAR_FX_P2, 30); sendParam(PAR_FX_P3, 127); sendParam(PAR_FX_P4, 0);
	masterFx_set(MFX_RVB_DECAY, 0);
	renderSound(300, &peak, &nan);
	sendParam(PAR_AUDIO_OUT1, r->out1);
	sendParam((uint16_t)(PAR_AUDIO_OUT1 + v), r->out);
	sendParam(PAR_VOL1, 60);
	sendParam((uint16_t)(PAR_VOL1 + v), r->volume);
	masterFx_set((uint8_t)(MFX_SEND_FX1 + v), r->fx);
	masterFx_set((uint8_t)(MFX_SEND_RVB1 + v), r->rvb);
	masterFx_set(MFX_RVB_SEND, r->fxToRvb);
	masterFx_set(MFX_DUCK_LEVEL, r->duck);
	masterFx_set(MFX_COMP_ATTACK, 0);		//otherwise the start of a hit gets through
	//past the ramps
	for(int b = 0; b < 4; b++) mixer_calcNextSampleBlock(engOut, engOut2);
	if(r->kick) voiceControl_noteOn(0, 60, 127);
	for(int b = 0; b < SEND_BLOCKS; b++)
	{
		//a little later than voice 1: the compressor has closed
		if(b == 4 && r->other) voiceControl_noteOn(v, 60, 127);
		mixer_calcNextSampleBlock(engOut, engOut2);
		memcpy(buf + b * OUTPUT_DMA_SIZE * 4, engOut2, sizeof(engOut2));						//output 1
		memcpy(buf + b * OUTPUT_DMA_SIZE * 4 + OUTPUT_DMA_SIZE * 2, engOut, sizeof(engOut));	//output 2: the effects
	}
}
//in a process of its own: noise, oscillators and the reverb's modulation run on all the time, so only
//runs from the same state can be compared
static int16_t* sendRender(const SendRun* r, uint8_t v)
{
	int16_t* const buf = mmap(NULL, SEND_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	fflush(stdout);
	const pid_t pid = fork();
	if(pid == 0)
	{
		sendRenderTo(buf, r, v);
		_exit(0);
	}
	int status = 1;
	if(buf == MAP_FAILED || pid < 0 || waitpid(pid, &status, 0) != pid || status != 0)
	{
		printf("render process failed\n");
		exit(1);
	}
	return buf;
}
static void sendFree(int16_t* buf)
{
	munmap(buf, SEND_BYTES);
}
//of output o (1, 2, 0 = both): largest difference of two runs (b NULL: level) from block "from" on
static int sendDiff(const int16_t* a, const int16_t* b, int o, int from)
{
	int max = 0;
	for(int i = from * OUTPUT_DMA_SIZE * 4; i < SEND_BLOCKS * OUTPUT_DMA_SIZE * 4; i++)
	{
		if(o && (i / (OUTPUT_DMA_SIZE * 2)) % 2 != o - 1) continue;
		const int d = abs(a[i] - (b ? b[i] : 0));
		if(d > max) max = d;
	}
	return max;
}
static double sendEnergy(const int16_t* a, const int16_t* minus, int o)
{
	double sum = 0;
	for(int i = 0; i < SEND_BLOCKS * OUTPUT_DMA_SIZE * 4; i++)
	{
		if((i / (OUTPUT_DMA_SIZE * 2)) % 2 != o - 1) continue;
		const double x = a[i] - (minus ? minus[i] : 0);
		sum += x * x;
	}
	return sum;
}
static int sendTest(void)
{
	int fail = 0;
	const SendRun base = { .type = FX_DELAY, .out = MIXER_ROUTING_DAC1_STEREO, .volume = 60, .other = 1 };
	for(uint8_t v = 0; v < 6; v++)
	{
		char what[80];
		SendRun r = base;
		int16_t* const dry = sendRender(&r, v);
		int ok = sendDiff(dry, NULL, 1, 0) > 300 && sendDiff(dry, NULL, 2, 0) == 0;
		snprintf(what, sizeof(what), "voice %d: sends 0, effects silent", v + 1);
		fail |= mfxCheck(what, ok);

		r.fx = 127;
		int16_t* const fx = sendRender(&r, v);
		r.fx = 0; r.out = MIXER_ROUTING_FX_BUS;
		int16_t* const wet = sendRender(&r, v);
		snprintf(what, sizeof(what), "  send FX 127 = like out FX, dry signal unchanged");
		fail |= mfxCheck(what, sendDiff(fx, wet, 2, 0) <= 2 && sendDiff(fx, NULL, 2, 0) > 300 && sendDiff(fx, dry, 1, 0) == 0
				&& sendDiff(wet, NULL, 1, 0) == 0);
		r = base; r.rvb = 127;
		int16_t* const rvb = sendRender(&r, v);
		r.fxToRvb = 127;
		int16_t* const rvb2 = sendRender(&r, v);
		//the delay repeats the hit after about 50 blocks: nothing of it with the reverb send alone
		snprintf(what, sizeof(what), "  send reverb 127: reverb without delay");
		fail |= mfxCheck(what, sendDiff(rvb, NULL, 2, 0) > 30 && sendDiff(rvb, dry, 1, 0) == 0 && sendDiff(rvb, rvb2, 0, 0) == 0);
		r = base; r.fx = 127; r.rvb = 127;
		int16_t* const both = sendRender(&r, v);
		int max = 0;
		for(int i = 0; i < SEND_BLOCKS * OUTPUT_DMA_SIZE * 4; i++)
		{
			const int d = abs(both[i] - (fx[i] + rvb[i] - dry[i]));
			if(d > max) max = d;
		}
		snprintf(what, sizeof(what), "  both sends: the sum of both effects");
		fail |= mfxCheck(what, max <= 3);
		r = base; r.type = FX_OFF; r.fx = 127;
		int16_t* const off = sendRender(&r, v);
		snprintf(what, sizeof(what), "  effect off: send FX without function");
		fail |= mfxCheck(what, sendDiff(off, dry, 0, 0) == 0);
		r = base; r.fx = 90;
		int16_t* const half = sendRender(&r, v);
		const double dB = 10 * log10(sendEnergy(half, NULL, 2) / sendEnergy(fx, NULL, 2));
		snprintf(what, sizeof(what), "  send FX 90: %.2f dB", dB);
		fail |= mfxCheck(what, fabs(dB - 20 * log10(masterFx_sendGain(90))) < 0.1);
		sendFree(dry); sendFree(fx); sendFree(wet); sendFree(rvb); sendFree(rvb2); sendFree(both); sendFree(off); sendFree(half);
	}
	//the compressor is the last stage: voice 1 ducks what the others send to the effects as well
	const uint8_t out1[] = { MIXER_ROUTING_DAC1_STEREO, MIXER_ROUTING_FX_BUS };
	for(int k = 0; k < 2; k++) for(uint8_t v = 1; v < 6; v++) for(int s = 0; s < 2; s++)
	{
		char what[80];
		SendRun r = base;
		r.out1 = out1[k];
		if(s) r.rvb = 127; else r.fx = 127;
		int16_t* const alone = sendRender(&r, v);
		r.duck = 127; r.kick = 1;
		int16_t* const all = sendRender(&r, v);
		r.other = 0;
		int16_t* const kick = sendRender(&r, v);
		//while voice 1 is loud: the first 60 blocks
		double a = 0, d = 0;
		for(int i = 6 * OUTPUT_DMA_SIZE * 4; i < 60 * OUTPUT_DMA_SIZE * 4; i++)
		{
			a += (double)alone[i] * alone[i];
			d += (double)(all[i] - kick[i]) * (all[i] - kick[i]);
		}
		snprintf(what, sizeof(what), "voice 1 on %s ducks voice %d, send %s: %.1f dB", k ? "FX" : "St1", v + 1, s ? "reverb" : "FX", 10 * log10((d + 1) / a));
		fail |= mfxCheck(what, d < a * 0.01);
		sendFree(alone); sendFree(all); sendFree(kick);
	}
	//voice 1 and its own sends
	SendRun r = base; r.other = 0; r.kick = 1; r.out1 = r.out = MIXER_ROUTING_DAC1_STEREO; r.rvb = 127; r.fx = 127;
	int16_t* const open = sendRender(&r, 0);
	r.duck = 127;
	int16_t* const ducked = sendRender(&r, 0);
	fail |= mfxCheck("voice 1 keeps its dry level with its sends up", sendDiff(open, ducked, 1, 0) == 0);
	sendFree(open); sendFree(ducked);
	return fail;
}
//kits from before the sends: voices on the FX bus with a dry/wet
static int dryWetTest(void)
{
	int fail = 0;
	uint8_t engines[NUM_VOICE_SLOTS], block[64], fx[NUM_MASTER_FX], params[END_OF_SOUND_PARAMETERS], old[END_OF_SOUND_PARAMETERS];
	kitEngines_setStock(engines);
	memset(params, 0, sizeof(params));
	memcpy(fx, masterFx_defaults, sizeof(fx));
	fx[MFX_RVB_SEND] = 50;
	for(uint8_t i = 0; i < 6; i++) { params[PAR_VOL1 + i] = 100; params[PAR_AUDIO_OUT1 + i] = i < 3 ? MIXER_ROUTING_FX_BUS : MIXER_ROUTING_DAC2_STEREO; }
	params[PAR_FX_TYPE] = FX_DELAY;
	params[PAR_FX_ROUTING] = MIXER_ROUTING_FX_BUS + 2;	//U12 in the FX bus' list
	params[PAR_FX_DRY_WET] = 22;
	memcpy(old, params, sizeof(old));
	const uint8_t size = kitEngines_encodeKit(engines, params, fx, block);
	uint8_t p[END_OF_SOUND_PARAMETERS], m[NUM_MASTER_FX];
	memcpy(p, params, sizeof(p)); memcpy(m, fx, sizeof(m));
	kitEngines_convertDryWet(block, size, p, m);
	fail |= mfxCheck("kit of this version: unchanged", !memcmp(p, params, sizeof(p)) && !memcmp(m, fx, sizeof(m)));
	const uint8_t sizes[] = { 0, KIT_PERF_BLOCK_SIZE, KIT_MASTER_FX_V1_SIZE, KIT_NO_SENDS_SIZE };
	for(unsigned i = 0; i < sizeof(sizes); i++)
	{
		memcpy(p, params, sizeof(p)); memcpy(m, fx, sizeof(m));
		block[4] = sizes[i] ? sizes[i] - 5 : 0;
		kitEngines_convertDryWet(block, sizes[i], p, m);
		int ok = p[PAR_FX_DRY_WET] == 100;
		for(uint8_t v = 0; v < 6; v++)
		{
			ok &= v < 3 ? p[PAR_AUDIO_OUT1 + v] == MIXER_ROUTING_OLD_USB_STEREO && p[PAR_VOL1 + v] == 78 && m[MFX_SEND_FX1 + v] == 67 && m[MFX_SEND_RVB1 + v] == 50
					: p[PAR_AUDIO_OUT1 + v] == MIXER_ROUTING_DAC2_STEREO && p[PAR_VOL1 + v] == 100 && m[MFX_SEND_FX1 + v] == 0 && m[MFX_SEND_RVB1 + v] == 0;
		}
		char what[80];
		snprintf(what, sizeof(what), "older kit, block of %d bytes: d/w 22 %% becomes sends", sizes[i]);
		fail |= mfxCheck(what, ok);
	}
	const struct { uint8_t type, wet, out, vol, fx, rvb; } c[] = {
		{ FX_DELAY, 0, MIXER_ROUTING_OLD_USB_STEREO, 100, 0, 50 }, { FX_DELAY, 50, MIXER_ROUTING_OLD_USB_STEREO, 50, 127, 50 },
		{ FX_RING, 60, MIXER_ROUTING_OLD_USB_STEREO, 60, 127, 50 }, { FX_DISTORTION, 100, MIXER_ROUTING_FX_BUS, 100, 0, 0 },
		{ FX_OFF, 22, MIXER_ROUTING_FX_BUS, 100, 0, 0 } };
	for(unsigned i = 0; i < sizeof(c) / sizeof(c[0]); i++)
	{
		memcpy(p, params, sizeof(p)); memcpy(m, fx, sizeof(m));
		p[PAR_FX_TYPE] = c[i].type; p[PAR_FX_DRY_WET] = c[i].wet;
		kitEngines_convertDryWet(block, 0, p, m);
		char what[80];
		snprintf(what, sizeof(what), "  effect %d, d/w %d %%: out %d vol %d fx %d rev %d", c[i].type, c[i].wet, p[PAR_AUDIO_OUT1], p[PAR_VOL1], m[MFX_SEND_FX1], m[MFX_SEND_RVB1]);
		fail |= mfxCheck(what, p[PAR_AUDIO_OUT1] == c[i].out && p[PAR_VOL1] == c[i].vol && m[MFX_SEND_FX1] == c[i].fx && m[MFX_SEND_RVB1] == c[i].rvb);
	}
	return fail;
}
//USB audio: the mix and the effect loop
static void usbKit(uint8_t type)
{
	int peak, nan = 0;
	mfxDefaults();
	kitEngines_setStock(kitEngines);
	kitEngines_apply();
	loadKit(0);
	for(uint8_t v = 0; v < 6; v++)
	{
		sendTarget(FRONT_CC_LFO_TARGET, v, 0), sendTarget(FRONT_CC_VELO_TARGET, v, 0);
		sendParam(PAR_AUDIO_OUT1 + v, MIXER_ROUTING_DAC1_STEREO);
		masterFx_set(MFX_SEND_FX1 + v, 0), masterFx_set(MFX_SEND_RVB1 + v, 0);
	}
	masterFx_set(MFX_RVB_SEND, 0);
	sendParam(PAR_FX_ROUTING, MIXER_ROUTING_DAC2_STEREO);
	sendParam(PAR_FX_TYPE, type);
	mixer_usbInput[0] = mixer_usbInput[1] = MIXER_USB_INPUT_OFF;
	usbStub_active = 1;
	for(int i = 0; i < OUTPUT_DMA_SIZE; i++) usbStub_host[4 * i] = 1000, usbStub_host[4 * i + 1] = -700, usbStub_host[4 * i + 2] = 3000, usbStub_host[4 * i + 3] = -2000;
	renderSound(4000, &peak, &nan);
}
static int usbTest(void)
{
	int fail = 0;
	char what[80];
	//every voice on its own channel, whatever its output is, before pan and ducking
	for(uint8_t v = 0; v < 6; v++)
	{
		static int16_t first[100 * OUTPUT_DMA_SIZE];
		int same = 1, dry = 0, loud = 0, num = 0;
		for(int run = 0; run < 2; run++)
		{
			rngState = 99; hwRngState = 77;
			usbKit(FX_DELAY);
			masterFx_set(MFX_DUCK_LEVEL, run ? 0 : 127);
			sendParam(PAR_AUDIO_OUT1 + v, run ? MIXER_ROUTING_OFF : MIXER_ROUTING_DAC1_L);
			sendParam(PAR_PAN1 + v, run ? 0 : 63);
			mixer_calcNextSampleBlock(engOut, engOut2);
			voiceControl_noteOn(v, 60, 127);
			num = usbStub_numSent;
			for(int b = 0; b < 100; b++)
			{
				mixer_calcNextSampleBlock(engOut, engOut2);
				for(int i = 0; i < OUTPUT_DMA_SIZE; i++)
				{
					const int x = usbStub_sent[6 * i + v];
					if(!run) first[b * OUTPUT_DMA_SIZE + i] = x;
					else if(v < 3 && x != first[b * OUTPUT_DMA_SIZE + i]) same = 0;	//(the others play noise)
					if(abs(x) > loud) loud = abs(x);
					if(run && (abs(engOut2[2 * i]) > 1 || abs(engOut2[2 * i + 1]) > 1)) dry = 1;	//(1: the faded sound of the voice before)
					for(uint8_t o = 0; o < 6; o++) if(o != v && abs(usbStub_sent[6 * i + o]) > 2) same = 0;
					//on L1 the output is the voice
					if(!run && abs(engOut2[2 * i] - x) > 2) same = 0;
				}
			}
			num = usbStub_numSent - num;
		}
		snprintf(what, sizeof(what), "USB channel %d: voice %d (peak %d), also with out off", v + 1, v + 1, loud);
		fail |= mfxCheck(what, same && !dry && loud > 300 && num == 100 * OUTPUT_DMA_SIZE);
	}

	//what comes back: 1+2 and 3+4 on St1, St2 or off, independently
	int same = 1;
	usbKit(FX_DELAY);
	for(uint8_t a = 0; a < 3; a++) for(uint8_t b = 0; b < 3; b++)
	{
		mixer_usbInput[0] = a; mixer_usbInput[1] = b;
		for(int k = 0; k < 3; k++) mixer_calcNextSampleBlock(engOut, engOut2);
		for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++)
		{
			const int synth = i % 2 ? -700 : 1000, fx = i % 2 ? -2000 : 3000;
			same &= engOut2[i] == (a == 0 ? synth : 0) + (b == 0 ? fx : 0) && engOut[i] == (a == 1 ? synth : 0) + (b == 1 ? fx : 0);
		}
		for(int i = 0; i < OUTPUT_DMA_SIZE * 6; i++) same &= abs(usbStub_sent[i]) <= 1;
	}
	fail |= mfxCheck("USB 1+2 and 3+4 on St1, St2, off; never sent back", same);

	//cables: only output 2, only one
	mixer_usbInput[0] = MIXER_USB_INPUT_OFF; mixer_usbInput[1] = 0;
	setJackSwitches(4 | 8);
	mixer_calcNextSampleBlock(engOut, engOut2);
	same = engOut[126] == 3000 && engOut[127] == -2000 && !engOut2[126];
	setJackSwitches(1);
	mixer_calcNextSampleBlock(engOut, engOut2);
	same &= engOut2[126] == 500 && !engOut2[127] && !engOut[126];
	setJackSwitches(0xf);
	fail |= mfxCheck("  only cables in output 2; one cable: both sides", same);

	//3+4 into the reverb, also when they play nowhere
	for(uint8_t send = 0; send < 2; send++)
	{
		usbKit(FX_DELAY);
		masterFx_set(MFX_RVB_USB, send ? 127 : 0);
		int most[2] = { 0, 0 };
		for(int b = 0; b < 600; b++)
		{
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++) usbStub_host[4 * i + 2] = b < 100 ? (int)rnd(8000) - 4000 : 0, usbStub_host[4 * i + 3] = 0;
			mixer_calcNextSampleBlock(engOut, engOut2);
			for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++) if(abs(engOut[i]) > most[b > 200]) most[b > 200] = abs(engOut[i]);
			for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++) if(abs(engOut2[i]) > 1) most[1] = -100000;
		}
		snprintf(what, sizeof(what), "  usb %d: reverb of 3+4 on the FX output, tail %d", send ? 127 : 0, most[1]);
		fail |= mfxCheck(what, send ? most[1] > 30 : !most[0] && !most[1]);
	}
	masterFx_set(MFX_RVB_USB, 0);

	//ducked by voice 1, also when that plays only in the effect
	for(uint8_t out = 0; out < 2; out++)
	{
		usbKit(FX_DELAY);
		mixer_usbInput[1] = 1;
		sendParam(PAR_AUDIO_OUT1, out ? MIXER_ROUTING_FX_BUS : MIXER_ROUTING_DAC1_STEREO);
		sendParam(PAR_FX_ROUTING, MIXER_ROUTING_DAC1_STEREO);
		masterFx_set(MFX_DUCK_LEVEL, 101);
		sendParam(PAR_VELOD1, 120);
		voiceControl_noteOn(0, 60, 127);
		int least = 3000;
		for(int b = 0; b < 100; b++) { mixer_calcNextSampleBlock(engOut, engOut2); if(engOut[126] < least) least = engOut[126]; }
		fail |= mfxCheck(out ? "  3+4 ducked by voice 1 on the FX bus" : "  3+4 ducked by voice 1", least < 1500);
	}
	usbKit(FX_DELAY);
	mixer_usbInput[0] = mixer_usbInput[1] = 0;
	usbStub_active = 0;
	mixer_calcNextSampleBlock(engOut, engOut2);
	int any = 0;
	for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++) any |= engOut[i] | engOut2[i];
	fail |= mfxCheck("  silent without a host", !any);

	//numbers out of range (modulation) reach no output, as before
	usbKit(FX_DELAY);
	mixer_audioRouting[1] = 32;
	voiceControl_noteOn(1, 60, 127);
	any = 0;
	for(int b = 0; b < 50; b++)
	{
		mixer_calcNextSampleBlock(engOut, engOut2);
		for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++) if(abs(engOut2[i]) > 1 || abs(engOut[i]) > 1) any = 1;
	}
	fail |= mfxCheck("  output 32: silent", !any);

	//the USB outputs of older kits
	uint8_t p[END_OF_SOUND_PARAMETERS];
	int ok = 1;
	for(uint8_t out = 0; out <= MIXER_ROUTING_OFF; out++)
	{
		static const uint8_t want[MIXER_ROUTING_OFF + 1] = { 0, 1, 2, 3, 4, 5, 6, 2, 3, 0, MIXER_ROUTING_OFF };
		static const uint8_t wantFx[MIXER_ROUTING_OFF + 1] = { 0, 1, 2, 3, 4, 5, 2, 3, 0, 9, 10 };
		memset(p, out, sizeof(p));
		kitEngines_convertUsbOutputs(p);
		for(int i = 0; i < END_OF_SOUND_PARAMETERS; i++)
			ok &= p[i] == (i >= PAR_AUDIO_OUT1 && i < PAR_AUDIO_OUT1 + 6 ? want[out] : i == PAR_FX_ROUTING ? wantFx[out] : out);
	}
	fail |= mfxCheck("kits with voices or effect on U1, U2, U12: output 1", ok);
	mixer_usbInput[0] = mixer_usbInput[1] = usbStub_active = 0;
	return fail;
}
//the sends by NRPN 163-174
static int sendNrpnTest(void)
{
	extern int stub_globalPar, stub_globalValue;
	extern uint8_t midi_MidiChannels[8];
	int fail = 0;
	for(int i = 0; i < 8; i++) midi_MidiChannels[i] = 3;
	for(uint8_t i = 0; i < 12; i++)
	{
		midiCc(3, 99, 1);
		midiCc(3, 98, (uint8_t)(163 + i - 128));
		midiCc(3, 6, (uint8_t)(20 + i));
		fail |= activeParameters[PAR_SEND_FX1 + i] != 20 + i || stub_globalPar != PAR_SEND_FX1 + i || stub_globalValue != 20 + i;
		activeParameters[PAR_SEND_FX1 + i] = 0;
	}
	return mfxCheck("sends by NRPN 163-174", !fail);
}
#endif
#ifdef DELAY_NUM_NOTES
extern uint16_t stub_bpm;
extern uint8_t stub_extSync;
//blocks of silence; returns the largest sample
static int syncRun(int blocks, int impulse, int32_t* out)
{
	int peak = 0;
	for(int b = 0; b < blocks; b++)
	{
		int16_t in[OUTPUT_DMA_SIZE * 2] = { 0 };
		int32_t l[OUTPUT_DMA_SIZE * 2] = { 0 }, l2[OUTPUT_DMA_SIZE * 2] = { 0 };
		if(impulse && b == 0) in[0] = 20000;
		FxBus_process(in, l, l + 1, l2, l2 + 1, NULL, OUTPUT_DMA_SIZE);
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++)
		{
			const int32_t s = l2[i * 2];
			if(abs(s) > peak) peak = abs(s);
			if(out) out[b * OUTPUT_DMA_SIZE + i] = s;
		}
	}
	return peak;
}
//time of the first echo in samples
static int syncEcho(void)
{
	static int32_t out[560 * OUTPUT_DMA_SIZE];
	syncRun(1100, 0, NULL);	//settle, empty the buffer
	syncRun(560, 1, out);
	for(int i = 1; i < 560 * OUTPUT_DMA_SIZE; i++) if(abs(out[i]) > 5000) return i;
	return -1;
}
static int syncedDelayTest(void)
{
	static const float quarters[DELAY_NUM_NOTES] = { 1/8.f, 1/6.f, 1/4.f, 1/3.f, 3/8.f, 1/2.f, 2/3.f, 3/4.f, 1.f };
	int fail = 0, bad = 0;
	mfxDefaults();
	sendParam(PAR_FX_TYPE, FX_DELAY);
	sendParam(PAR_FX_ROUTING, MIXER_ROUTING_DAC1_STEREO);
	sendParam(PAR_FX_P1, 40); sendParam(PAR_FX_P2, 100); sendParam(PAR_FX_P3, 127); sendParam(PAR_FX_P4, 0);
	sendParam(PAR_FX_DELAY_TYPE, DELAY_NORMAL);
	const int normal = syncEcho();
	sendParam(PAR_FX_DELAY_TYPE, DELAY_SYNC);
	for(int note = 0; note < DELAY_NUM_NOTES; note++)
	{
		const uint8_t time = Delay_timeOfNote(note);
		if(Delay_noteOfTime(time) != note) bad = 1;
		sendParam(PAR_FX_P1, time);
		static const uint16_t bpms[] = { 50, 61, 81, 120, 174, 255 };
		for(int b = 0; b < 6; b++)
		{
			stub_bpm = bpms[b];
			float want = quarters[note] * 60.f / bpms[b] * REAL_FS;
			while(want > FX_BUFFER_SIZE) want /= 2;
			const int got = syncEcho();
			if(abs(got - (int)lroundf(want)) > 1) { bad = 1; printf("  note %d at %d bpm: %d, not %.0f\n", note, bpms[b], got, want); }
		}
	}
	for(int v = 0, last = 0; v < 128; v++) { const int n = Delay_noteOfTime(v); if(n < last || n > last + 1 || n >= DELAY_NUM_NOTES) bad = 1; last = n; }
	fail |= mfxCheck("synced delay: 9 notes at 6 tempos", !bad);

	//the tempo: 1 bpm of jitter doesn't move it, a new tempo does, once
	sendParam(PAR_FX_P1, Delay_timeOfNote(DELAY_NOTE_DEFAULT));
	stub_bpm = 120; stub_extSync = 2;
	syncEcho();
	const uint32_t t120 = fxBus.delay.syncedSamples;
	int moved = 0;
	for(int i = 0; i < 200; i++) { stub_bpm = 119 + rand() % 3; syncRun(14, 0, NULL); moved += fxBus.delay.syncedSamples != t120; }
	fail |= mfxCheck("synced delay: jitter of the clock ignored", !moved && t120 == (uint32_t)lroundf(0.375f * REAL_FS));
	int changes = 0;
	uint32_t t = t120;
	for(int i = 0; i < 200; i++) { stub_bpm = i < 8 ? 120 + 2 * i : 139 + rand() % 3; syncRun(12, 0, NULL); changes += fxBus.delay.syncedSamples != t; t = fxBus.delay.syncedSamples; }
	fail |= mfxCheck("synced delay: follows a new tempo", changes >= 1 && changes <= 3 && fabsf(t - 0.375f * REAL_FS * 120 / 140) < 130);
	stub_bpm = 120; syncEcho(); stub_bpm = 121; syncRun(400, 0, NULL);
	fail |= mfxCheck("synced delay: follows 1 bpm", fxBus.delay.syncedSamples == (uint32_t)lroundf(45.f / 121 * REAL_FS));

	//a held tone while the time changes: no jump
	stub_extSync = 0; stub_bpm = 120; syncEcho();
	double ph = 0; int32_t prev = 0; int jump = 0, steady = 0;
	for(int b = 0; b < 3000; b++)
	{
		int16_t in[OUTPUT_DMA_SIZE * 2]; int32_t l[OUTPUT_DMA_SIZE * 2] = { 0 }, l2[OUTPUT_DMA_SIZE * 2] = { 0 };
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++) { in[i * 2] = 10000 * sin(ph); in[i * 2 + 1] = 0; ph += 2 * M_PI * 110 / REAL_FS; }
		if(b >= 1000 && b % 50 == 0) stub_bpm = 100 + rand() % 60;
		FxBus_process(in, l, l + 1, l2, l2 + 1, NULL, OUTPUT_DMA_SIZE);
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++) { const int d = abs(l2[i * 2] - prev); prev = l2[i * 2]; if(b > 600 && b < 1000 && d > steady) steady = d; if(b >= 1000 && d > jump) jump = d; }
	}
	printf("  synced delay, tempo changes: largest step %d, steady tone %d\n", jump, steady);
	fail |= mfxCheck("synced delay: no click at tempo changes", jump < 2 * steady);

	//back to the normal delay, also from a kit that sends time before type
	sendParam(PAR_FX_P1, 40);
	sendParam(PAR_FX_DELAY_TYPE, DELAY_NORMAL);
	fail |= mfxCheck("normal delay as before", syncEcho() == normal);
	sendParam(PAR_FX_DELAY_TYPE, DELAY_PINGPONG); sendParam(PAR_FX_DELAY_TYPE, DELAY_SYNC);
	stub_bpm = 120; sendParam(PAR_FX_P1, Delay_timeOfNote(5));
	fail |= mfxCheck("from ping-pong", abs(syncEcho() - (int)(REAL_FS / 4)) <= 1);
	sendParam(PAR_FX_DELAY_TYPE, DELAY_NORMAL);
	stub_bpm = 0;
	return fail;
}
#endif

#ifdef EQ_CENTER
//gain of the EQ in dB for a sine on both outputs, after it has settled
static float eqGain(float hz)
{
	double in = 0, out = 0, phase = 0;
	int32_t x[OUTPUT_DMA_SIZE * 2], x2[OUTPUT_DMA_SIZE * 2];
	for(int b = 0; b < 500; b++)
	{
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++, phase += 2 * M_PI * hz / REAL_FS)
			x[2*i] = x[2*i+1] = x2[2*i] = x2[2*i+1] = lround(1.e6 * sin(phase));
		if(b >= 200) for(int i = 0; i < OUTPUT_DMA_SIZE; i++) in += (double)x[2*i] * x[2*i];
		masterEq_process(x, x2);
		if(b >= 200) for(int i = 0; i < OUTPUT_DMA_SIZE; i++) out += (double)x[2*i] * x[2*i];
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++) if(x[2*i] != x[2*i+1] || x[2*i] != x2[2*i] || x[2*i] != x2[2*i+1]) return 999;
	}
	return 10 * log10(out / in);
}
static void eqSet(uint8_t low, uint8_t mid, uint8_t high, uint8_t freq)
{
	masterFx_set(MFX_EQ_LOW, low); masterFx_set(MFX_EQ_MID, mid); masterFx_set(MFX_EQ_HIGH, high); masterFx_set(MFX_EQ_FREQ, freq);
}
static int eqTest(void)
{
	int fail = 0;
	const uint8_t C = EQ_CENTER;
	const float hz[] = { 30, 60, 200, 500, 1000, 2000, 4000, 8000, 15000 };
	const struct { const char* name; uint8_t low, mid, high, freq; } s[] = {
		{ "low  0", 0, C, C, 64 }, { "low  127", 127, C, C, 64 }, { "mid  0", C, 0, C, 64 }, { "mid  127", C, 127, C, 64 },
		{ "mid 0 frq 0", C, 0, C, 0 }, { "mid 0 frq *", C, 0, C, 127 }, { "high 0", C, C, 0, 64 }, { "high 127", C, C, 127, 64 }, { "all 0", 0, 0, 0, 64 } };
	float g[9][9];
	mfxDefaults();
	printf("  EQ         ");
	for(int f = 0; f < 9; f++) printf("%7.0f", hz[f]);
	printf(" Hz\n");
	for(int i = 0; i < 9; i++)
	{
		printf("  %-11s", s[i].name);
		eqSet(s[i].low, s[i].mid, s[i].high, s[i].freq);
		for(int f = 0; f < 9; f++) printf("%7.1f", g[i][f] = eqGain(hz[f]));
		printf(" dB\n");
	}
	fail |= mfxCheck("low shelf: -26 to +6 dB, highs unchanged", fabsf(g[0][0] + 26) < 1.5f && fabsf(g[1][0] - 6) < 0.3f && fabsf(g[0][7]) < 0.3f && fabsf(g[1][7]) < 0.3f);
	fail |= mfxCheck("mid: -26 to +6 dB at 1 kHz", fabsf(g[2][4] + 26) < 0.1f && fabsf(g[3][4] - 6) < 0.1f);
	int moves = 1;
	for(int v = 0; v < 128; v += 127)
	{
		const float f = masterFx_unit(MFX_EQ_FREQ, v);
		eqSet(C, 0, C, v);
		eqGain(f);
		const float at = eqGain(f);
		printf("  mid 0 frq %d: %.1f dB at %.0f Hz\n", v, at, f);
		if(fabsf(at + 26) > 0.2f) moves = 0;
	}
	fail |= mfxCheck("  frq moves it: 160 Hz to 6.3 kHz", moves && fabsf(g[4][7]) < 0.3f && fabsf(g[5][1]) < 0.3f);
	fail |= mfxCheck("high shelf: -26 to +6 dB, lows unchanged", fabsf(g[6][8] + 26) < 1.5f && fabsf(g[7][8] - 6) < 0.3f && fabsf(g[6][1]) < 0.3f && fabsf(g[7][1]) < 0.3f);
	int quiet = 1;
	for(int f = 0; f < 9; f++) if(g[8][f] > -14) quiet = 0;
	fail |= mfxCheck("all down: at least 14 dB everywhere", quiet);

	//knobs turned at once on a 60 Hz sine: no click = no step much larger than those of the sine
	double phase = 0;
	int32_t x[OUTPUT_DMA_SIZE * 2], x2[OUTPUT_DMA_SIZE * 2], last = 0, jump = 0;
	int same = 1;
	eqSet(C, C, C, 64);
	eqGain(60);		//settle
	eqSet(C, C, C, 64);
	for(int b = 0; b < 1200; b++)
	{
		if(b == 200) eqSet(0, 0, 0, 64);
		if(b == 400) eqSet(127, 127, 127, 127);
		if(b == 600) eqSet(C, C, C, 0);
		int32_t dry[OUTPUT_DMA_SIZE * 2];
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++, phase += 2 * M_PI * 60 / REAL_FS) x[2*i] = x[2*i+1] = lround(20000 * sin(phase));
		memcpy(dry, x, sizeof(x));
		memset(x2, 0, sizeof(x2));
		masterEq_process(x, x2);
		if((b < 200 || b > 800) && memcmp(x, dry, sizeof(x))) same = 0;
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++) { if(b + i && abs(x[2*i] - last) > jump) jump = abs(x[2*i] - last); last = x[2*i]; if(x2[2*i]) same = 0; }
	}
	printf("  knobs turned at once: largest step %d (sine at +6 dB: %d)\n", jump, (int)(20000 * 2 * 2 * M_PI * 60 / REAL_FS));
	fail |= mfxCheck("no clicks", jump < 1100);
	fail |= mfxCheck("in the center: bit-identical, also after it was used", same);

	//in the mixer: behind the ducking, before the limiter; USB 1+2 stays as it is
	int most[2] = { 0, 0 };
	for(int run = 0; run < 2; run++)
	{
		int peak, nan = 0;
		mfxDefaults();
		loadKit(0);
		renderSound(4000, &peak, &nan);
		sendParam(PAR_AUDIO_OUT1, MIXER_ROUTING_DAC1_STEREO);
		if(run) eqSet(0, 0, 0, 64);
		renderSound(100, &peak, &nan);
		voiceControl_noteOn(0, 60, 127);
		for(int b = 0; b < 100; b++)
		{
			mixer_calcNextSampleBlock(engOut, engOut2);
			for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++) if(abs(engOut2[i]) > most[run]) most[run] = abs(engOut2[i]);
		}
	}
	printf("  voice 1: peak %d, all bands down %d\n", most[0], most[1]);
	fail |= mfxCheck("works on voice 1 too", most[1] * 5 < most[0]);
	mfxDefaults();

	//older kits: in the center
	uint8_t engines[NUM_VOICE_SLOTS], params[END_OF_SOUND_PARAMETERS] = { 0 }, block[64], fx[NUM_MASTER_FX], out[NUM_MASTER_FX];
	kitEngines_setStock(engines);
	memcpy(fx, masterFx_defaults, sizeof(fx));
	for(int i = 0; i < 4; i++) fx[MFX_EQ_LOW + i] = 5 + i;
	kitEngines_encodeKit(engines, params, fx, block);
	int ok = 1;
	for(int extra = 0; extra <= 2; extra += 2)		//0.14, its test versions
	{
		const uint8_t size = KIT_PERF_BLOCK_SIZE + MFX_EQ_LOW + extra;
		block[4] = size - 5;
		kitEngines_decodeMasterFx(block, size, out);
		if(memcmp(out, masterFx_defaults, sizeof(out))) ok = 0;
	}
	fail |= mfxCheck("kits of 0.14 and its test versions: EQ in the center", ok);
	return fail;
}
#endif
static int masterFxTest(void)
{
	int fail = kitBlockTest();
#if TAILREVERB_API >= 4
	fail |= sendTest();
	fail |= dryWetTest();
	fail |= usbTest();
	fail |= sendNrpnTest();
#endif
	fail |= reverbTest();
	fail |= masterCompTest();
#ifdef EQ_CENTER
	fail |= eqTest();
#endif
	fail |= routeTest();
#ifdef DELAY_NUM_NOTES
	fail |= syncedDelayTest();
#endif
	const uint8_t routings[] = { MIXER_ROUTING_DAC1_STEREO, MIXER_ROUTING_DAC2_R };
	for(unsigned r = 0; r < sizeof(routings); r++)
	{
		const long long off = fxTail(0, routings[r]), on = fxTail(100, routings[r]);
		printf("  FX bus tail, routing %d: send 0 %lld, send 100 %lld\n", routings[r], off, on);
		fail |= mfxCheck("reverb behind the delay sounds", on > 10 * off + 10000);
	}
	printf(fail ? "MASTER FX TEST FAILED\n" : "master fx test passed\n");
	return fail;
}
#endif

#if __has_include("Soundengine/PerfFx.h")
#include "Soundengine/PerfFx.h"
//---------------------------------------------------------------- performance effects (step buttons 9-16)
#define PERF_BEAT	345		//blocks per quarter at 120 bpm
static float perfOut[4000 * OUTPUT_DMA_SIZE], perfDry[4000 * OUTPUT_DMA_SIZE];
//a beat on all voices; out: left channel of output 1 and 2, silence in between
static void perfBeat(int blocks, int hits, float* dry, float* fx)
{
	for(int b = 0; b < blocks; b++)
	{
		if(hits && b % PERF_BEAT == 0) voiceControl_noteOn(0, 60, 110);
		if(hits && b % (PERF_BEAT * 2) == PERF_BEAT) voiceControl_noteOn(3, 60, 100);
		if(hits && b % (PERF_BEAT / 2) == PERF_BEAT / 4) voiceControl_noteOn(5, 60, 90);
		if(hits && b % (PERF_BEAT * 3 / 2) == 0) voiceControl_noteOn(1, 67, 90);
		mixer_calcNextSampleBlock(engOut, engOut2);
		for(int i = 0; i < OUTPUT_DMA_SIZE; i++)
		{
			if(dry) dry[b * OUTPUT_DMA_SIZE + i] = engOut2[i * 2];
			if(fx) fx[b * OUTPUT_DMA_SIZE + i] = engOut[i * 2];
		}
	}
}
static void perfKit(uint8_t type, uint8_t delayType)
{
	int peak, nan = 0;
	for(uint8_t i = 0; i < NUM_PERF_EFFECTS; i++) perfFx_release(i);
	mfxDefaults();
	loadKit(0);
	for(uint8_t i = 0; i < 6; i++)
	{
		sendTarget(FRONT_CC_LFO_TARGET, i, 0); sendTarget(FRONT_CC_VELO_TARGET, i, 0);
		sendParam((uint16_t)(PAR_AUDIO_OUT1 + i), MIXER_ROUTING_DAC1_STEREO);
		masterFx_set((uint8_t)(MFX_SEND_FX1 + i), 0); masterFx_set((uint8_t)(MFX_SEND_RVB1 + i), 0);
	}
	sendParam(PAR_FX_TYPE, type);
	sendParam(PAR_FX_ROUTING, MIXER_ROUTING_DAC2_STEREO);
	sendParam(PAR_FX_P1, Delay_timeOfNote(DELAY_NOTE_DEFAULT)); sendParam(PAR_FX_P2, type == FX_DISTORTION ? 0 : 100); sendParam(PAR_FX_P3, type == FX_DISTORTION ? 0 : 110); sendParam(PAR_FX_P4, type == FX_DISTORTION ? 0 : 60);
	sendParam(PAR_FX_DELAY_TYPE, delayType);
	renderSound(1500, &peak, &nan);
}
//level in dB of a part, below (hz > 0) or above (hz < 0) a frequency
static double perfLevel(const float* x, int fromBlock, int blocks, float hz)
{
	double sum = 0;
	float l1 = 0, l2 = 0;
	const float a = 1 - expf(-2 * M_PI * fabsf(hz) / REAL_FS);
	for(int i = 0; i < blocks * OUTPUT_DMA_SIZE; i++)
	{
		const float in = x[fromBlock * OUTPUT_DMA_SIZE + i];
		l1 += a * (in - l1); l2 += a * (l1 - l2);
		const float y = hz > 0 ? l2 : hz < 0 ? in - l1 : in;
		sum += y * y;
	}
	return 10 * log10(sum / (blocks * OUTPUT_DMA_SIZE) + 1e-3);
}
static float perfJump(const float* x, int fromBlock, int blocks)
{
	float max = 0;
	for(int i = 1; i < blocks * OUTPUT_DMA_SIZE; i++)
	{
		const float d = fabsf(x[fromBlock * OUTPUT_DMA_SIZE + i] - x[fromBlock * OUTPUT_DMA_SIZE + i - 1]);
		if(d > max) max = d;
	}
	return max;
}
static int perfDubTest(void)
{
	static const struct { const char* name; uint8_t type, delay; } kits[] = { { "off", FX_OFF, 0 }, { "claudia", 5, 0 }, { "drive", FX_DISTORTION, 0 },
			{ "delay", FX_DELAY, DELAY_NORMAL }, { "ping-pong", FX_DELAY, DELAY_PINGPONG }, { "synced", FX_DELAY, DELAY_SYNC } };
	int fail = 0;
	stub_bpm = 120;
	for(int k = 0; k < 6; k++)
	{
		char what[80];
		perfKit(kits[k].type, kits[k].delay);
		perfBeat(PERF_BEAT * 2, 1, perfDry, perfOut);
		const double before = perfLevel(perfOut, 0, PERF_BEAT * 2, 0);
		perfFx_press(PERF_DUB);
		perfBeat(PERF_BEAT * 11, 1, perfDry, perfOut);
		printf("  dub, kit effect %s: dry %.0f dB; echoes per half bar", kits[k].name, perfLevel(perfDry, 0, PERF_BEAT * 2, 0));
		for(int half = 0; half < 5; half++) printf(" %.0f (<120 Hz %.0f)", perfLevel(perfOut, half * PERF_BEAT * 2, PERF_BEAT * 2, 0), perfLevel(perfOut, half * PERF_BEAT * 2, PERF_BEAT * 2, 120));
		int clipped = 0;
		for(int i = PERF_BEAT * 8 * OUTPUT_DMA_SIZE; i < PERF_BEAT * 10 * OUTPUT_DMA_SIZE; i++) clipped += fabsf(perfOut[i]) > 32000;
		printf(" clipped %.1f %%", clipped * 100. / (PERF_BEAT * 2 * OUTPUT_DMA_SIZE));
		const double full = perfLevel(perfOut, PERF_BEAT * 8, PERF_BEAT * 2, 0);
		snprintf(what, sizeof(what), "dub over effect %s: echoes, no bass in them from the start", kits[k].name);
		const int thin = full > before + 6 && perfLevel(perfOut, 0, PERF_BEAT * 2, 120) < perfLevel(perfDry, 0, PERF_BEAT * 2, 120) - 9 && perfLevel(perfOut, PERF_BEAT * 8, PERF_BEAT * 2, 120) < full - 12;
		const double perfHalf = perfLevel(perfOut, 0, PERF_BEAT * 2, 0), perfKitDry = perfLevel(perfDry, 0, PERF_BEAT * 2, 0);
		//held on for a bar without new hits: the noise stays by itself
		perfBeat(PERF_BEAT * 4, 0, perfDry, perfOut);
		const double held = perfLevel(perfOut, PERF_BEAT * 2, PERF_BEAT * 2, 0);
		const float jump = perfJump(perfOut, PERF_BEAT * 2, PERF_BEAT * 2);
		perfFx_release(PERF_DUB);
		perfBeat(PERF_BEAT * 11, 0, perfDry, perfOut);
		const double after = perfLevel(perfOut, 0, PERF_BEAT / 2, 0), end = perfLevel(perfOut, PERF_BEAT * 9, PERF_BEAT * 2, 0);
		printf("; held %.0f, released %.0f ... %.0f, largest step %.0f / %.0f\n", held, after, end, jump, perfJump(perfOut, 0, 300));
		fail |= mfxCheck(what, thin);
		const double first = perfHalf, dryLevel = perfKitDry;
		fail |= mfxCheck("  they grow into noise louder than the dry sound", full > first + 8 && full > dryLevel && clipped == 0);
		fail |= mfxCheck("  which stays while held and ends after the release", fabs(held - full) < 4 && after > held - 14 && end < held - 40);
		fail |= mfxCheck("  no click at the release", perfJump(perfOut, 0, 300) < 1.5f * jump + 20);
		fail |= mfxCheck("  settings of the kit unchanged", fxBus.fxType == kits[k].type && (kits[k].type != FX_DELAY || (fxBus.delay.delayType == kits[k].delay
				&& fabsf(fxBus.delay.feedback - 60 / 127.f) < 1e-6f)) && perfFx_dubFeedback() == 0 && perfFx_dubHighPass() == 0);
	}
	//a kit whose own echoes never end: the noise still does
	perfKit(FX_DELAY, DELAY_SYNC); sendParam(PAR_FX_P4, 127);
	perfFx_press(PERF_DUB); perfBeat(PERF_BEAT * 11, 1, perfDry, perfOut);
	const double loud = perfLevel(perfOut, PERF_BEAT * 9, PERF_BEAT * 2, 0);
	perfFx_release(PERF_DUB); perfBeat(PERF_BEAT * 8, 0, perfDry, perfOut);
	const double rest = perfLevel(perfOut, PERF_BEAT * 6, PERF_BEAT * 2, 0);
	printf("  dub, kit feedback 127: %.0f dB, 3 s after the release %.0f\n", loud, rest);
	fail |= mfxCheck("dub over feedback 127: the noise ends", rest < loud - 30 && fxBus.delay.feedback == 1.f);
	//the reverb gets every voice, thinly, and the sends of the kit come back
	for(int v = 0; v < 6; v++)
	{
		char what[60];
		perfKit(FX_OFF, 0); perfBeat(8000, 0, NULL, NULL);
		perfFx_press(PERF_DUB); perfBeat(PERF_BEAT * 4, 0, NULL, NULL);
		const int before = tailReverb_isActive();
		voiceControl_noteOn((uint8_t)v, 60, 127); perfBeat(20, 0, perfDry, perfOut);
		const int in = tailReverb_isActive(); perfFx_release(PERF_DUB);
		snprintf(what, sizeof(what), "dub: voice %d into the reverb, send of the kit unchanged", v + 1);
		fail |= mfxCheck(what, !before && in && masterFx_value[MFX_SEND_RVB1 + v] == 0 && perfFx_dubReverbSend() > 0);
		perfBeat(3, 0, NULL, NULL); fail |= mfxCheck("  back after the release", perfFx_dubReverbSend() == 0);
	}
	//pressed again while the echoes fade out
	perfKit(FX_DISTORTION, 0);
	perfFx_press(PERF_DUB); perfBeat(PERF_BEAT * 4, 1, perfDry, perfOut);
	perfBeat(PERF_BEAT, 0, perfDry, perfOut);
	const float steady = perfJump(perfOut, 100, PERF_BEAT - 100);
	perfFx_release(PERF_DUB); perfBeat(400, 0, perfDry, perfOut);
	perfFx_press(PERF_DUB); perfBeat(400, 0, perfDry, perfOut);
	fail |= mfxCheck("dub pressed again: no click", perfJump(perfOut, 0, 400) < 1.5f * steady + 20);
	perfFx_release(PERF_DUB);
	return fail;
}
static int perfShortTest(void)
{
	int fail = 0;
	//MIDI tracks: the note off comes earlier, a short gate stays
	uint8_t sent;
	perfKit(FX_OFF, 0);
	midiKit(5);
	sendParam(PAR_VELOD6_CLOSED, 127); sendParam(PAR_VELOD6_OPEN, 0);
	const int hold = midiPlay(5, 60, 100, &sent);
	perfFx_press(PERF_SHORT);
	const int a = midiPlay(5, 60, 100, &sent), b = midiPlay(6, 60, 100, &sent);
	perfFx_release(PERF_SHORT);
	const int again = midiPlay(5, 60, 100, &sent);
	printf("  short, MIDI notes: hold %d -> %d blocks, 1/8 step %d, released %d\n", hold, a, b, again);
	fail |= mfxCheck("short: MIDI notes", hold == 0 && a == PERF_SHORT_GATE && b == 11 && again == 0);
	kitEngines_assign(5, ENGINE_HIHAT);
	static const uint8_t engines[] = { ENGINE_DRUM, ENGINE_SNARE, ENGINE_CYMBAL, ENGINE_HIHAT, ENGINE_MODAL, ENGINE_STRING, ENGINE_PARTICLE, ENGINE_SINE, ENGINE_FM, ENGINE_VA };
	for(unsigned e = 0; e < sizeof(engines); e++)
	{
		char what[80];
		perfKit(FX_OFF, 0);
		kitEngines_assign(1, engines[e]);
		sendParam(PAR_VOL2, 100);
		sendParam(PAR_VELOD2, 110);
		perfBeat(1500, 0, NULL, NULL);
		voiceControl_noteOn(1, 60, 127); perfBeat(700, 0, perfDry, perfOut);
		const double hit = perfLevel(perfDry, 0, 14, 0), tail = perfLevel(perfDry, 45, 100, 0);
		float normal = perfJump(perfDry, 0, 700);
		for(int r = 0; r < 12; r++) { voiceControl_noteOn(1, 60, 127); perfBeat(r < 6 ? 43 : 90, 0, perfDry, NULL); const float j = perfJump(perfDry, 0, r < 6 ? 43 : 90); if(j > normal) normal = j; }
		//pressed while it rings
		voiceControl_noteOn(1, 60, 127); perfBeat(100, 0, perfDry, NULL);
		perfFx_press(PERF_SHORT); perfBeat(100, 0, perfDry, NULL);
		const double cut = perfLevel(perfDry, 45, 50, 0);
		float jump = perfJump(perfDry, 0, 100);
		//rolls, and one note
		for(int r = 0; r < 12; r++) { voiceControl_noteOn(1, 60, 127); perfBeat(r < 6 ? 43 : 90, 0, perfDry, NULL); const float j = perfJump(perfDry, 0, r < 6 ? 43 : 90); if(j > jump) jump = j; }
		const double shortHit = perfLevel(perfDry, 0, 14, 0), shortTail = perfLevel(perfDry, 45, 45, 0);
		perfFx_release(PERF_SHORT); perfBeat(100, 0, perfDry, NULL);
		const double released = perfLevel(perfDry, 0, 100, 0);
		voiceControl_noteOn(1, 60, 127); perfBeat(700, 0, perfDry, NULL);
		const double again = perfLevel(perfDry, 45, 100, 0);
		printf("  short, engine %d: hit %.0f dB, tail %.0f; short: %.0f, %.0f; pressed %.0f, released %.0f, next tail %.0f; largest step %.0f, normal %.0f\n",
				engines[e], hit, tail, shortHit, shortTail, cut, released, again, jump, normal);
		snprintf(what, sizeof(what), "short: engine %d", engines[e]);
		fail |= mfxCheck(what, shortHit > hit - 3 && shortTail < shortHit - 35 && cut < hit - 35 && released < hit - 35
				&& again > tail - 4 && jump < 1.5f * normal + 20);
	}
	return fail;
}
static int perfFilterTest(void)
{
	int fail = 0;
	stub_bpm = 120;
	perfKit(FX_OFF, 0);
	for(int k = 0; k < 2; k++)
	{
		const uint8_t effect = k ? PERF_HIGHPASS : PERF_LOWPASS;
		int32_t mix[OUTPUT_DMA_SIZE * 2], mix2[OUTPUT_DMA_SIZE * 2], in[OUTPUT_DMA_SIZE * 2];
		static float x[2 * PERF_BEAT * 9 * OUTPUT_DMA_SIZE];
		uint32_t rnd = 1;
		int changed = 0;
		for(int b = 0; b < PERF_BEAT * 9 + 100; b++)
		{
			if(b == 10) perfFx_press(effect);
			if(b == 10 + PERF_BEAT * 9) perfFx_release(effect);
			perfFx_tick();
			for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++) { rnd = rnd * 1664525 + 1013904223; in[i] = mix[i] = mix2[i] = (int32_t)rnd >> 18; }
			djFilter_process(mix, mix2);
			if((b < 10 || b > PERF_BEAT * 9 + 80) && (memcmp(mix, in, sizeof(in)) || memcmp(mix2, in, sizeof(in)))) changed = 1;
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++) if(b >= 10 && b < 10 + PERF_BEAT * 9) x[(b - 10) * OUTPUT_DMA_SIZE + i] = mix[i * 2];
		}
		printf("  %s: ", perfFx_name(effect));
		double lv[9];
		for(int q = 0; q < 9; q++) printf("%.1f ", lv[q] = perfLevel(x, q * PERF_BEAT, PERF_BEAT, k ? 1000 : 0));
		puts("dB per beat (high-pass: below 1 kHz)");
		int falls = lv[8] < lv[0] - 12 && lv[8] < lv[7] + 1;
		for(int q = 1; q < 8; q++) falls &= lv[q] < lv[q - 1] + 2;
		fail |= mfxCheck("  over two bars, then off without a trace", falls && !changed);
	}
	return fail;
}
static int perfFxTest(void)
{
	int fail = perfFilterTest();
	fail |= perfShortTest();
	fail |= perfDubTest();
	printf(fail ? "PERFORMANCE EFFECTS TEST FAILED\n" : "performance effects test passed\n");
	return fail;
}
//---------------------------------------------------------------- Claudia (granular effect)
#ifdef CLAUDIA_PITCH_CENTER
#include "Soundengine/DSPAudio/FX/Claudia.h"
#include "Soundengine/DSPAudio/FX/FxRamBuffer.h"
static uint32_t claNoise;
typedef struct { float pos, siz, den, fbk; uint8_t pit, tex, gain; } ClaRun;
//seconds of a run: noise (hz 0) or a sine for on seconds, then silence. level[]: dB per second, returns the peak
static double claRun(const ClaRun* r, float hz, float on, int seconds, double* level, float* left, float* right)
{
	const float param[4] = { r->pos, r->siz, r->den, r->fbk };
	const int blocks = (int)(REAL_FS / OUTPUT_DMA_SIZE);
	double peak = 0;
	mfxDefaults();
	masterFx_set(MFX_CLAUDIA_PITCH, r->pit); masterFx_set(MFX_CLAUDIA_TEXTURE, r->tex); masterFx_set(MFX_CLAUDIA_GAIN, r->gain);
	claNoise = 12345;
	claudia_init();
	long n = 0;
	for(int s = 0; s < seconds; s++)
	{
		double sum = 0;
		for(int b = 0; b < blocks; b++)
		{
			int16_t in[OUTPUT_DMA_SIZE * 2];
			int32_t out[OUTPUT_DMA_SIZE * 2] = { 0 };
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++, n++)
			{
				claNoise = claNoise * 1664525u + 1013904223u;
				in[2*i] = in[2*i+1] = n >= on * REAL_FS ? 0 : hz > 0 ? (int16_t)(6000 * sin(2 * M_PI * hz * n / REAL_FS)) : claNoise >> 31 ? 3277 : -3277;
			}
			claudia_process(param, in, out, 2);
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++)
			{
				const double a = out[2*i] / 32768., c = out[2*i+1] / 32768.;
				sum += a * a + c * c;
				if(fabs(a) > peak) peak = fabs(a);
				if(fabs(c) > peak) peak = fabs(c);
				if(left) left[(s * blocks + b) * OUTPUT_DMA_SIZE + i] = a;
				if(right) right[(s * blocks + b) * OUTPUT_DMA_SIZE + i] = c;
			}
		}
		level[s] = 10 * log10(sum / (blocks * OUTPUT_DMA_SIZE * 2.) + 1e-12);
	}
	return peak;
}
static double claTone(const float* x, int n, float hz)
{
	double re = 0, im = 0;
	for(int i = 0; i < n; i++) { re += x[i] * cos(2 * M_PI * hz * i / REAL_FS); im += x[i] * sin(2 * M_PI * hz * i / REAL_FS); }
	return 10 * log10((re * re + im * im) / ((double)n * n) + 1e-14);
}
//the knob position nearest to a pitch
static uint8_t pitchValue(float semitones)
{
	int best = 0;
	for(int v = 1; v < 128; v++) if(fabsf(claudia_semitones(v) - semitones) < fabsf(claudia_semitones(best) - semitones)) best = v;
	return (uint8_t)best;
}
static float claL[12 * 44100], claR[12 * 44100];
static int claudiaTest(void)
{
	int fail = 0;
	double lv[20];
	//the feedback decides if the cloud holds itself, the density only a little
	const struct { float den, fbk; int sustains; } fb[] = { { .8f, .3f, 0 }, { .8f, .5f, 0 }, { .8f, .6f, 0 }, { .8f, .8f, 1 }, { .8f, .9f, 1 }, { .95f, .8f, 1 },
			{ .95f, 1.f, 1 }, { .2f, .5f, 0 }, { .2f, .8f, 1 }, { .55f, .5f, 0 }, { .65f, .9f, 0 }, { .75f, .9f, 1 }, { 0.f, 1.f, 1 }, { 1.f, 1.f, 1 } };
	for(unsigned i = 0; i < sizeof(fb) / sizeof(fb[0]); i++)
	{
		const ClaRun r = { .1f, .5f, fb[i].den, fb[i].fbk, CLAUDIA_PITCH_CENTER, 64, CLAUDIA_GAIN_CENTER };
		const double peak = claRun(&r, 0, 1, 12, lv, NULL, NULL);
		printf("  density %.2f feedback %.1f:", fb[i].den, fb[i].fbk);
		for(int s = 0; s < 12; s++) printf(" %.0f", lv[s]);
		printf(" dB per s, peak %.2f\n", peak);
		fail |= mfxCheck(fb[i].sustains ? "claudia: the cloud holds itself" : "claudia: the cloud ends", peak <= 1. && (fb[i].sustains ? lv[11] > -30 : lv[11] < -60));
	}
	{
		const ClaRun r = { .1f, .5f, .5f, 1.f, CLAUDIA_PITCH_CENTER, 64, CLAUDIA_GAIN_CENTER };
		claRun(&r, 0, 1, 2, lv, NULL, NULL);
		fail |= mfxCheck("claudia: density in the center is silent", lv[1] < -110);
	}
	//density: sound right behind the silent center, about as loud everywhere
	{
		double last = 0; int even = 1;		//(random gaps on the right: few grains lose more there, as in Clouds)
		for(int v = 5; v <= 63; v += 6)
		{
			const ClaRun r = { .1f, .5f, (63 - v) / 127.f, 0, CLAUDIA_PITCH_CENTER, 64, CLAUDIA_GAIN_CENTER };
			claRun(&r, 0, 4, 4, lv, NULL, NULL);
			const double level = 10 * log10((pow(10, lv[1] / 10) + pow(10, lv[2] / 10) + pow(10, lv[3] / 10)) / 3);
			printf("  den -%d: %.1f grains, %.1f dB\n", v, -claudia_grains(r.den), level);
			even &= level > -36 && (v == 5 || fabs(level - last) < 2.5);
			last = level;
		}
		fail |= mfxCheck("claudia: every density sounds, none jumps up", even);
	}
	//pitch
	const int pitch[] = { -24, -12, 0, 7, 24 };
	for(int i = 0; i < 5; i++)
	{
		const ClaRun r = { .2f, 1.f, .8f, 0, pitchValue(pitch[i]), 90, CLAUDIA_GAIN_CENTER };
		claRun(&r, 500, 9, 4, lv, claL, NULL);
		const float want = 500 * powf(2, claudia_semitones(r.pit) / 12.f);
		double best = -200; float at = 0;
		for(float hz = 60; hz < 4500; hz *= 1.01f) { const double t = claTone(&claL[2 * 44100], 44100, hz); if(t > best) best = t, at = hz; }
		printf("  pitch %+d: %.0f Hz (%.0f)\n", pitch[i], at, want);
		fail |= mfxCheck("claudia: grains have the right pitch", fabsf(at / want - 1) < .04f);
	}
	//position: when does the sound come back. Density even, short grains
	for(int i = 0; i < 3; i++)
	{
		const ClaRun r = { i * .5f, 0.f, .1f, 0, CLAUDIA_PITCH_CENTER, 20, CLAUDIA_GAIN_CENTER };
		claRun(&r, 0, 0.05f, 4, lv, claL, NULL);
		int first = 0;
		while(first < 4 * 44100 && fabsf(claL[first]) < 0.01f) first++;
		const float ms = first * 1000.f / 44100, want = claudia_positionMs(r.pos, 0.f, 1.f);
		printf("  position %.1f: after %.0f ms (%.0f)\n", r.pos, ms, want);
		fail |= mfxCheck("claudia: position is the delay", ms > want - 60 && ms < want + 40);
	}
	//the curve of the pitch knob: continuous, 0 around the center
	{
		int ok = claudia_semitones(0) == -24.f && fabsf(claudia_semitones(127) - 24.f) < 1e-3f && claudia_semitones(CLAUDIA_PITCH_CENTER) == 0.f;
		for(int v = 1; v < 128; v++) ok &= claudia_semitones(v) >= claudia_semitones(v - 1) && claudia_semitones(v) - claudia_semitones(v - 1) < 2.6f;
		fail |= mfxCheck("claudia: pitch knob is continuous", ok);
	}
	//pitch cascade: a short tone climbs an octave with every round of the feedback. Average of several tones, as the grains cancel some
	for(int down = 0; down < 2; down++)
	{
		double level[4][4] = { { 0 } };		//[time][octave]
		for(int i = 0; i < 12; i++)
		{
			const float hz = (down ? 2400 : 300) * powf(2, (i - 6) / 20.f);
			const ClaRun r = { .1f, .5f, .15f, .55f, down ? pitchValue(-12) : pitchValue(12), 64, CLAUDIA_GAIN_CENTER };
			claRun(&r, hz, .2f, 2, lv, claL, NULL);
			const float round = (claudia_positionMs(.1f, .5f, down ? .5f : 2.f) - (down ? -.25f : .5f) * claudia_grainMs(.5f)) * .001f;	//middle of a grain
			for(int t = 0; t < 4; t++)
				for(int o = 0; o < 4; o++)
					for(int k = -8; k <= 8; k++)		//(a band: the grains break up the phase)
						level[t][o] += pow(10, claTone(&claL[(int)(((t + 1) * round - .05f) * REAL_FS)], (int)(.3f * REAL_FS), hz * powf(2, down ? -o : o) * (1 + k * .01f)) / 10) / 12;
		}
		int ok = 1;
		for(int t = 0; t < 3; t++)
		{
			printf("  cascade %s, round %d:", down ? "down" : "up", t + 1);
			for(int o = 0; o < 4; o++) printf(" %.0f", 10 * log10(level[t][o]));
			printf(" dB per octave\n");
			for(int o = 0; o < 4; o++) ok &= o == t + 1 || level[t][t + 1] > level[t][o];
			ok &= !t || level[t][t + 1] > level[t - 1][t] * .02;
		}
		fail |= mfxCheck(down ? "claudia: the feedback climbs down in octaves" : "claudia: the feedback climbs up in octaves", ok);
	}
	//input gain, and both channels are the same
	{
		double at[3];
		for(int i = 0; i < 3; i++)
		{
			const ClaRun r = { .2f, .4f, .8f, 0, CLAUDIA_PITCH_CENTER, 90, (uint8_t)(CLAUDIA_GAIN_CENTER + (i - 1) * 32) };
			claRun(&r, 0, 4, 3, lv, claL, claR);
			at[i] = lv[2];
			fail |= mfxCheck("claudia: left = right", !memcmp(claL, claR, 3 * 44000 * sizeof(float)));
		}
		printf("  input gain -9 / 0 / +9 dB: %.1f %.1f %.1f dB\n", at[0], at[1], at[2]);
		fail |= mfxCheck("claudia: input gain", fabs(at[1] - at[0] - 9) < 1.5 && at[2] - at[1] > 5 && at[2] - at[1] < 10);
		const ClaRun r = { .1f, .5f, .95f, 1.f, CLAUDIA_PITCH_CENTER, 127, 127 };
		fail |= mfxCheck("claudia: bounded with full input gain", claRun(&r, 0, 4, 6, lv, NULL, NULL) <= 1.);
	}
	//texture above 75 %: diffuser, stays stable
	{
		const ClaRun r = { .1f, .5f, .95f, 1.f, CLAUDIA_PITCH_CENTER, 127, CLAUDIA_GAIN_CENTER };
		const double peak = claRun(&r, 0, 1, 12, lv, NULL, NULL);
		fail |= mfxCheck("claudia: everything up is loud but bounded", peak <= 1. && lv[11] > -20);
	}
	//freeze over the mixer's path: holds the sound, also by the button, and lets go without a click
	int32_t mix[4][OUTPUT_DMA_SIZE * 2];
	mfxDefaults();
	sendParam(PAR_FX_TYPE, FX_CLAUDIA); sendParam(PAR_FX_ROUTING, MIXER_ROUTING_DAC2_STEREO);
	sendParam(PAR_FX_P1, 20); sendParam(PAR_FX_P2, 80); sendParam(PAR_FX_P3, 104); sendParam(PAR_FX_P4, 0);
	for(int i = 0; i < 6; i++) voiceControl_noteOff((uint8_t)i);
	double e[6] = { 0 }; float jump[6] = { 0 }, old = 0; long n = 0;
	for(int part = 0; part < 6; part++)
	{
		//tone 2 s | button 2 s without a tone | released 3 s | tone 2 s | dub 1 s | after dub, with the tone
		if(part == 1) perfFx_press(PERF_FREEZE);
		if(part == 2) perfFx_release(PERF_FREEZE);
		if(part == 4) perfFx_press(PERF_DUB);
		if(part == 5) perfFx_release(PERF_DUB);
		const int blocks = (part == 2 ? 3 : part == 5 ? 4 : 2) * 689;
		for(int b = 0; b < blocks; b++)
		{
			int16_t bus[OUTPUT_DMA_SIZE * 2];
			memset(mix, 0, sizeof(mix));
			perfFx_tick();
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++, n++) bus[2*i] = bus[2*i+1] = part == 1 || part == 2 ? 0 : (int16_t)(3000 * sin(2 * M_PI * 200 * n / REAL_FS));
			FxBus_process(bus, mix[0], mix[0] + 1, mix[1], mix[1] + 1, NULL, OUTPUT_DMA_SIZE);
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++)
			{
				const float x = mix[0][2*i] / 32768.f;
				if(b >= blocks - 300) e[part] += x * x / (300. * OUTPUT_DMA_SIZE);
				if(fabsf(x - old) > jump[part]) jump[part] = fabsf(x - old);
				old = x;
			}
		}
		printf("  part %d: %.1f dB, largest step %.4f\n", part, 10 * log10(e[part] + 1e-12), jump[part]);
	}
	fail |= mfxCheck("claudia: the freeze button holds the sound", e[1] > e[0] / 30);	//(quieter, as in Clouds: the grains come from different places now)
	fail |= mfxCheck("  and it ends after the release", e[2] < e[0] * 1e-4);
	fail |= mfxCheck("  no clicks", jump[1] < 1.5f * jump[0] + .002f && jump[2] < 1.5f * jump[0] + .002f);
	fail |= mfxCheck("claudia: back after dub", e[5] > e[0] / 4 && e[5] < e[0] * 4);
	//the delay finds nothing of the recording
	sendParam(PAR_FX_TYPE, FX_DELAY);
	int loud = 0;
	for(int b = 0; b < 1000; b++)
	{
		int16_t bus[OUTPUT_DMA_SIZE * 2] = { 0 };
		memset(mix, 0, sizeof(mix));
		FxBus_process(bus, mix[0], mix[0] + 1, mix[1], mix[1] + 1, NULL, OUTPUT_DMA_SIZE);
		for(int i = 0; i < OUTPUT_DMA_SIZE * 2; i++) if(abs(mix[0][i]) > 1) loud = 1;
	}
	fail |= mfxCheck("claudia: a delay after it starts empty", !loud);
	//a frozen kit records first
	masterFx_set(MFX_CLAUDIA_FREEZE, 1);
	{
		const float param[4] = { .1f, .5f, .8f, 0 };
		claudia_init();
		double last = 0;
		for(int b = 0; b < 3000; b++)
		{
			int16_t in[OUTPUT_DMA_SIZE * 2]; int32_t out[OUTPUT_DMA_SIZE * 2] = { 0 };
			for(int i = 0; i < OUTPUT_DMA_SIZE; i++) in[2*i] = in[2*i+1] = b < 1100 ? (int16_t)(3000 * sin(2 * M_PI * 200 * (b * OUTPUT_DMA_SIZE + i) / REAL_FS)) : 0;
			claudia_process(param, in, out, 2);
			for(int i = 0; b > 2700 && i < OUTPUT_DMA_SIZE; i++) last += (double)out[2*i] * out[2*i];
		}
		fail |= mfxCheck("claudia: a kit saved with freeze records before it holds", last > 1e9);
	}
	//old kits with effect 5
	uint8_t engines[NUM_VOICE_SLOTS], block[KIT_BLOCK_SIZE], params[END_OF_SOUND_PARAMETERS] = { 0 };
	kitEngines_setStock(engines);
	const uint8_t size = kitEngines_encodeKit(engines, params, masterFx_defaults, block);
	params[PAR_FX_TYPE] = FX_CLAUDIA; kitEngines_convertFxType(block, size, params);
	const int kept = params[PAR_FX_TYPE] == FX_CLAUDIA;
	kitEngines_convertFxType(block, KIT_NO_CLAUDIA_SIZE, params);
	fail |= mfxCheck("claudia: stays in its kits, effect 5 of older ones is off", kept && params[PAR_FX_TYPE] == FX_OFF);
	mfxDefaults();
	printf(fail ? "CLAUDIA TEST FAILED\n" : "claudia test passed\n");
	return fail;
}
#endif
#define HAVE_PERF_FX	1
#endif

//1 = limiter, 0 = stock mix (OpenElixir-02 config "lim"); weak: older trees don't have it
extern uint8_t mixer_limiterOn __attribute__((weak));
//1 = wavetable rows by octave, 0 = stock rows (OpenElixir-02 config "wtf"); weak like above
extern uint8_t osc_wavetableOctaves __attribute__((weak));

//---------------------------------------------------------------- main
int main(int argc, char** argv)
{
	//--no-limiter: render with the stock mix (compare with trees before the 32-bit mix)
	//--octave-tables: wavetable rows by octave also below 440 Hz
	//--fx-wet: compare with trees before the voices' sends (0.7)
	while(argc >= 3 && (strcmp(argv[1], "--fx-wet") == 0 || strcmp(argv[1], "--no-limiter") == 0 || strcmp(argv[1], "--octave-tables") == 0))
	{
		if(strcmp(argv[1], "--fx-wet") == 0)
			fxWet = 1;
		if(strcmp(argv[1], "--no-limiter") == 0 && &mixer_limiterOn)
			mixer_limiterOn = 0;
		if(strcmp(argv[1], "--octave-tables") == 0 && &osc_wavetableOctaves)
			osc_wavetableOctaves = 1;
		argv++;
		argc--;
	}
#ifdef HAVE_VOICE_SLOTS
	if(argc == 2 && strcmp(argv[1], "--engines") == 0)
	{
		mapPeripherals();
		for(int i = 0; i < 6; i++) faders[i] = 1.f;
		setJackSwitches(0xf);
		soundengine_init();
		return engineTest();
	}
#ifdef HAVE_MASTER_FX
#ifdef HAVE_PERF_FX
	if(argc == 2 && strcmp(argv[1], "--perf-fx") == 0)
	{
		mapPeripherals();
		for(int i = 0; i < 6; i++) faders[i] = 1.f;
		setJackSwitches(0xf);
		soundengine_init();
		return perfFxTest();
	}
#endif
#if defined(HAVE_PERF_FX) && defined(CLAUDIA_PITCH_CENTER)
	if(argc == 2 && strcmp(argv[1], "--claudia") == 0)
	{
		mapPeripherals();
		for(int i = 0; i < 6; i++) faders[i] = 1.f;
		setJackSwitches(0xf);
		soundengine_init();
		return claudiaTest();
	}
#endif
	if(argc == 2 && strcmp(argv[1], "--master-fx") == 0)
	{
		mapPeripherals();
		for(int i = 0; i < 6; i++) faders[i] = 1.f;
		setJackSwitches(0xf);
		soundengine_init();
		return masterFxTest();
	}
#endif
#endif
	if(argc != 2)
	{
		fprintf(stderr, "usage: %s [--no-limiter] [--octave-tables] [--fx-wet] <output file> | --engines | --master-fx\n", argv[0]);
		return 2;
	}
	mapPeripherals();
	FILE* out = fopen(argv[1], "wb");
	if(!out)
	{
		perror(argv[1]);
		return 2;
	}

	for(int i = 0; i < 6; i++) faders[i] = 1.f;
	setJackSwitches(0xf);
	soundengine_init();

	int16_t output[OUTPUT_DMA_SIZE * 2];
	int16_t output2[OUTPUT_DMA_SIZE * 2];

	const uint32_t tables = tablesHash();
	for(int kit = 0; kit < NUM_KITS; kit++)
	{
		loadKit(kit);
		uint32_t hash = 2166136261u;
		for(int block = 0; block < BLOCKS_PER_KIT; block++)
		{
			//triggers: dense, every track, random notes and velocities
			for(uint8_t track = 0; track < 7; track++)
			{
				if(rnd(8) == 0)
				{
					voiceControl_noteOn(track, (uint8_t)(24 + rnd(72)), (uint8_t)(1 + rnd(127)));
				}
			}
			//parameter changes while voices sound (knob turns)
			if(kit > 0 && rnd(4) == 0)
			{
				uint16_t par;
				do { par = (uint16_t)rnd(END_OF_SOUND_PARAMETERS); } while(skipParam(par));
				sendParam(par, randomValue(par));
			}

			mixer_calcNextSampleBlock(output, output2);
			fwrite(output, sizeof(output), 1, out);
			fwrite(output2, sizeof(output2), 1, out);
			for(unsigned i = 0; i < sizeof(output) / 2; i++)
			{
				hash = (hash ^ (uint16_t)output[i]) * 16777619u;
				hash = (hash ^ (uint16_t)output2[i]) * 16777619u;
			}
		}
		printf("kit %2d %08x\n", kit, hash);
		if(tablesHash() != tables)
		{
			fprintf(stderr, "kit %d: constant tables in DTCM were overwritten (out-of-bounds write)\n", kit);
			return 3;
		}
	}
	fclose(out);
	return 0;
}
