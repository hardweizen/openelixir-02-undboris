/*
 * KitEngines.c
 *
 * Copyright (C) 2026 tunefish.at
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 */

#include "Preset/KitEngines.h"
#include "Preset/InitKit.h"
#include "menu/menu.h"
#include "Soundengine/MIDI/MidiMessages.h"
#include "frontPanelParser_ui.h"
#include "Preset/PresetManager.h"
#include "Soundengine/Sequencer/sequencer.h"
#include "Soundengine/DSPAudio/SlopeEg2.h"
#include "Soundengine/config.h"
#include "Soundengine/DSPAudio/mixer.h"
#include "Soundengine/FxBus.h"
#include <math.h>
#include <string.h>

uint8_t kitEngines[NUM_VOICE_SLOTS] = { ENGINE_DRUM, ENGINE_DRUM, ENGINE_DRUM, ENGINE_SNARE, ENGINE_CYMBAL, ENGINE_HIHAT };
uint8_t kitEngines_ram[NUM_KIT_SLOTS][NUM_VOICE_SLOTS];
uint8_t kitMasterFx_ram[NUM_KIT_SLOTS][NUM_MASTER_FX];

static const char kitEngines_signature[4] = { 'O', 'E', '0', '2' };
//---------------------------------------------------
void kitEngines_setStock(uint8_t* engines)
{
	for(uint8_t slot=0;slot<NUM_VOICE_SLOTS;slot++)
	{
		engines[slot] = slot_stockEngine(slot);
	}
}
//---------------------------------------------------
void kitEngines_init(void)
{
	kitEngines_setStock(kitEngines);
	for(uint8_t kit=0;kit<NUM_KIT_SLOTS;kit++)
	{
		kitEngines_setStock(kitEngines_ram[kit]);
		memcpy(kitMasterFx_ram[kit], masterFx_defaults, NUM_MASTER_FX);
	}
	memcpy(&activeParameters[PAR_RVB_SEND], masterFx_defaults, NUM_MASTER_FX);
}
//---------------------------------------------------
uint8_t kitEngines_encode(const uint8_t* engines, uint8_t* block)
{
	memcpy(block, kitEngines_signature, 4);
	block[4] = NUM_VOICE_SLOTS;
	memcpy(&block[5], engines, NUM_VOICE_SLOTS);
	return KIT_ENGINES_BLOCK_SIZE;
}
//---------------------------------------------------
void kitEngines_decode(const uint8_t* block, const uint16_t size, uint8_t* engines)
{
	kitEngines_setStock(engines);
	if(size < KIT_ENGINES_BLOCK_SIZE || memcmp(block, kitEngines_signature, 4) != 0 || block[4] < NUM_VOICE_SLOTS)
		return;
	for(uint8_t slot=0;slot<NUM_VOICE_SLOTS;slot++)
	{
		if(slot_isEngine(block[5+slot]))
			engines[slot] = block[5+slot];
		else if(block[5+slot] == ENGINE_REMOVED)
			engines[slot] = ENGINE_SINE;	//its settings: kitEngines_convertTrxBd
	}
}
//---------------------------------------------------
static uint8_t kitEngines_isPerfLfo(const uint8_t* params, const uint8_t lfo)
{
	return params[PAR_VOICE_LFO1+lfo] == LFO_VOICE_PERF && params[PAR_TARGET_LFO1+lfo] >= MOD_TARGET_PERF_START
		&& params[PAR_TARGET_LFO1+lfo] <= modTargetVoiceOffsets[LFO_VOICE_PERF-1].end;
}
//---------------------------------------------------
uint8_t kitEngines_encodeKit(const uint8_t* engines, const uint8_t* params, const uint8_t* masterFx, uint8_t* block)
{
	kitEngines_encode(engines, block);
	block[4] = KIT_BLOCK_SIZE - 5;
	memcpy(&block[KIT_PERF_BLOCK_SIZE], masterFx, NUM_MASTER_FX);
	for(uint8_t lfo=0;lfo<NUM_VOICE_SLOTS;lfo++)
	{
		block[5+NUM_VOICE_SLOTS+lfo] = kitEngines_isPerfLfo(params, lfo) ?
				(uint8_t)(params[PAR_TARGET_LFO1+lfo] - MOD_TARGET_PERF_START + 1) : 0;
	}
	return KIT_BLOCK_SIZE;
}
//---------------------------------------------------
//the settings of the removed engine trx-bd (drive, sweep decay, sweep, hold, click, decay) as those of
//the sine engine (harmonic, sweep decay, sweep, click, fold, sub, noise). A similar kick: the amp
//envelope takes over its own decay, drive and hold are left out
static void kitEngines_convertTrxBd(uint8_t* params, const uint8_t slot)
{
	uint8_t old[NUM_SLOT_ROLES];
	for(uint8_t role=0;role<NUM_SLOT_ROLES;role++)
	{
		old[role] = params[slot_rolePar[slot][role]] & 0x7f;
		params[slot_rolePar[slot][role]] = 0;
	}
	const long sweepDecay = lroundf(10.f * log2f(2.f * powf(125.f, old[1] / 127.f)));	//the same time
	params[slot_rolePar[slot][1]] = (uint8_t)sweepDecay;
	params[slot_rolePar[slot][2]] = old[2] > 100 ? 127 : (uint8_t)(old[2] * 5 / 4);		//(60 semitones, 48)
	params[slot_rolePar[slot][3]] = old[4];

	//2/3 of its decay time to -60 dB; an amp envelope that was shorter stays
	const float blocks = 0.667f * 0.04f * powf(75.f, old[5] / 127.f) * REAL_FS / OUTPUT_DMA_SIZE;
	uint8_t decay = 0;
	while(decay < 127 && slopeEg2_calcDecay(decay) * blocks > 1.)
		decay++;
	if(params[PAR_VELOD1 + 2*slot] > decay)
		params[PAR_VELOD1 + 2*slot] = decay;
	if(slot == NUM_VOICE_SLOTS-1 && params[PAR_VELOD6_OPEN] > decay)
		params[PAR_VELOD6_OPEN] = decay;
}
//---------------------------------------------------
void kitEngines_decodeKit(const uint8_t* block, const uint16_t size, uint8_t* engines, uint8_t* params)
{
	kitEngines_decode(block, size, engines);
	if(!params)
		return;
	if(size >= KIT_ENGINES_BLOCK_SIZE && memcmp(block, kitEngines_signature, 4) == 0 && block[4] >= NUM_VOICE_SLOTS)
	{
		for(uint8_t slot=0;slot<NUM_VOICE_SLOTS;slot++)
		{
			if(block[5+slot] == ENGINE_REMOVED)
				kitEngines_convertTrxBd(params, slot);
		}
	}
	const uint8_t numPerf = modTargetVoiceOffsets[LFO_VOICE_PERF-1].end - MOD_TARGET_PERF_START + 1;
	for(uint8_t lfo=0;lfo<NUM_VOICE_SLOTS;lfo++)
	{
		//no Perf group in the parameter bytes (only the block may set it)
		if(params[PAR_VOICE_LFO1+lfo] == LFO_VOICE_PERF || params[PAR_TARGET_LFO1+lfo] >= MOD_TARGET_PERF_START)
		{
			params[PAR_VOICE_LFO1+lfo] = lfo+1;
			params[PAR_TARGET_LFO1+lfo] = 0;
		}
		if(size >= KIT_PERF_BLOCK_SIZE && memcmp(block, kitEngines_signature, 4) == 0 && block[4] >= 2*NUM_VOICE_SLOTS)
		{
			const uint8_t perf = block[5+NUM_VOICE_SLOTS+lfo];
			if(perf >= 1 && perf <= numPerf)
			{
				params[PAR_VOICE_LFO1+lfo] = LFO_VOICE_PERF;
				params[PAR_TARGET_LFO1+lfo] = (uint8_t)(MOD_TARGET_PERF_START + perf - 1);
			}
		}
	}
}
//---------------------------------------------------
void kitEngines_decodeMasterFx(const uint8_t* block, const uint16_t size, uint8_t* masterFx)
{
	memcpy(masterFx, masterFx_defaults, NUM_MASTER_FX);
	if(size < KIT_MASTER_FX_V1_SIZE || memcmp(block, kitEngines_signature, 4) != 0 || block[4] < KIT_MASTER_FX_V1_SIZE - 5)
		return;
	//older versions have fewer values, the others keep their defaults
	const uint16_t used = size < block[4] + 5 ? size : block[4] + 5;
	uint8_t num = used < KIT_BLOCK_SIZE ? (uint8_t)(used - KIT_PERF_BLOCK_SIZE) : NUM_MASTER_FX;
	if(num == NUM_MASTER_FX_TEST14)
		num = MFX_EQ_LOW;
	const uint8_t isV1 = num == NUM_MASTER_FX_V1;
	for(uint8_t i=0;i<num;i++)
	{
		if(masterFx_isValid(i, block[KIT_PERF_BLOCK_SIZE+i]))
			masterFx[i] = block[KIT_PERF_BLOCK_SIZE+i];
	}
	if(isV1)
		masterFx_convertV1(masterFx);
	masterFx_convertRatioMix(masterFx);
}
//---------------------------------------------------
void kitEngines_convertDryWet(const uint8_t* block, const uint16_t size, uint8_t* params, uint8_t* masterFx)
{
	if(size > KIT_NO_SENDS_SIZE && memcmp(block, kitEngines_signature, 4) == 0 && block[4] > KIT_NO_SENDS_SIZE - 5)
		return;
	const uint8_t percent = params[PAR_FX_DRY_WET] > 100 ? 100 : params[PAR_FX_DRY_WET];
	const float wet = percent / 100.f;
	const uint8_t type = params[PAR_FX_TYPE];
	//always wet from now on, also for older firmware
	params[PAR_FX_DRY_WET] = 100;
	if(type == FX_OFF || type > FX_DELAY)
		return;		//was not used
	for(uint8_t slot=0;slot<NUM_VOICE_SLOTS;slot++)
	{
		if(params[PAR_AUDIO_OUT1+slot] != MIXER_ROUTING_FX_BUS)
			continue;
		//was: dry * (1 - wet) + effect * wet, both into the reverb. The volume becomes the larger one of
		//the two levels, as a send can't be louder than the voice: exact up to 50 % wet
		const float level = wet > 0.5f ? wet : 1.f - wet;
		params[PAR_VOL1+slot] = (uint8_t)lroundf((params[PAR_VOL1+slot] & 0x7f) * level);
		if(percent > 67)
			continue;
		//the FX bus' outputs: without the entry "FX bus"
		const uint8_t out = params[PAR_FX_ROUTING];
		params[PAR_AUDIO_OUT1+slot] = out < MIXER_ROUTING_FX_BUS ? out : out <= MIXER_ROUTING_FX_BUS + 2 ? out + 1 : MIXER_ROUTING_DAC1_STEREO;
		masterFx[MFX_SEND_FX1+slot] = (uint8_t)lroundf(127.f * sqrtf(wet / level));
		masterFx[MFX_SEND_RVB1+slot] = masterFx[MFX_RVB_SEND];
	}
}
//---------------------------------------------------
void kitEngines_convertUsbOutputs(uint8_t* params)
{
	//left, right, stereo
	static const uint8_t output[3] = { MIXER_ROUTING_DAC1_L, MIXER_ROUTING_DAC1_R, MIXER_ROUTING_DAC1_STEREO };
	for(uint8_t slot=0;slot<NUM_VOICE_SLOTS;slot++)
	{
		const uint8_t old = params[PAR_AUDIO_OUT1+slot] - MIXER_ROUTING_OLD_USB_L;
		if(old < 3)
			params[PAR_AUDIO_OUT1+slot] = output[old];
	}
	//the effect's list has no "FX bus"
	const uint8_t old = params[PAR_FX_ROUTING] - MIXER_ROUTING_FX_BUS;
	if(old < 3)
		params[PAR_FX_ROUTING] = output[old];
	//the effect "usb" (5) of a test version
	if(params[PAR_FX_TYPE] > FX_DELAY)
		params[PAR_FX_TYPE] = FX_OFF;
}
//---------------------------------------------------
void kitEngines_applyMasterFx(void)
{
	for(uint8_t i=0;i<NUM_MASTER_FX;i++)
	{
		masterFx_set(i, activeParameters[PAR_RVB_SEND+i]);
	}
}
//---------------------------------------------------
void kitEngines_stockLfoTargets(uint8_t* params)
{
	for(uint8_t lfo=0;lfo<NUM_VOICE_SLOTS;lfo++)
	{
		if(params[PAR_VOICE_LFO1+lfo] == LFO_VOICE_PERF || params[PAR_TARGET_LFO1+lfo] >= MOD_TARGET_PERF_START)
		{
			params[PAR_VOICE_LFO1+lfo] = lfo+1;
			params[PAR_TARGET_LFO1+lfo] = 0;
		}
	}
}
//---------------------------------------------------
//Modal: Drum 1's page without the oscillator waveform and PWM (no oscillator is played)
static const uint8_t kitEngines_modalHidden[] = { PAR_OSC_WAVE_DRUM1, PAR_PWM_1 };
//filter open. The string has its own envelope: amp envelope open. The others run until the amp
//envelope closes
static const uint8_t kitEngines_stringInit[][2] = { { PAR_COARSE1, 48 }, { PAR_VELOA1, 0 }, { PAR_VELOD1, 127 },
		{ PAR_FILTER_FREQ_1, 127 }, { PAR_RESO_1, 0 }, { PAR_TRANS1_VOL, 0 } };
