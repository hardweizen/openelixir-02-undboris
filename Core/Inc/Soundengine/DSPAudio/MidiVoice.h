/*
 * MidiVoice.h
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * Engine "midi": the track plays an external instrument. It has no sound of
 * its own: the steps send notes (transposed by coarse, in the kit's scale, with
 * a gate time), the knobs send CCs on the track's MIDI channel. The audio the
 * computer sends by USB can come in here: through volume, pan, output and the
 * sends of the voice.
 */
#ifndef MIDIVOICE_H_
#define MIDIVOICE_H_

#include "Soundengine/DSPAudio/VoiceCommon.h"

//The parameters of the slot and what they do here. Part of the kit format
enum MidiVoiceSetting
{
	MIDI_CC_ATTACK, MIDI_CC_DECAY, MIDI_CC_SUSTAIN, MIDI_CC_RELEASE,
	MIDI_CC_16, MIDI_CC_17, MIDI_CC_18, MIDI_CC_19,
	MIDI_CC_20, MIDI_CC_21, MIDI_CC_22, MIDI_CC_23,
	MIDI_CC_24, MIDI_CC_25,
	MIDI_CC_CUTOFF, MIDI_CC_RESO, MIDI_CC_MOD,
	NUM_MIDI_CCS,
	MIDI_GATE = NUM_MIDI_CCS,	//gate time; slot 6: of track 6
	MIDI_GATE_B,				//... of track 7
	NUM_MIDI_SETTINGS,
	MIDI_SETTING_NONE = NUM_MIDI_SETTINGS
};
#define MIDI_CC_INIT		64		//defaults: not sent until changed
#define MIDI_CC_ATTACK_INIT	0
#define MIDI_CC_CUTOFF_INIT	127
#define MIDI_CC_RESO_INIT	0
#define MIDI_CC_MOD_INIT	0
#define MIDI_GATE_INIT		28		//half a step
#define MIDI_GATE_HOLD		127		//until the next note

enum MidiVoiceInput { MIDI_INPUT_OFF, MIDI_INPUT_USB, MIDI_INPUT_USB_L, MIDI_INPUT_USB_R, NUM_MIDI_INPUTS };
#define MIDI_ROLE_INPUT		4		//role parameter (slot_rolePar) of the input

typedef struct
{
	VOICE_COMMON_FIELDS
	volatile uint8_t value[NUM_MIDI_SETTINGS];
	uint8_t sent[NUM_MIDI_CCS];		//the last value sent
	uint8_t input;					//enum MidiVoiceInput
	uint8_t next;					//the CC to look at next
	volatile uint32_t gate[2];		//blocks until the note off, 0 = none (slot 6: track 6 and 7)
	float level;					//of the input at the end of the last block
	int16_t heldRight;				//sample rate reduction: the right channel's last sample
} MidiVoice;

/** the slot and enum MidiVoiceSetting of a parameter, whatever engine the slot runs; MIDI_SETTING_NONE */
uint8_t midiVoice_setting(const uint16_t par, uint8_t* slot);
/** CC number of a setting < NUM_MIDI_CCS */
uint8_t midiVoice_cc(const uint8_t setting);
/** gate time in 1/100 steps */
uint32_t midiVoice_gateSteps(const uint8_t value);

void midiVoice_init(MidiVoice* v, const uint8_t slot);
void midiVoice_trigger(MidiVoice* v, const uint8_t vel, const uint8_t note);
/** the slot of a track runs this engine */
uint8_t midiVoice_isTrack(const uint8_t track);
/** after the voice was triggered: send changed CCs, then the note */
void midiVoice_noteOn(const uint8_t track, const uint8_t note, const uint8_t vel);
/** the slot changes its engine: end its notes */
void midiVoice_stop(const uint8_t slot);
/** a parameter has a new value [0:1], by knob, MIDI, automation or modulation */
void midiVoice_setParameter(const uint16_t par, const float value);
/** once per block, after the modulation */
void midiVoice_tick(void);
/** USB channels that go through a voice: bit 0 left, bit 1 right */
uint8_t midiVoice_usbChannels(void);
/** the input of the voice (usb: interleaved block or NULL) with its volume and drive; sets triggeredPanL/R.
	returns 1 for stereo: left and right; otherwise only left. mono: the output has one channel */
uint8_t midiVoice_calcBlock(MidiVoice* v, const int16_t* usb, const uint8_t mono, int16_t* left, int16_t* right);

#endif /* MIDIVOICE_H_ */
