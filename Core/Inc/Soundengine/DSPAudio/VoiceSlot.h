/*
 * VoiceSlot.h
 *
 * Copyright (C) 2026 tunefish.at
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * The 6 voice slots. Each slot holds one voice of any engine (drum, snare,
 * cymbal, hi-hat, modal, string, particle, sine, fm, va, midi) in a union; the fields all engines share (VoiceCommon) are
 * at the same place whatever engine the slot runs. Tracks 1-6 trigger slots
 * 1-6, track 7 is the second trigger of slot 6 with its own amp decay.
 */

#ifndef VOICESLOT_H_
#define VOICESLOT_H_

#include "Soundengine/DSPAudio/VoiceCommon.h"
#include "Soundengine/DSPAudio/DrumVoice.h"
#include "Soundengine/DSPAudio/Snare.h"
#include "Soundengine/DSPAudio/CymbalVoice.h"
#include "Soundengine/DSPAudio/HiHat.h"
#include "Soundengine/DSPAudio/ModalVoice.h"
#include "Soundengine/DSPAudio/ShardVoice.h"
#include "Soundengine/DSPAudio/MidiVoice.h"
#include "Parameters.h"

#define NUM_VOICE_SLOTS	6
#define NUM_SLOT_ROLES	7

//engine numbers are stored in kits and sent via MIDI: never change them
enum VoiceEngine
{
	ENGINE_DRUM		= 0,
	ENGINE_SNARE	= 1,
	ENGINE_CYMBAL	= 2,
	ENGINE_HIHAT	= 3,
	ENGINE_MODAL	= 4,	//OpenElixir-02: struck resonator, no stock slot
	ENGINE_STRING	= 5,	//from SHARD-02 (ShardVoice.h), no stock slots
	ENGINE_PARTICLE	= 6,
	ENGINE_REMOVED	= 7,	//trx-bd (undboris 0.3 and 0.4): kits load it as sine
	ENGINE_SINE		= 8,	//from MONO2K (SineFm.h), no stock slots
	ENGINE_FM		= 9,
	ENGINE_VA		= 10,	//from Plaits (VaEngine.h), no stock slots
	ENGINE_RESERVED	= 11,	//in use on a development branch: not known here
	ENGINE_MIDI		= 12,	//plays an external instrument (MidiVoice.h), no stock slots
	ENGINE_STREAM	= 13,	//plays a file from the card (SampleSource.h), no stock slots, one slot at a time
	ENGINE_WAVETABLE	= 14,	//plays a wavetable from the flash (WavetableSource.h), no stock slots
	NUM_ENGINES
};
#define HAVE_ENGINE_SHARD	1
#define HAVE_ENGINE_SINEFM	1
#define HAVE_ENGINE_VA	1
#define HAVE_ENGINE_MIDI	1
#define HAVE_ENGINE_STREAM	1
#define HAVE_ENGINE_WAVETABLE	1
static inline uint8_t slot_isEngine(const uint8_t engine)
{
	return engine < NUM_ENGINES && engine != ENGINE_REMOVED && engine != ENGINE_RESERVED;
}
#define HAVE_ENGINE_MODAL	1	//(for the host tests, which also build older trees)

typedef struct
{
	union
	{
		VoiceCommon	c;		//the fields of every engine
		DrumVoice	drum;
		SnareVoice	snare;
		CymbalVoice	cymbal;
		HiHatVoice	hat;
		ModalVoice	modal;
		ShardVoice	shard;		//string, particle, sine, fm, va, stream, sample
		MidiVoice	midi;
	} u;
	uint8_t		engine;		//enum VoiceEngine
	float		decay[2];	//slot 6 only: amp decay of track 6 [0] and track 7 [1]
} VoiceSlot;

extern VoiceSlot voiceSlots[NUM_VOICE_SLOTS];

//The engine specific settings of a slot are stored in 7 parameters per slot,
//indexed by role: analogous controls of the engines share a role, so a knob or
//MIDI CC keeps a similar meaning when the engine changes. For the stock engine
//of a slot these are exactly its stock parameters. This table is part of the
//kit format: never change it.
extern const uint8_t slot_rolePar[NUM_VOICE_SLOTS][NUM_SLOT_ROLES];

//write-only command (NRPN 98, not stored in kits): value = slot*4 + engine for engines 0-3,
//24 + slot + 6*(engine-4) for the engines added later
#define PAR_SLOT_ENGINE	PAR_UNUSED_6
#define SLOT_ENGINE_EXT_BASE	24
static inline uint8_t slot_engineCommandSlot(const uint8_t value)
{
	return value < SLOT_ENGINE_EXT_BASE ? value>>2 : (value - SLOT_ENGINE_EXT_BASE) % NUM_VOICE_SLOTS;
}
static inline uint8_t slot_engineCommandEngine(const uint8_t value)	//maybe none: slot_isEngine
{
	return value < SLOT_ENGINE_EXT_BASE ? value&3 : 4 + (value - SLOT_ENGINE_EXT_BASE) / NUM_VOICE_SLOTS;
}

//the engine every slot has in the stock firmware (and in kits without engine data)
uint8_t slot_stockEngine(const uint8_t slot);

//initialize all slots with their stock engines
void slot_init(void);

//change the engine of a slot. The voice is re-initialized (LFO and fader
//smoothing are kept); its sound parameters have to be sent again afterwards.
void slot_setEngine(const uint8_t slot, const uint8_t engine);

//trigger track 0-6 (track 6 = 2nd trigger of slot 5)
//the coarse or fine tuning (osc.midiFreq) of the slot has changed
void slot_updatePitch(const uint8_t slot);
void slot_trigger(const uint8_t track, const uint8_t vel, const uint8_t note);

//if par is one of the engine specific parameters (slot_rolePar), apply it to
//the engine the slot runs and return 1; otherwise return 0
uint8_t slot_setRoleParameter(const uint16_t par, const uint8_t itg, const float flt, const uint8_t isFloatModulator);

#endif /* VOICESLOT_H_ */