static const uint8_t kitEngines_particleInit[][2] = { { PAR_COARSE1, 72 }, { PAR_VELOA1, 0 }, { PAR_VELOD1, 25 },
		{ PAR_VOL_SLOPE1, 64 }, { PAR_FILTER_FREQ_1, 127 }, { PAR_RESO_1, 0 }, { PAR_TRANS1_VOL, 0 } };
static const uint8_t kitEngines_sineInit[][2] = { { PAR_COARSE1, 33 }, { PAR_VELOA1, 0 }, { PAR_VELOD1, 14 },
		{ PAR_FILTER_FREQ_1, 127 }, { PAR_RESO_1, 0 }, { PAR_TRANS1_VOL, 0 } };
static const uint8_t kitEngines_fmInit[][2] = { { PAR_COARSE1, 48 }, { PAR_VELOA1, 0 }, { PAR_VELOD1, 25 },
		{ PAR_FILTER_FREQ_1, 127 }, { PAR_RESO_1, 0 }, { PAR_TRANS1_VOL, 0 } };
//a bass: low-pass LP2, half closed
static const uint8_t kitEngines_vaInit[][2] = { { PAR_COARSE1, 36 }, { PAR_VELOA1, 0 }, { PAR_VELOD1, 25 },
		{ PAR_FILTER_TYPE_1, FILTER_NAIVE_2_POLE-1 }, { PAR_FILTER_FREQ_1, 45 }, { PAR_RESO_1, 50 }, { PAR_TRANS1_VOL, 0 } };
