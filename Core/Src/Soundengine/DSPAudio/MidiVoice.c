/*
 * MidiVoice.c
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 */
#include "Soundengine/PerfFx.h"
#include "Soundengine/DSPAudio/MidiVoice.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/DSPAudio/modulationNode.h"
#include "Soundengine/DSPAudio/distortion.h"
#include "Soundengine/Sequencer/sequencer.h"
#include "Soundengine/MIDI/MidiParser.h"
#include "Soundengine/MIDI/MidiVoiceControl.h"
#include "Soundengine/config.h"
#include "IO/adcPots.h"
#include "tusb_config.h"
#include <math.h>
#include <string.h>

//one CC every 3 blocks (4.4 ms) at most: about a quarter of what the MIDI jack can transmit
#define CC_INTERVAL		3
//changed CCs that may go out right before a note (step automation, velocity)
#define CC_PER_NOTE		4

//------------------------------------------------------------------------------------
uint8_t midiVoice_cc(const uint8_t setting)
{
	static const uint8_t cc[NUM_MIDI_CCS] = { 73, 75, 79, 72, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 74, 71, 1 };
	return cc[setting];
}
//------------------------------------------------------------------------------------
uint8_t midiVoice_setting(const uint16_t par, uint8_t* slot)
{
	//first parameter, distance from slot to slot, setting
	static const uint8_t groups[][3] =
	{
		{ PAR_VELOA1, 2, MIDI_CC_ATTACK }, { PAR_VOL_SLOPE1, 1, MIDI_CC_DECAY },
		{ PAR_FINE1, 2, MIDI_CC_20 }, { PAR_PWM_1, 1, MIDI_CC_21 }, { PAR_TRANS1_WAVE, 1, MIDI_CC_22 }, { PAR_FILTER_TYPE_1, 1, MIDI_CC_23 },
		{ PAR_TRANS1_VOL, 1, MIDI_CC_24 }, { PAR_TRANS1_FREQ, 1, MIDI_CC_25 },
		{ PAR_FILTER_FREQ_1, 1, MIDI_CC_CUTOFF }, { PAR_RESO_1, 1, MIDI_CC_RESO }, { PAR_FILTER_DRIVE_1, 1, MIDI_CC_MOD },
		{ PAR_VELOD1, 2, MIDI_GATE },
	};
	static const uint8_t roles[NUM_SLOT_ROLES] = { MIDI_CC_SUSTAIN, MIDI_CC_RELEASE, MIDI_CC_16, MIDI_CC_17,
			MIDI_SETTING_NONE, MIDI_CC_18, MIDI_CC_19 };

	if(par == PAR_VELOD6_OPEN)
	{
		*slot = NUM_VOICE_SLOTS-1;
		return MIDI_GATE_B;
	}
	for(uint8_t i=0;i<sizeof(groups)/sizeof(groups[0]);i++)
	{
		const uint16_t offset = par - groups[i][0];		//(below: very large)
		if(offset < NUM_VOICE_SLOTS * groups[i][1] && offset % groups[i][1] == 0)
		{
			*slot = (uint8_t)(offset / groups[i][1]);
			return groups[i][2];
		}
	}
	for(uint8_t s=0;s<NUM_VOICE_SLOTS;s++)
	{
		for(uint8_t role=0;role<NUM_SLOT_ROLES;role++)
		{
			if(slot_rolePar[s][role] == par)
			{
				*slot = s;
				return roles[role];
			}
		}
	}
	return MIDI_SETTING_NONE;
}
//------------------------------------------------------------------------------------
uint32_t midiVoice_gateSteps(const uint8_t value)
{
	return (uint32_t)lroundf(12.5f * exp2f(value * (1.f / 14.f)));		//1/8 step to 64 steps
}
//------------------------------------------------------------------------------------
void midiVoice_init(MidiVoice* v, const uint8_t slot)
{
	v->slot = slot;
	initOnePole(&v->FaderVolumeFilter);
	setOnePoleCoef(&v->FaderVolumeFilter,0.1);
	v->vol = 1.f;
	v->pan = 63;
	v->osc.midiFreq = SEQ_DEFAULT_NOTE<<8 | 64;
	v->osc.baseNote = SEQ_DEFAULT_NOTE;
	v->osc.pitchMod = 1.0f;
	v->osc.modNodeValue = 1;
	setDistortionShape(&v->distortion, 0.f);
	transient_init(&v->transGen);
	slopeEg2_init(&v->oscVolEg);
	SVF_init(&v->filter);
	lfo_init(&v->lfo);

	//the instrument keeps its own settings until a knob is turned or a kit has another value
	for(uint8_t i=0;i<NUM_MIDI_CCS;i++)
		v->value[i] = MIDI_CC_INIT;
	v->value[MIDI_CC_ATTACK] = MIDI_CC_ATTACK_INIT;
	v->value[MIDI_CC_CUTOFF] = MIDI_CC_CUTOFF_INIT;
	v->value[MIDI_CC_RESO] = MIDI_CC_RESO_INIT;
	v->value[MIDI_CC_MOD] = MIDI_CC_MOD_INIT;
	for(uint8_t i=0;i<NUM_MIDI_CCS;i++)
		v->sent[i] = v->value[i];
	v->value[MIDI_GATE] = v->value[MIDI_GATE_B] = MIDI_GATE_INIT;
}
//------------------------------------------------------------------------------------
void midiVoice_trigger(MidiVoice* v, const uint8_t vel, const uint8_t note)
{
	lfo_retrigger(v->slot);
	modNode_updateValue(&velocityModulators[v->slot],vel/127.f);
	v->velo = vel/127.f;
	osc_setBaseNote(&v->osc,note);
}
//------------------------------------------------------------------------------------
static uint8_t midiVoice_slotOfTrack(const uint8_t track)
{
	return track < NUM_VOICE_SLOTS ? track : NUM_VOICE_SLOTS-1;
}
uint8_t midiVoice_isTrack(const uint8_t track)
{
	return voiceSlots[midiVoice_slotOfTrack(track)].engine == ENGINE_MIDI;
}
//------------------------------------------------------------------------------------
//send the next changed CC, 0 if there is none
static uint8_t midiVoice_sendCC(MidiVoice* v)
{
	for(uint8_t i=0;i<NUM_MIDI_CCS;i++)
	{
		const uint8_t k = v->next < NUM_MIDI_CCS ? v->next : 0;
		v->next = k + 1;
		const uint8_t value = v->value[k];
		if(value == v->sent[k])
			continue;
		v->sent[k] = value;
		seq_sendMidiCC(midi_MidiChannels[v->slot], midiVoice_cc(k), value);
		return 1;
	}
	return 0;
}
//------------------------------------------------------------------------------------
void midiVoice_noteOn(const uint8_t track, const uint8_t note, const uint8_t vel)
{
	const uint8_t slot = midiVoice_slotOfTrack(track);
	MidiVoice* v = &voiceSlots[slot].u.midi;
	for(uint8_t i=0;i<CC_PER_NOTE && midiVoice_sendCC(v);i++);

	//like the pitch of the other engines (slot_updateScale)
	int16_t sum = (v->osc.midiFreq>>8) + (note - SEQ_DEFAULT_NOTE) + v->osc.scaleShift;
	while(sum < 0) sum += 12;
	while(sum > 127) sum -= 12;

	const uint8_t second = track >= NUM_VOICE_SLOTS;
	const uint8_t value = v->value[second ? MIDI_GATE_B : MIDI_GATE];
	const uint16_t bpm = seq_getBpm();
	uint32_t blocks = 0;		//hold
	if(value < MIDI_GATE_HOLD)
	{
		//a step is a 16th note, longer or shorter with the track's speed
		blocks = (uint32_t)(midiVoice_gateSteps(value) * 0.01f * seq_getStepUnits(track) * (1.25f / (bpm ? bpm : 120)) * (REAL_FS / OUTPUT_DMA_SIZE));
		if(blocks == 0) blocks = 1;
	}
	v->gate[second] = 0;
	seq_sendMidiNoteOn(midi_MidiChannels[track], (uint8_t)sum, vel);
	v->gate[second] = blocks;
}
//------------------------------------------------------------------------------------
void midiVoice_stop(const uint8_t slot)
{
	voiceControl_noteOff(slot);
	if(slot == NUM_VOICE_SLOTS-1)
		voiceControl_noteOff(NUM_VOICE_SLOTS);
}
//------------------------------------------------------------------------------------
void midiVoice_setParameter(const uint16_t par, const float value)
{
	uint8_t any = 0;
	for(uint8_t i=0;i<NUM_VOICE_SLOTS;i++)
		any |= voiceSlots[i].engine == ENGINE_MIDI;
	if(!any)
		return;
	uint8_t slot = 0;
	const uint8_t setting = midiVoice_setting(par, &slot);
	if(setting < NUM_MIDI_SETTINGS && voiceSlots[slot].engine == ENGINE_MIDI)
		voiceSlots[slot].u.midi.value[setting] = (uint8_t)(value * 127.f + 0.5f);
}
//------------------------------------------------------------------------------------
void midiVoice_tick(void)
{
	static uint8_t wait, turn;
	if(wait) wait--;
	for(uint8_t i=0;i<NUM_VOICE_SLOTS;i++)
	{
		//the slots take turns
		const uint8_t slot = (turn + i) % NUM_VOICE_SLOTS;
		if(voiceSlots[slot].engine != ENGINE_MIDI)
			continue;
		MidiVoice* v = &voiceSlots[slot].u.midi;
		for(uint8_t k=0;k<2;k++)
		{
			//performance effect "short"
			if(perfFx_isHeld(PERF_SHORT) && (v->gate[k] == 0 || v->gate[k] > PERF_SHORT_GATE)
					&& (k == 0 || slot == NUM_VOICE_SLOTS-1) && voiceControl_isVoicePlaying(slot + k))
				v->gate[k] = PERF_SHORT_GATE;
			if(v->gate[k] && --v->gate[k] == 0)
				voiceControl_noteOff(slot + k);
		}
		if(wait == 0 && midiVoice_sendCC(v))
		{
			wait = CC_INTERVAL;
			turn = slot + 1;
		}
	}
}
//------------------------------------------------------------------------------------
uint8_t midiVoice_inputTrack(void)
{
	for(uint8_t i=0;i<NUM_VOICE_SLOTS;i++)
	{
		if(voiceSlots[i].engine == ENGINE_MIDI && voiceSlots[i].u.midi.input != MIDI_INPUT_OFF)
			return i + 1;
	}
	return 0;
}
//------------------------------------------------------------------------------------
uint8_t midiVoice_calcBlock(MidiVoice* v, const int16_t* usb, const uint8_t mono, int16_t* left, int16_t* right)
{
	const uint8_t stereo = !mono;
	const float fader = adc_getFaderVolume(v->slot);
	float level = v->level;
	const float step = (v->vol - level) * (1.f / OUTPUT_DMA_SIZE);
	v->level = v->vol;

	if(stereo)
	{
		//balance: both sides unchanged in the middle
		v->triggeredPanL = v->pan <= 63 ? 1.f : sqrtf((127 - v->pan) * (1.f / 64.f));
		v->triggeredPanR = v->pan >= 63 ? 1.f : sqrtf(v->pan * (1.f / 63.f));
	}
	else
	{
		v->triggeredPanL = sqrtf((127 - v->pan) * (1.f / 127.f));
		v->triggeredPanR = sqrtf(v->pan * (1.f / 127.f));
	}
	if(!usb || v->input == MIDI_INPUT_OFF)
	{
		for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
			calcOnePole(&v->FaderVolumeFilter, fader);
		memset(left, 0, OUTPUT_DMA_SIZE * sizeof(int16_t));
		return 0;
	}
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
	{
		level += step;
		const float gain = level * calcOnePole(&v->FaderVolumeFilter, fader);
		const int32_t l = usb[USB_AUDIO_FROM_HOST*i], r = usb[USB_AUDIO_FROM_HOST*i+1];
		if(stereo)
		{
			left[i] = (int16_t)(l * gain);
			right[i] = (int16_t)(r * gain);
		}
		else
			left[i] = (int16_t)((l + r) / 2 * gain);
	}
	//drive as in the other engines, but at 0 the input stays as it is
	if(v->distortion.shape > 0.f)
	{
		calcDistBlock(&v->distortion, left, OUTPUT_DMA_SIZE);
		if(stereo)
			calcDistBlock(&v->distortion, right, OUTPUT_DMA_SIZE);
	}
	return stereo;
}
