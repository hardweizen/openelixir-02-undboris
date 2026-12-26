/*
 * ShardVoice.h
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 *
 * The voice engines "string" and "particle" (ShardEngines.h) "sine" and "fm" (SineFm.h) and "VA"
 * (VaEngine.h) , "stream" (SampleSource.h) and "wavetable" (WavetableSource.h): a sound source in place of the oscillator, followed by the same transient, filter, amp envelope, drive, LFO, velocity,
 * pan and routing as the other engines. The pitch comes from the voice's oscillator settings
 * (coarse, fine, step note, pitch modulation); the oscillator itself isn't played.
 */
#ifndef SHARDVOICE_H_
#define SHARDVOICE_H_

#include "Soundengine/DSPAudio/VoiceCommon.h"
#include "Soundengine/DSPAudio/ShardEngines.h"
#include "Soundengine/DSPAudio/SineFm.h"
#include "Soundengine/DSPAudio/VaEngine.h"
#include "Soundengine/DSPAudio/SampleSource.h"
#include "Soundengine/DSPAudio/WavetableSource.h"

#define NUM_SHARD_ROLES	7
#define SHARD_SAMPLE_NOTE	60	//C4: "stream" plays a file as it was recorded
enum ShardType
{
	SHARD_STRING,
	SHARD_PARTICLE,
	SHARD_SINE,
	SHARD_FM,
	SHARD_VA,
	SHARD_STREAM,
	SHARD_WAVETABLE
};

typedef struct
{
	VOICE_COMMON_FIELDS
	// engine specific
	uint8_t type;				//enum ShardType
	volatile uint8_t pending;	//triggered, the strike starts in the next block
	uint8_t strike;				//... this one
	uint8_t sounding;			//0: silent, nothing to calculate until the next trigger
	uint8_t freshHit;			//starts at its level, no ramp
	float f0;					//pitch relative to the sample rate
	float lastVolume;			//level at the end of the last block (the level ramps from there)
	float lastOut;				//last sample
	float declick;				//rest of the cut off previous hit
	union
	{
		ShardString string;
		ShardParticle particle;
		SineSource sine;
		FmSource fm;
		VaSource va;
		SampleSource sample;
		WavetableSource wavetable;
	} e;
} ShardVoice;

void Shard_init(ShardVoice* v, uint8_t slot, uint8_t type);
/** may be called from the main loop (MIDI): the strike itself starts in the audio interrupt */
void Shard_trigger(ShardVoice* v, const uint8_t vel, const uint8_t note);
/** an engine specific setting [0:1], see slot_rolePar */
void Shard_setRole(ShardVoice* v, const uint8_t role, const float value);
/** envelopes and pitch, once per block */
void Shard_calcAsync(ShardVoice* v);
/** the block of the voice. right: only "stream" uses it, NULL mixes its stereo files to mono. returns 1 if right is filled */
uint8_t Shard_calcSyncBlock(ShardVoice* v, int16_t* buf, int16_t* right, const uint8_t size);

#endif /* SHARDVOICE_H_ */