//Midi: no parameter without a function in the lists of modulation targets
static const uint8_t kitEngines_midiHidden[] = { PAR_OSC_WAVE_DRUM1, PAR_VOLUME_MOD_ON_OFF1 };
static const uint8_t kitEngines_midiInit[][2] = { { PAR_COARSE1, 60 }, { PAR_VOL1, 127 }, { PAR_PAN1, 63 }, { PAR_VELOD1, MIDI_GATE_INIT },
		{ PAR_VELOA1, MIDI_CC_ATTACK_INIT }, { PAR_VOL_SLOPE1, MIDI_CC_INIT }, { PAR_FINE1, MIDI_CC_INIT }, { PAR_PWM_1, MIDI_CC_INIT },
		{ PAR_DRIVE1, 0 }, { PAR_VOICE_DECIMATION1, 127 }, { PAR_TRANS1_WAVE, MIDI_CC_INIT }, { PAR_FILTER_TYPE_1, MIDI_CC_INIT }, { PAR_TRANS1_VOL, MIDI_CC_INIT }, { PAR_TRANS1_FREQ, MIDI_CC_INIT },
		{ PAR_FILTER_FREQ_1, MIDI_CC_CUTOFF_INIT }, { PAR_RESO_1, MIDI_CC_RESO_INIT }, { PAR_FILTER_DRIVE_1, MIDI_CC_MOD_INIT } };
//a file as it was recorded, to its end: no filter, stream also without drive
#define SAMPLE_INIT { PAR_COARSE1, SHARD_SAMPLE_NOTE }, { PAR_VELOA1, 0 }, { PAR_VELOD1, 127 }, { PAR_FILTER_TYPE_1, FILTER_OFF-1 }, \
		{ PAR_FILTER_FREQ_1, 127 }, { PAR_RESO_1, 0 }, { PAR_TRANS1_VOL, 0 }
static const uint8_t kitEngines_wavetableInit[][2] = { SAMPLE_INIT };
static const uint8_t kitEngines_streamInit[][2] = { SAMPLE_INIT, { PAR_DRIVE1, 0 } };
#define ENGINE_INIT(table)	.numInit = sizeof(table)/2, .init = table
//order of enum VoiceEngine
const KitEngineInfo kitEngines_info[NUM_ENGINES] =
{
	{ .name = "drum",	.shortName = "drm",	.stockSlot = 0 },
	{ .name = "snare",	.shortName = "snr",	.stockSlot = 3 },
	{ .name = "cymbal",	.shortName = "cym",	.stockSlot = 4 },
	{ .name = "hi-hat",	.shortName = "hht",	.stockSlot = 5 },
	{
		.name = "modal", .shortName = "mdl", .stockSlot = ENGINE_NO_STOCK_SLOT, .templateSlot = 0,
		//exciter, damping, structure, brightness, position, hardness, partials
		.roleText = { TEXT_MODAL_EXCITER, TEXT_MODAL_DAMPING, TEXT_MODAL_STRUCTURE, TEXT_MODAL_BRIGHTNESS,
				TEXT_MODAL_POSITION, TEXT_MODAL_HARDNESS, TEXT_MODAL_PARTIALS },
		.roleDtype = { DTYPE_MENU | (MENU_MODAL_EXCITER<<8), DTYPE_0B127, DTYPE_0B127, DTYPE_0B127,
				DTYPE_0B127, DTYPE_0B127, DTYPE_MENU | (MENU_MODAL_PARTIALS<<8) },
		.roleInit = { MODAL_EXC_MALLET, 64, 0, 64, 40, 64, 2 },	//mallet, 16 partials
		.numHidden = sizeof(kitEngines_modalHidden), .hidden = kitEngines_modalHidden,
	},
	{
		.name = "string", .shortName = "str", .stockSlot = ENGINE_NO_STOCK_SLOT, .templateSlot = 0,
		//-, damping, structure, brightness, exciter level
		.roleText = { TEXT_EMPTY, TEXT_STRING_DAMPING, TEXT_STRING_STRUCTURE, TEXT_STRING_BRIGHTNESS,
				TEXT_STRING_EXCITER, TEXT_EMPTY, TEXT_EMPTY },
		.roleDtype = { DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127 },
		.roleInit = { 0, 70, 64, 80, 0, 0, 0 },
		.numHidden = sizeof(kitEngines_modalHidden), .hidden = kitEngines_modalHidden,
		ENGINE_INIT(kitEngines_stringInit),
	},
	{
		.name = "particle", .shortName = "prt", .stockSlot = ENGINE_NO_STOCK_SLOT, .templateSlot = 0,
		//-, resonance/diffusion, spread, density
		.roleText = { TEXT_EMPTY, TEXT_PARTICLE_RESO, TEXT_PARTICLE_SPREAD, TEXT_PARTICLE_DENSITY,
				TEXT_EMPTY, TEXT_EMPTY, TEXT_EMPTY },
		.roleDtype = { DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127 },
		.roleInit = { 0, 64, 40, 64, 0, 0, 0 },
		.numHidden = sizeof(kitEngines_modalHidden), .hidden = kitEngines_modalHidden,
		ENGINE_INIT(kitEngines_particleInit),
	},
	{ .name = "", .shortName = "", .stockSlot = 0 },	//ENGINE_REMOVED, never used
	{
		.name = "sine", .shortName = "sin", .stockSlot = ENGINE_NO_STOCK_SLOT, .templateSlot = 0,
		//harmonic, sweep decay, sweep, click, fold, sub, noise
		.roleText = { TEXT_SINE_HARMONIC, TEXT_SINE_SWEEP_DECAY, TEXT_SINE_SWEEP, TEXT_SINE_CLICK, TEXT_SINE_FOLD,
				TEXT_SINE_SUB, TEXT_SINE_NOISE },
		.roleDtype = { DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127 },
		.roleInit = { 0, 60, 60, 30, 0, 0, 0 },	//a kick
		.numHidden = sizeof(kitEngines_modalHidden), .hidden = kitEngines_modalHidden,
		ENGINE_INIT(kitEngines_sineInit),
	},
	{
		.name = "fm", .shortName = "fm ", .stockSlot = ENGINE_NO_STOCK_SLOT, .templateSlot = 0,
		//ratio 2, depth 1, tone, feedback 1, ratio 1, fine 1, depth 2
		.roleText = { TEXT_FM_RATIO2, TEXT_FM_DEPTH1, TEXT_FM_TONE, TEXT_FM_FEEDBACK1, TEXT_FM_RATIO1,
				TEXT_FM_FINE1, TEXT_FM_DEPTH2 },
		.roleDtype = { DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127 },
		.roleInit = { 101, 88, 100, 0, 80, 64, 30 },
		.numHidden = sizeof(kitEngines_modalHidden), .hidden = kitEngines_modalHidden,
		ENGINE_INIT(kitEngines_fmInit),
	},
	{
		.name = "VA", .shortName = "VA ", .stockSlot = ENGINE_NO_STOCK_SLOT, .templateSlot = 0,
		//detune, filter envelope decay, its amount, glide, shape, pulse width, sub
		.roleText = { TEXT_VA_DETUNE, TEXT_VA_ENV_DECAY, TEXT_VA_ENV_AMOUNT, TEXT_VA_GLIDE, TEXT_VA_SHAPE,
				TEXT_VA_WIDTH, TEXT_VA_SUB },
		.roleDtype = { DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127 },
		.roleInit = { 0, 55, 50, 0, 64, 0, 50 },	//saw and sub
		.numHidden = sizeof(kitEngines_modalHidden), .hidden = kitEngines_modalHidden,
		ENGINE_INIT(kitEngines_vaInit),
	},
	{ .name = "", .shortName = "", .stockSlot = 0 },	//ENGINE_RESERVED, never used
	{
		.name = "midi", .shortName = "mid", .stockSlot = ENGINE_NO_STOCK_SLOT, .templateSlot = 0,
		//CCs (MidiVoice.h) and MIDI_ROLE_INPUT; its pages: midiPages (menuPages.h)
		.roleText = { TEXT_MIDI_SUSTAIN, TEXT_MIDI_RELEASE, TEXT_MIDI_CC16, TEXT_MIDI_CC17, TEXT_MIDI_INPUT,
				TEXT_MIDI_CC18, TEXT_MIDI_CC19 },
		.roleDtype = { DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_0B127, DTYPE_MENU | (MENU_MIDI_INPUT<<8), DTYPE_0B127, DTYPE_0B127 },
		.roleInit = { MIDI_CC_INIT, MIDI_CC_INIT, MIDI_CC_INIT, MIDI_CC_INIT, MIDI_INPUT_OFF, MIDI_CC_INIT, MIDI_CC_INIT },
		.numHidden = sizeof(kitEngines_midiHidden), .hidden = kitEngines_midiHidden,
		ENGINE_INIT(kitEngines_midiInit),
	},
	{
		.name = "stream", .shortName = "stm", .stockSlot = ENGINE_NO_STOCK_SLOT, .templateSlot = 0,
		//-, file, loop, trigger, start, length, folder (SAMPLE_ROLE_...); its pages: streamPages (menuPages.h)
		.roleText = { TEXT_EMPTY, TEXT_SAMPLE_NUMBER, TEXT_SAMPLE_LOOP, TEXT_SAMPLE_TRIGGER, TEXT_SAMPLE_START, TEXT_SAMPLE_LENGTH, TEXT_EMPTY },
		.roleDtype = { DTYPE_0B127, DTYPE_0B127, DTYPE_ON_OFF, DTYPE_MENU | (MENU_SAMPLE_TRIGGER<<8), DTYPE_0B127, DTYPE_MENU | (MENU_SAMPLE_LENGTH<<8), DTYPE_0B127 },
		.roleInit = { 0, 0, 0, SAMPLE_TRIGGER_NEW, 0, 0, 0 },
		.numHidden = sizeof(kitEngines_modalHidden), .hidden = kitEngines_modalHidden,
		ENGINE_INIT(kitEngines_streamInit),
	},
	{
		.name = "wavetable", .shortName = "wtb", .stockSlot = ENGINE_NO_STOCK_SLOT, .templateSlot = 0,
		//-, file, sub octave, position, wave of the sub octave, length of the window (WAVETABLE_ROLE_...); its pages: wavetableOscPage, streamPages (menuPages.h)
		.roleText = { TEXT_EMPTY, TEXT_WAVETABLE_NUMBER, TEXT_WAVETABLE_SUB, TEXT_WAVETABLE_POSITION, TEXT_WAVETABLE_SHAPE, TEXT_WAVETABLE_LENGTH, TEXT_EMPTY },
		.roleDtype = { DTYPE_0B127, DTYPE_MENU | (MENU_WAVETABLE_NUMBER<<8), DTYPE_0B127, DTYPE_0B127, DTYPE_MENU | (MENU_WAVETABLE_SHAPE<<8), DTYPE_MENU | (MENU_WAVETABLE_LENGTH<<8), DTYPE_0B127 },
		.roleInit = { 0, 0, 0, 0, 0, 3, 0 },	//window: 2048 samples
		.numHidden = sizeof(kitEngines_modalHidden), .hidden = kitEngines_modalHidden,
		ENGINE_INIT(kitEngines_wavetableInit),
	},
};
//---------------------------------------------------
uint8_t kitEngines_pageSlot(const uint8_t engine)
{
	if(engine >= NUM_ENGINES)
		return 0;
	const KitEngineInfo* info = &kitEngines_info[engine];
	return info->stockSlot != ENGINE_NO_STOCK_SLOT ? info->stockSlot : info->templateSlot;
}
//---------------------------------------------------
static uint8_t kitEngines_isRolePar(const uint8_t slot, const uint16_t par)
{
	for(uint8_t role=0;role<NUM_SLOT_ROLES;role++)
	{
		if(slot_rolePar[slot][role] == par)
			return 1;
	}
	return 0;
}
//---------------------------------------------------
uint8_t kitEngines_rolePar2Slot(const uint16_t par)
{
	for(uint8_t slot=0;slot<NUM_VOICE_SLOTS;slot++)
	{
		if(kitEngines_isRolePar(slot, par))
			return slot;
	}
	return NUM_VOICE_SLOTS;
}
//---------------------------------------------------
static void kitEngines_sendPar(const uint8_t par)
{
	if(par < 128)
		frontPanel_sendData(MIDI_CC, par, activeParameters[par]);
	else
		frontPanel_sendData(CC_2, (uint8_t)(par-128), activeParameters[par]);
}
//---------------------------------------------------
#define NUM_PER_SLOT_GROUPS	21
#define NUM_SLOT_PARAMS		(6 + NUM_PER_SLOT_GROUPS + NUM_SLOT_ROLES)
//The sound parameters of a slot, in the same order for every slot (entry i has
//the same function in all slots). Slot 6 additionally has decay B.
static void kitEngines_slotParams(const uint8_t slot, uint8_t* list)
{
	static const uint8_t oscWave[NUM_VOICE_SLOTS] = { PAR_OSC_WAVE_DRUM1, PAR_OSC_WAVE_DRUM2, PAR_OSC_WAVE_DRUM3, PAR_OSC_WAVE_SNARE, PAR_WAVE1_CYM, PAR_WAVE1_HH };
	static const uint8_t pan[NUM_VOICE_SLOTS] = { PAR_PAN1, PAR_PAN2, PAR_PAN3, PAR_PAN4, PAR_PAN5, PAR_PAN6 };
	//parameter groups with one parameter per slot in slot order
	static const uint8_t perSlot[NUM_PER_SLOT_GROUPS] =
	{
		PAR_FILTER_FREQ_1, PAR_RESO_1, PAR_VOL_SLOPE1, PAR_VOL1, PAR_DRIVE1, PAR_FILTER_DRIVE_1,
		PAR_FILTER_TYPE_1, PAR_VOLUME_MOD_ON_OFF1, PAR_TRANS1_VOL, PAR_TRANS1_WAVE, PAR_TRANS1_FREQ, PAR_PWM_1,
		PAR_VOICE_DECIMATION1, PAR_AUDIO_OUT1, PAR_VELO_MOD_AMT_1,
		PAR_FREQ_LFO1, PAR_AMOUNT_LFO1, PAR_WAVE_LFO1, PAR_RETRIGGER_LFO1, PAR_SYNC_LFO1, PAR_OFFSET_LFO1,
	};
	uint8_t n = 0;
	list[n++] = oscWave[slot];
	list[n++] = PAR_COARSE1 + 2*slot;
	list[n++] = PAR_FINE1 + 2*slot;
	list[n++] = PAR_VELOA1 + 2*slot;
	list[n++] = PAR_VELOD1 + 2*slot;
	list[n++] = pan[slot];
	for(uint8_t i=0;i<NUM_PER_SLOT_GROUPS;i++)
	{
		list[n++] = perSlot[i] + slot;
	}
	for(uint8_t role=0;role<NUM_SLOT_ROLES;role++)
	{
		list[n++] = slot_rolePar[slot][role];
	}
}
//---------------------------------------------------
//parameters of a slot that are not in kitEngines_slotParams(), with one entry per slot
static const uint8_t kitEngines_extraParams[] = { PAR_VEL_DEST_1, PAR_VOICE_LFO1, PAR_TARGET_LFO1 };
//---------------------------------------------------
uint8_t kitEngines_slotOfParam(const uint16_t par)
{
	if(par == PAR_VELOD6_OPEN)
		return NUM_VOICE_SLOTS-1;
	uint8_t list[NUM_SLOT_PARAMS];
	for(uint8_t slot=0;slot<NUM_VOICE_SLOTS;slot++)
	{
		for(uint8_t i=0;i<sizeof(kitEngines_extraParams);i++)
		{
			if(par == kitEngines_extraParams[i] + slot)
				return slot;
		}
		kitEngines_slotParams(slot, list);
		for(uint8_t i=0;i<NUM_SLOT_PARAMS;i++)
		{
			if(list[i] == par)
				return slot;
		}
	}
	return NUM_VOICE_SLOTS;
}
//---------------------------------------------------
uint16_t kitEngines_mapParam(uint16_t par, const uint8_t fromSlot, const uint8_t toSlot)
{
	if(fromSlot == toSlot)
		return par;
	if(par == PAR_VELOD6_OPEN && fromSlot == NUM_VOICE_SLOTS-1)
		par = PAR_VELOD6_CLOSED;
	for(uint8_t i=0;i<sizeof(kitEngines_extraParams);i++)
	{
		if(par == kitEngines_extraParams[i] + fromSlot)
			return kitEngines_extraParams[i] + toSlot;
	}
	uint8_t from[NUM_SLOT_PARAMS], to[NUM_SLOT_PARAMS];
	kitEngines_slotParams(fromSlot, from);
	kitEngines_slotParams(toSlot, to);
	for(uint8_t i=0;i<NUM_SLOT_PARAMS;i++)
	{
		if(from[i] == par)
			return to[i];
	}
	return par;
}
//---------------------------------------------------
//some slot runs an engine without a stock slot (otherwise nothing is custom: quick exit)
static uint8_t kitEngines_anyCustom(void)
{
	for(uint8_t slot=0;slot<NUM_VOICE_SLOTS;slot++)
	{
		if(kitEngines[slot] < NUM_ENGINES && kitEngines_info[kitEngines[slot]].stockSlot == ENGINE_NO_STOCK_SLOT)
			return 1;
	}
	return 0;
}
//---------------------------------------------------
uint8_t kitEngines_customRole(const uint16_t par, uint8_t* engine)
{
	if(!kitEngines_anyCustom())
		return NUM_SLOT_ROLES;
	const uint8_t slot = kitEngines_rolePar2Slot(par);
	if(slot >= NUM_VOICE_SLOTS || kitEngines[slot] >= NUM_ENGINES
			|| kitEngines_info[kitEngines[slot]].stockSlot != ENGINE_NO_STOCK_SLOT)
		return NUM_SLOT_ROLES;
	*engine = kitEngines[slot];
	for(uint8_t role=0;role<NUM_SLOT_ROLES;role++)
	{
		if(slot_rolePar[slot][role] == par)
			return role;
	}
	return NUM_SLOT_ROLES;
}
//---------------------------------------------------
static uint8_t kitEngines_inHidden(const KitEngineInfo* info, const uint16_t par)
{
	for(uint8_t i=0;i<info->numHidden;i++)
	{
		if(info->hidden[i] == par)
			return 1;
	}
	return 0;
}
//---------------------------------------------------
uint8_t kitEngines_isHiddenParam(const uint16_t par)
{
	if(!kitEngines_anyCustom())
		return 0;
	const uint8_t slot = kitEngines_slotOfParam(par);
	if(slot >= NUM_VOICE_SLOTS || kitEngines[slot] >= NUM_ENGINES)
		return 0;
	const KitEngineInfo* info = &kitEngines_info[kitEngines[slot]];
	if(info->stockSlot != ENGINE_NO_STOCK_SLOT)
		return 0;
	return kitEngines_inHidden(info, kitEngines_mapParam(par, slot, info->templateSlot));
}
//---------------------------------------------------
uint8_t kitEngines_midiSetting(const uint16_t par)
{
	uint8_t slot = 0;
	const uint8_t setting = midiVoice_setting(par, &slot);
	return setting < NUM_MIDI_SETTINGS && kitEngines[slot] == ENGINE_MIDI ? setting : MIDI_SETTING_NONE;
}
//---------------------------------------------------
uint8_t kitEngines_midiText(const uint8_t setting)
{
	static const uint8_t text[NUM_MIDI_SETTINGS] = { TEXT_MIDI_ATTACK, TEXT_MIDI_DECAY, TEXT_MIDI_SUSTAIN, TEXT_MIDI_RELEASE,
			TEXT_MIDI_CC16, TEXT_MIDI_CC17, TEXT_MIDI_CC18, TEXT_MIDI_CC19, TEXT_MIDI_CC20, TEXT_MIDI_CC21, TEXT_MIDI_CC22, TEXT_MIDI_CC23,
			TEXT_MIDI_CC24, TEXT_MIDI_CC25, TEXT_MIDI_CUTOFF, TEXT_MIDI_RESO, TEXT_MIDI_MOD, TEXT_MIDI_GATE, TEXT_MIDI_GATE };
	return text[setting];
}
//---------------------------------------------------
uint16_t kitEngines_templatePar(const uint8_t engine, const uint16_t par, uint8_t* text)
{
	const KitEngineInfo* info = &kitEngines_info[engine];
	if(info->stockSlot != ENGINE_NO_STOCK_SLOT)
		return par;
	if(kitEngines_inHidden(info, par))
	{
		*text = TEXT_EMPTY;
		return PAR_NONE;
	}
	for(uint8_t role=0;role<NUM_SLOT_ROLES;role++)
	{
		if(slot_rolePar[info->templateSlot][role] == par)
		{
			*text = info->roleText[role];
			return info->roleText[role] == TEXT_EMPTY ? PAR_NONE : par;
		}
	}
	return par;
}
//---------------------------------------------------
static uint8_t kitEngines_initValue(const uint8_t par)
{
	return par < INIT_KIT_SIZE - 8 ? initKit[8 + par] : 0;
}
//---------------------------------------------------
//default of a common parameter (par: of the engine's stock or template slot)
static uint8_t kitEngines_engineInitValue(const KitEngineInfo* info, const uint8_t par)
{
	for(uint8_t i=0;i<info->numInit;i++)
	{
		if(info->init[i][0] == par)
			return info->init[i][1];
	}
	return kitEngines_initValue(par);
}
//---------------------------------------------------
//send a mod target (index into modTargets) of a voice's LFO or velocity modulation
static void kitEngines_sendTarget(const uint8_t status, const uint8_t voice, const uint8_t target)
{
	const uint8_t par = (uint8_t)modTargets[target].param;
	frontPanel_sendData(status, (uint8_t)(((par&0x80)>>7) | (voice<<1)), par&0x7f);
}
//---------------------------------------------------
static void kitEngines_setTarget(const uint8_t par, const uint8_t status, const uint8_t voice, const uint8_t target)
{
	activeParameters[par] = target;
	kitEngines_sendTarget(status, voice, target);
}
//---------------------------------------------------
//after the engine of a slot changed: modulation of its engine specific
//parameters by the other voices and step automation of them would now change
//a different setting, turn it off
static void kitEngines_turnOffRoleModulation(const uint8_t slot)
{
	for(uint8_t i=0;i<NUM_VOICE_SLOTS;i++)
	{
		if(i == slot)
			continue;
		if(kitEngines_isRolePar(slot, modTargets[activeParameters[PAR_TARGET_LFO1+i]].param))
		{
			kitEngines_setTarget(PAR_TARGET_LFO1+i, CC_LFO_TARGET, i, 0);
		}
		if(kitEngines_isRolePar(slot, modTargets[activeParameters[PAR_VEL_DEST_1+i]].param))
		{
			kitEngines_setTarget(PAR_VEL_DEST_1+i, CC_VELO_TARGET, i, 0);
		}
	}

	//all steps at once hold up the audio: the parameters are looked up in a table, by their stored number
	uint8_t isRole[256];
	for(uint16_t i=0;i<256;i++)
		isRole[i] = kitEngines_isRolePar(slot, seq_automationTarget((uint8_t)i));
	Step* st = &seq_patternSet.seq_subStepPattern[0][0][0];
	for(uint32_t i=0;i<NUM_PATTERN*NUM_TRACKS*NUM_STEPS;i++,st++)
	{
		if(isRole[st->param1Nr])
		{
			st->param1Nr = NO_AUTOMATION;
			st->param1Val = 0;
		}
		if(isRole[st->param2Nr])
		{
			st->param2Nr = NO_AUTOMATION;
			st->param2Val = 0;
		}
	}
}
//---------------------------------------------------
//the slot's parameters in activeParameters are set: send them to the sound engine
static void kitEngines_sendSlot(const uint8_t slot, const uint8_t* list)
{
	//autosave (tmp.snd) like any other kit edit
	preset_touchTimer(PRESET_KIT_TIMER);

	for(uint8_t i=0;i<NUM_SLOT_PARAMS;i++)
	{
		kitEngines_sendPar(list[i]);
	}
	if(slot == NUM_VOICE_SLOTS-1)
	{
		kitEngines_sendPar(PAR_VELOD6_OPEN);
	}
	menu_repaint();
}
//---------------------------------------------------
void kitEngines_assign(const uint8_t slot, const uint8_t engine)
{
	if(slot >= NUM_VOICE_SLOTS || !slot_isEngine(engine) || kitEngines[slot] == engine)
		return;

	kitEngines[slot] = engine;
	slot_setEngine(slot, engine);
	menu_updateVoicePages();

	//every sound parameter of the slot starts from the new engine's defaults:
	//the values of the engine's stock (or template) slot in the init kit, the role
	//parameters of an engine without stock slot from its description
	uint8_t list[NUM_SLOT_PARAMS], stockList[NUM_SLOT_PARAMS];
	const uint8_t stockSlot = kitEngines_pageSlot(engine);
	const KitEngineInfo* info = &kitEngines_info[engine];
	kitEngines_slotParams(slot, list);
	kitEngines_slotParams(stockSlot, stockList);
	for(uint8_t i=0;i<NUM_SLOT_PARAMS;i++)
	{
		const uint8_t role = (uint8_t)(i - (NUM_SLOT_PARAMS - NUM_SLOT_ROLES));
		//the output is where the voice goes, not how the engine sounds: it stays
		if(list[i] == PAR_AUDIO_OUT1 + slot)
			continue;
		if(info->stockSlot == ENGINE_NO_STOCK_SLOT && i >= NUM_SLOT_PARAMS - NUM_SLOT_ROLES)
			activeParameters[list[i]] = info->roleInit[role];
		else
			activeParameters[list[i]] = kitEngines_engineInitValue(info, stockList[i]);
	}
	if(slot == NUM_VOICE_SLOTS-1)
	{
		//decay B: the hi-hat's own, otherwise the same as decay A
		activeParameters[PAR_VELOD6_OPEN] = kitEngines_engineInitValue(info, stockSlot == slot ? PAR_VELOD6_OPEN : PAR_VELOD1 + 2*stockSlot);
	}

	//the slot's own LFO and velocity modulation start off (copied targets would
	//point at the stock slot's voice); the LFO's voice is the slot itself
	activeParameters[PAR_VOICE_LFO1+slot] = slot+1;
	kitEngines_setTarget(PAR_TARGET_LFO1+slot, CC_LFO_TARGET, slot, 0);
	kitEngines_setTarget(PAR_VEL_DEST_1+slot, CC_VELO_TARGET, slot, 0);

	kitEngines_turnOffRoleModulation(slot);

	//the voice was re-initialized: send all its parameters
	kitEngines_sendSlot(slot, list);
}
//---------------------------------------------------
void kitEngines_loadVoice(const uint8_t slot, const uint8_t engine, const uint8_t* kit, const uint8_t* masterFx)
{
	if(slot >= NUM_VOICE_SLOTS || !slot_isEngine(engine))
		return;

	const uint8_t engineChanged = kitEngines[slot] != engine;
	kitEngines[slot] = engine;
	slot_setEngine(slot, engine);
	menu_updateVoicePages();

	//the same slot of the other kit: the parameters have the same numbers
	uint8_t list[NUM_SLOT_PARAMS];
	kitEngines_slotParams(slot, list);
	for(uint8_t i=0;i<NUM_SLOT_PARAMS;i++)
	{
		activeParameters[list[i]] = kit[list[i]];
	}
	if(slot == NUM_VOICE_SLOTS-1)
	{
		activeParameters[PAR_VELOD6_OPEN] = kit[PAR_VELOD6_OPEN];
	}
	//its sends, like its output
	activeParameters[PAR_SEND_FX1+slot] = masterFx[MFX_SEND_FX1+slot];
	activeParameters[PAR_SEND_RVB1+slot] = masterFx[MFX_SEND_RVB1+slot];
	masterFx_set(MFX_SEND_FX1+slot, masterFx[MFX_SEND_FX1+slot]);
	masterFx_set(MFX_SEND_RVB1+slot, masterFx[MFX_SEND_RVB1+slot]);

	//velocity modulation always targets the voice itself; the LFO only if it
	//did so in the other kit (a target in another voice of that kit would
	//modulate an unrelated voice here) or targets the Perf group (the whole unit)
	kitEngines_setTarget(PAR_VEL_DEST_1+slot, CC_VELO_TARGET, slot, kit[PAR_VEL_DEST_1+slot]);
	const uint8_t lfoOnItself = kit[PAR_VOICE_LFO1+slot] == slot+1;
	const uint8_t lfoOnPerf = kitEngines_isPerfLfo(kit, slot);
	activeParameters[PAR_VOICE_LFO1+slot] = lfoOnPerf ? LFO_VOICE_PERF : slot+1;
	kitEngines_setTarget(PAR_TARGET_LFO1+slot, CC_LFO_TARGET, slot, (lfoOnItself || lfoOnPerf) ? kit[PAR_TARGET_LFO1+slot] : 0);

	if(engineChanged)
	{
		kitEngines_turnOffRoleModulation(slot);
	}

	kitEngines_sendSlot(slot, list);
}
//---------------------------------------------------
void kitEngines_apply(void)
{
	for(uint8_t slot=0;slot<NUM_VOICE_SLOTS;slot++)
	{
		slot_setEngine(slot, kitEngines[slot]);
	}
	menu_updateVoicePages();
}
