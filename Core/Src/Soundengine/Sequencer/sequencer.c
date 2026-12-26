/*
 * sequencer.c
 *
 *  Created on: 11.04.2012
 *
 * Copyright (C) 2012-2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */


#include "stm32f7xx_hal.h"
#include "Soundengine/globals.h"
#include "Soundengine/DSPAudio/DrumVoice.h"
#include "Soundengine/DSPAudio/Snare.h"
#include "Soundengine/DSPAudio/HiHat.h"
#include "Soundengine/DSPAudio/random.h"
#include "Soundengine/MIDI/Uart.h"
#include "Soundengine/MIDI/MidiMessages.h"
#include "Soundengine/MIDI/MidiVoiceControl.h"
#include "Soundengine/DSPAudio/CymbalVoice.h"
#include "Soundengine/Sequencer/sequencer.h"
#include <string.h>
#include <Soundengine/MIDI/CortexParser.h>
#include "Soundengine/USB/usb_manager.h"
#include "Soundengine/Sequencer/clockSync.h"
#include "Soundengine/MIDI/MidiParser.h"
#include "Soundengine/DSPAudio/automationNode.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/DSPAudio/Scale.h"
//#include "SomGenerator.h"
#include "Soundengine/TriggerOut.h"
#include "Soundengine/FxBus.h"
#include "Soundengine/PerfFx.h"

#include "menu/menu.h"
#include "ledHandler.h"
#include "buttonHandler.h"
#include "Preset/PresetManager.h"
#include "Soundengine/CpuMeter.h"

void seq_setPendingPatternActive();



#define SEQ_PRESCALER_MASK 	0x03
#define MIDI_PRESCALER_MASK	0x04
uint8_t seq_prescaleCounter = 0;

uint8_t seq_masterStepCnt=0;				/** keeps track of the played steps between 0 and 127 independent from the track counters*/
uint8_t seq_rollRate = 1;				//start with roll rate = 1/16
uint8_t seq_rollState = 0;					/**< each bit represents a voice. if bit is set, roll is active*/

static uint8_t	seq_pass[NUM_TRACKS];		/**< which time the track runs through its steps, 0-11 (conditions) */
static int8_t 	seq_stepIndex[NUM_TRACKS];	/**< we have 16 steps con 4 bars = 64 steps.
											     each track has its own counter to allow different pattern lengths */

static uint16_t seq_tempo = 120;			/**< seq speed in bpm*/

static uint32_t	seq_lastTick = 0;			/**< stores the time the last step change occured*/
uint8_t isStepShuffled=0;
/** where MIDI stop came, for MIDI continue */
static struct {
	uint8_t valid;
	uint8_t masterStepCnt;
	int8_t stepIndex[NUM_TRACKS];
	int8_t stepAt[NUM_TRACKS];
	uint8_t pass[NUM_TRACKS];
	uint32_t clock;
} seq_saved;
static uint8_t seq_loadingKit = 0;			/**< a pattern change is loading its kit: seq_tick waits */
static float	seq_deltaT;					/**< time in [ms] until the next step
 	 	 	 	 	 	 	 	 	 	 	 1000ms = 1 sec
 	 	 	 	 	 	 	 	 	 	 	 1 min = 60 sec*/
uint8_t seq_activeAutomTrack=0;

uint8_t seq_delayedSyncStepFlag = 0;		//normally sync steps will only be advanced by external midi clocks in ext. sync mode
											//if the shuffle needs a delayed sync step, it is indicated here.

uint8_t seq_isSyncExternal = 0;
uint8_t seq_lastMasterStep[NUM_TRACKS];		//keeps track of the last triggered master sync step of each track


float seq_shuffle = 0;

int8_t seq_stepToSkip[NUM_TRACKS];



static int8_t seq_armedArmedAutomationStep = -1;
static int8_t seq_armedArmedAutomationTrack = -1;

static uint8_t seq_mutedTracks=0;			/**< indicate which tracks are muted */
uint8_t seq_songModeEnabled=0;
uint8_t seq_running = 0;					/**<  1 running, 0 if stopped*/

uint8_t seq_activePattern = 0;				/**< the currently playing pattern*/
uint8_t seq_pendingPattern = 0;				/**< next pattern to play*/



uint8_t seq_selectedStep = 0;

uint8_t seq_recordActive = 0;				/**< set to 1 to activate the reording mode*/

uint8_t seq_eraseActive=0;					/**RECORD will be 1 if live erasing the active voice  */

uint8_t seq_quantisation = QUANT_16;

/**< random value for probability function*/
struct
{
	uint8_t prev;
	uint8_t current;
	uint8_t next;
}seq_rndValue[NUM_TRACKS];

/**< humanizer and random notes: thrown once for each step a track plays, a step ahead (an early
 * hit plays in the step before). All hits of a step (flam) move together */
typedef struct
{
	int8_t ticks;		//early (< 0) or late, 24 per step
	uint16_t delay;		//and this much later, less than a tick (0.25 ms)
	int8_t notes;		//0: the step's note, else this many notes of the scale up or down
	uint8_t life;		//not 0: Game of Life, notes is counted from this note instead of the step's
	uint8_t cell;		//Game of Life: does the step play? SEQ_CELL_...
}SeqDice;
enum { SEQ_CELL_NONE /*as programmed*/, SEQ_CELL_ALIVE, SEQ_CELL_DEAD };
static struct
{
	SeqDice prev;
	SeqDice current;
	SeqDice next;
}seq_dice[NUM_TRACKS];
/**< a hit or the end of a note that waits for its time between two ticks */
enum { SEQ_WAIT_NOTHING, SEQ_WAIT_ON, SEQ_WAIT_OFF };
static struct
{
	uint32_t due;
	uint8_t what;
	uint8_t vol;
	uint8_t note;
	uint16_t delay;		//of the last hit: its end comes as much later
}seq_waiting[NUM_TRACKS];
static uint8_t seq_lastTickPlayed[NUM_TRACKS];	/**< of the track's step, 0-23 */
static uint8_t seq_ticksPlayed[NUM_TRACKS];	/**< of the track's step that plays now, 0-24 (recording) */

/* Speed of the tracks. The sequencer counts 1/16 notes ("grid steps") of 24 ticks. A step of a track may be longer or shorter.
 * It always has 24 ticks of its own (flam, shift, humanizer), they are as much longer or shorter. Positions are counted in units of
 * 2 ticks, so that the steps of all speeds begin at a whole one */
#define SEQ_GRID		12			//units in a grid step
static const uint8_t seq_speedUnits[NUM_TRACK_SPEEDS] = {48, 24, 16, 12, 8, 6, 3};
static uint8_t seq_speed[NUM_TRACKS];	/**< TRACK_SPEED_... with which each track runs now */
static int8_t seq_stepAt[NUM_TRACKS];	/**< unit in which the track's step began, from the start of this grid step (< 0: before it) */
static uint8_t seq_unit[NUM_TRACKS];	/**< of the grid step, that the track plays */
static uint32_t seq_clock;				/**< grid steps since the start or the pattern change */
static uint8_t seq_longest;				/**< the track that ends the pattern */
static uint16_t seq_masterPos;			/**< its position at the start of the grid step, in units */
static uint8_t seq_wrapped;				/**< bit per track: started over within the last grid step */


//uint8_t seq_barCounter;						/**< counts the absolute position in bars since the seq was started */

static uint8_t seq_loadPendigFlag = 0;

// Allow it to be configured whether it keeps track of bar position in the song for
// the purpose of pattern changes
uint8_t seq_resetBarOnPatternChange=0;

// keep track of which midi notes are playing
static uint8_t midi_chan_notes[16];		    /**< what note is playing on each channel */
static uint16_t midi_notes_on=0;		    /**< which channels have a note currently playing */

const float seq_shuffleTable[16] =
{
		0.f,
		0.015625f,
		0.0625f,
		0.140625f,
		0.25f,
		0.390625f,
		0.5625f,
		0.765625f,
		1.f,
		0.984375f,
		0.9375f,
		0.859375f,
		0.75f,
		0.609375f,
		0.4375f,
		0.234375f,
};

float seq_lastShuffle = 0;
#if USE_PATTERN_EDIT_BUFFER
	PatternSet seq_patterns;
#else
	PatternSet seq_patternSet;
#endif

PatternBackupBuffer patternBackupBuffer;

//TempPattern seq_tmpPattern;

//uint8_t seq_newPatternAvailable = 0; 	//indicate that a new pattern has loaded in the background and we should switch
uint8_t seq_songData[NUM_KIT_SLOTS][MAX_SONG_LENGTH];
uint8_t *seq_activeSong;
uint8_t seq_songPositionPointer = 0;	//for song playback, current song position
//REP xNN: repeats of seq_songRepeatPattern still to come (the position stays at the REP slot)
static uint8_t seq_songRepeatsLeft = 0;
static uint8_t seq_songRepeatPattern = 0;
//uint8_t seq_bankPreloadPendingFlag = NO_PRELOAD_PENDING;

//for the automation tracks each track needs 2 modNodes
static AutomationNode seq_automationNodes[NUM_TRACKS][2];

static void seq_sendMidi(MidiMsg msg);
static void seq_sendRealtime(const uint8_t status);
static void seq_sendProgChg(const uint8_t ptn);
//static void seq_eraseStepAndSubSteps(const uint8_t voice, const uint8_t mainStep);
//static void seq_activateTmpPattern();



//static uint8_t seq_isNextStepSyncStep();
static uint8_t seq_intIsStepActive(uint8_t voice, uint8_t stepNr, uint8_t patternNr);
static uint8_t seq_intIsMainStepActive(uint8_t voice, uint8_t mainStepNr, uint8_t pattern);
static void seq_resetNote(Step *step);
static void seq_setStepIndexToStart();
#define SEQ_LAST_TICK	23
static uint8_t seq_freeTick = SEQ_LAST_TICK;	/**< last tick of this grid step that the tracks with their own clock have played */
static float seq_tickLate;					/**< how late the last tick came (systick_ticks) */


uint8_t lastWasNoteOn[NUM_TRACKS];
//------------------------------------------------------------------------------
uint8_t seq_getMasterStepCnt()
{
	return seq_masterStepCnt;
}
//------------------------------------------------------------------------------
void seq_init()
{
	int i;

	//give active song pointer a proper value
	seq_activeSong = seq_songData[0];

	memset(seq_songData, SONG_END, sizeof(uint8_t) * MAX_SONG_LENGTH * NUM_KIT_SLOTS);
	seq_songData[0][0] = 0;

	for(i=0;i<NUM_TRACKS;i++) {
		autoNode_init(&seq_automationNodes[i][0]);
		autoNode_init(&seq_automationNodes[i][1]);

		seq_stepToSkip[i] = -1;
	}

	memset(seq_stepIndex,0,NUM_TRACKS);
	memset(seq_lastMasterStep,0,NUM_TRACKS);
	memset(seq_speed,TRACK_SPEED_X1,NUM_TRACKS);


	for(i=0;i<NUM_PATTERN;i++)
	{
		//seq_patternSet.seq_patternSettings[i].changeBar 	= 0;	//default setting: zero repeats (play once then change)
		//seq_patternSet.seq_patternSettings[i].nextPattern 	= i;	//default setting: repeat same pattern
		seq_clearPattern(i); // will clear all tracks in the pattern
	}

}
//------------------------------------------------------------------------------
/*
static void seq_activateTmpPattern()
{
	memcpy(&seq_patternSet.seq_subStepPattern[seq_activePattern],&seq_tmpPattern.seq_subStepPattern,sizeof(Step)*NUM_TRACKS*NUM_STEPS);
	for(uint8_t i=0; i<NUM_BARS; i++)
	{
		memcpy(&seq_patternSet.seq_mainSteps[i][seq_activePattern],&seq_tmpPattern.seq_mainSteps[i],sizeof(uint16_t)*NUM_TRACKS);
	}
	//memcpy(&seq_patternSet.seq_patternSettings[seq_activePattern],&seq_tmpPattern.seq_patternSettings,sizeof(PatternSetting));
	memcpy(&seq_patternSet.length[seq_activePattern],&seq_tmpPattern.length,sizeof(uint8_t)*NUM_TRACKS);
}
*/
//------------------------------------------------------------------------------

void seq_copyPatternToBackupBuffer(uint8_t patternNr)
{
	memcpy(&patternBackupBuffer.seq_subStepPattern, &seq_patternSet.seq_subStepPattern[patternNr],  sizeof(Step)*NUM_TRACKS*NUM_STEPS);
	memcpy(&patternBackupBuffer.seq_stepTiming, &seq_patternSet.seq_stepTiming[patternNr],  sizeof(uint8_t)*NUM_TRACKS*NUM_STEPS);
	for(uint8_t i=0; i<NUM_BARS; i++)
	{
		memcpy(&patternBackupBuffer.seq_mainSteps[i], &seq_patternSet.seq_mainSteps[i][patternNr],  sizeof(uint16_t)*NUM_TRACKS);
	}
	memcpy(&patternBackupBuffer.length, &seq_patternSet.length[patternNr],  sizeof(uint8_t)*NUM_TRACKS);



	patternBackupBuffer.shuffle = seq_patternSet.shuffle[patternNr];;
	patternBackupBuffer.kitNr = seq_patternSet.kitNr[patternNr];
	memcpy(&patternBackupBuffer.condition, &seq_patternSet.condition[patternNr], sizeof(patternBackupBuffer.condition));
	memcpy(&patternBackupBuffer.trackPlay, &seq_patternSet.trackPlay[patternNr], sizeof(patternBackupBuffer.trackPlay));

}
//------------------------------------------------------------------------------
void seq_copyBackupBufferToPattern(uint8_t patternNr)
{
	memcpy(&seq_patternSet.seq_subStepPattern[patternNr], &patternBackupBuffer.seq_subStepPattern,  sizeof(Step)*NUM_TRACKS*NUM_STEPS);
	memcpy(&seq_patternSet.seq_stepTiming[patternNr]    , &patternBackupBuffer.seq_stepTiming,      sizeof(uint8_t)*NUM_TRACKS*NUM_STEPS);
	for(uint8_t i=0; i<NUM_BARS; i++)
	{
		memcpy(&seq_patternSet.seq_mainSteps[i][patternNr], &patternBackupBuffer.seq_mainSteps[i],  sizeof(uint16_t)*NUM_TRACKS);
	}
	memcpy(&seq_patternSet.length[patternNr], &patternBackupBuffer.length,  sizeof(uint8_t)*NUM_TRACKS);

	seq_patternSet.shuffle[patternNr] = patternBackupBuffer.shuffle;
	seq_patternSet.kitNr[patternNr] = patternBackupBuffer.kitNr;
	memcpy(&seq_patternSet.condition[patternNr], &patternBackupBuffer.condition, sizeof(patternBackupBuffer.condition));
	memcpy(&seq_patternSet.trackPlay[patternNr], &patternBackupBuffer.trackPlay, sizeof(patternBackupBuffer.trackPlay));
}
/*
//------------------------------------------------------------------------------
void seq_copyEditBufferToRam(uint8_t patternNr)
{
	memcpy(&seq_patternSet.seq_subStepPattern[patternNr],&seq_tmpPattern.seq_subStepPattern, sizeof(Step)*NUM_TRACKS*NUM_STEPS);
	for(uint8_t i=0; i<NUM_BARS; i++)
	{
		memcpy(&seq_patternSet.seq_mainSteps[i][patternNr],&seq_tmpPattern.seq_mainSteps[i],sizeof(uint16_t)*NUM_TRACKS);
	}
	//memcpy(&seq_patternSet.seq_patternSettings[seq_activePattern],&seq_tmpPattern.seq_patternSettings,sizeof(PatternSetting));
	memcpy(&seq_patternSet.length[patternNr],&seq_tmpPattern.length,sizeof(uint8_t)*NUM_TRACKS);
}
*/
//------------------------------------------------------------------------------
void seq_setShuffle(float shuffle)
{
	seq_shuffle = shuffle;
}
//------------------------------------------------------------------------------
void seq_setTrackLength(uint8_t trackNr, uint8_t length)
{
	//set new end marker
	/*
	if(length == 16)
		length=0;
	*/
	// **PATROT this was changed from setting length on seq_activePattern to shown (or edited) pattern

#if USE_PATTERN_EDIT_BUFFER

	patternBackupBuffer.length[trackNr]=length;

#else
	seq_patternSet.length[frontParser_shownPattern][trackNr]=length;
#endif
}

//------------------------------------------------------------------------------
uint8_t seq_getTrackLength(uint8_t trackNr)
{
	// **PATROT this was changed from getting seq_activePattern to shown (or edited) pattern
#if USE_PATTERN_EDIT_BUFFER
	uint8_t r=patternBackupBuffer.length[trackNr];
#else
	uint8_t r=seq_patternSet.length[frontParser_shownPattern][trackNr];
#endif
	/*
	if(r==0)
		return 16;
	*/
	return r;
}
//------------------------------------------------------------------------------
void seq_setTrackSpeed(uint8_t trackNr, uint8_t speed)
{
	//(a playing track takes it over at the next 1/16: seq_updateSpeeds)
	if(speed < NUM_TRACK_SPEEDS)
		seq_patternSet.trackPlay[frontParser_shownPattern][trackNr].speed = speed;
}
//------------------------------------------------------------------------------
uint8_t seq_getTrackSpeed(uint8_t trackNr)
{
	const uint8_t speed = seq_patternSet.trackPlay[frontParser_shownPattern][trackNr].speed;
	return speed < NUM_TRACK_SPEEDS ? speed : TRACK_SPEED_DEFAULT;
}
//------------------------------------------------------------------------------
uint8_t seq_getStepUnits(uint8_t trackNr)
{
	return seq_speedUnits[seq_speed[trackNr]];
}
//------------------------------------------------------------------------------
// **PATROT
//TODO check if rotation is working with new 4 bar layout
/*
void seq_setTrackRotation(uint8_t trackNr, const uint8_t newRot)
{
	// frontParser_shownPattern contains the pattern that is shown (being edited) on the front at the time this is called
	// seq_activePattern is the pattern that is now playing
	LengthRotate *lr=&seq_patternSet.seq_patternLengthRotate[frontParser_shownPattern][trackNr];

	if(newRot == lr->rotate)
		return;

	// if sequencer is running, move the current step position to compensate for the rotation
	if(seq_running) {
		int8_t len = lr->length;
		if(len==0)
			len=16;

		// this is how many main steps we need to move in one direction, negative means
		// move back positive is move forward
		int8_t offset=(((int8_t)newRot) % len) - (((int8_t)lr->rotate) % len);

        // if adding the offset to si would push it over the edge either way we need to wrap it
		// offset will always be less than len
        int16_t si = seq_stepIndex[trackNr] + (offset*8);
        if(si < 0 )
            si += (len*8);
        else if(si >= (len*8))
            si -= (len*8);
        seq_stepIndex[trackNr]=(int8_t)si;
	}

	//set new rotation value
	lr->rotate=newRot;

}
*/
//------------------------------------------------------------------------------
// **PATROT
/*
uint8_t seq_getTrackRotation(uint8_t trackNr)
{
	return seq_patternSet.seq_patternLengthRotate[frontParser_shownPattern][trackNr].rotate;
}
*/
//------------------------------------------------------------------------------
float seq_getDeltaTShuffleDelay(uint16_t bpm)
{
	if(bpm==0) return 1;

	float dT;
	/* without substeps notes
	 *
	 * internal clock is 96 PPQ
	 * wit 16 steps per beat
	 * we have 4 ppq (16/4) so we get 96ppq/4ppq= prescaler 24
	 *
	 *
	 * stuff below were substep calculations
	 */
	//--- calc deltaT ----
	// for 4/4tel takt -> 1 beat = 4 main steps = 4*8 = 32 sub steps
	// 120 bpm 4/4tel = 120 * 1 beat / 60sec = 120 * 32 in 60 sec;
	dT 	= (1000*60.f)/bpm; 	//bei 12 = 500ms = time for one beat (float: the integer division ran up to 0.2 % fast)
	dT /= 96.f; //we run the internal clock at 96ppq -> seq clock 32 ppq == prescaler 3, midi clock 24 ppq == prescale 4
	dT *= 4;
	//32.f;					// time for one beat / number of steps per beat



	const float shuffleFactor = seq_shuffle;
	const float originalDeltaT = dT;

	return shuffleFactor * originalDeltaT * 16.f;


}
//------------------------------------------------------------------------------
static void seq_calcDeltaT(uint16_t bpm, uint8_t isShuffled)
{

	/* without substeps notes
	 *
	 * internal clock is 96 PPQ
	 * wit 16 steps per beat
	 * we have 4 ppq (16/4) so we get 96ppq/4ppq= prescaler 24
	 *
	 *
	 * stuff below were substep calculations
	 */
	//--- calc deltaT ----
	// for 4/4tel takt -> 1 beat = 4 main steps = 4*8 = 32 sub steps
	// 120 bpm 4/4tel = 120 * 1 beat / 60sec = 120 * 32 in 60 sec;
	seq_deltaT 	= (1000*60.f)/bpm; 	//bei 12 = 500ms = time for one beat (float: the integer division ran up to 0.2 % fast)
	seq_deltaT /= 96.f; //we run the internal clock at 96ppq -> seq clock 32 ppq == prescaler 3, midi clock 24 ppq == prescale 4
	seq_deltaT *= 4;
	//32.f;					// time for one beat / number of steps per beat

	//--- calc shuffle ---
	if(seq_shuffle != 0)
	{
#if 0
		//every 2nd and 4th 16th note in a beat is shifted full
		//=> step 8 and step 24
		//every 2nd 16th note in half a beat
		//every beat has 32 steps => half = 16
		uint8_t stepInHalfBeat = seq_masterStepCnt&0xf;
		const float shuffleFactor = seq_shuffleTable[stepInHalfBeat] * seq_shuffle;
		const float originalDeltaT = seq_deltaT;

		seq_deltaT += shuffleFactor * originalDeltaT * 16.f;
		seq_deltaT -= seq_lastShuffle * originalDeltaT * 16.f;

		seq_lastShuffle = shuffleFactor;
#endif


		uint8_t isStepShuffled = isShuffled;//seq_masterStepCnt%2 == 1;
		const float shuffleFactor = isStepShuffled * seq_shuffle;
		const float originalDeltaT = seq_deltaT;

		seq_deltaT += shuffleFactor * originalDeltaT * 16.f;
		seq_deltaT -= seq_lastShuffle * originalDeltaT * 16.f;

		seq_lastShuffle = shuffleFactor;

	}
}
//------------------------------------------------------------------------------
void seq_setBpm(uint16_t bpm)
{
	seq_tempo 	= bpm;
	//seq_calcDeltaT(bpm);
	lfo_recalcSync();
}
//------------------------------------------------------------------------------
uint16_t seq_getBpm()
{
	return seq_tempo;
}
//------------------------------------------------------------------------------
void seq_sync()
{
  if (seq_getExtSync() == 2)
  {
    sync_tick();
  }
}
//------------------------------------------------------------------------------
void seq_setNextPattern(const uint8_t patNr)
{
	if(patNr >= MAX_PATTERN) return;
	seq_pendingPattern = patNr;
	seq_loadPendigFlag = 1;

	if(!seq_running)
	{
		//immediately change pattern
		seq_setPendingPatternActive();
	}
}
//------------------------------------------------------------------------------
static void seq_sendMidi(MidiMsg msg)
{
	//from the audio interrupt and the main loop: keep the bytes of a message together
	const uint32_t primask = __get_PRIMASK();
	__disable_irq();

	//send to usb midi
	usb_sendMidi(msg);

	//send to hardware midi out jack
	uart_sendMidi(msg);

	__set_PRIMASK(primask);

}


//------------------------------------------------------------------------------
static void seq_parseAutomationNodes(uint8_t track, Step* stepData)
{
	//set new destination
	autoNode_setDestination(&seq_automationNodes[track][0], stepData->param1Nr);
	autoNode_setDestination(&seq_automationNodes[track][1], stepData->param2Nr);
	//set new mod value
	autoNode_updateValue(&seq_automationNodes[track][0], stepData->param1Val);
	autoNode_updateValue(&seq_automationNodes[track][1], stepData->param2Val);
}
//------------------------------------------------------------------------------
//------------------------------------------------------------------------------
//Performance effects "loop": the pattern goes on underneath (seq_stepIndex), the voices play
//the steps of a window on the 1/16 grid instead: the 1/4, 1/8 or 1/16 in which the button was pressed. It is as long for
//all tracks: a slow one has fewer steps in it or only a part of one, a fast one more
#define SEQ_NUM_LOOPS	4		//PERF_LOOP_4...PERF_LOOP_32
//pressed in the last quarter of a step: meant for the next one
#define SEQ_LOOP_EARLY	18
static const uint8_t seq_loopSteps[SEQ_NUM_LOOPS] = {4, 2, 1, 1};
static uint16_t seq_loopStart[SEQ_NUM_LOOPS][NUM_TRACKS];	//start of the window in the track, in units
static uint8_t seq_loopCaptured;			//bit per loop: its window is set
static uint8_t seq_loopPass[SEQ_NUM_LOOPS][NUM_TRACKS];	//and its pass
static uint8_t seq_loop = PERF_NONE;		//the loop that plays
static uint8_t seq_loopClock;				//steps, counted from a full quarter

static uint8_t seq_trackLength(uint8_t pattern, uint8_t track);
uint8_t seq_getLongestTrack();

//where the track is at the start of this grid step, in units (< 0: its last pass)
static int16_t seq_gridUnit(const uint8_t track)
{
	if(seq_stepIndex[track] < 0)
		return 0;
	return (int16_t)(seq_stepIndex[track] * seq_getStepUnits(track) - seq_stepAt[track]);
}
//where the loop is in its window, offset steps of the track away. The end of the window is before its start
static uint8_t seq_loopUnit(const uint8_t track, const int8_t offset)
{
	const uint8_t size = seq_loopSteps[seq_loop];
	return (uint8_t)((seq_loopClock % size * SEQ_GRID + seq_unit[track] + 8 * SEQ_GRID + offset * seq_getStepUnits(track))
		% (size * SEQ_GRID));
}
//the step a track plays now (offset 0), before (-1) or after it (1); -1 before the first step
static int8_t seq_playedStep(const uint8_t track, const int8_t offset)
{
	const int8_t step = seq_stepIndex[track];
	if(step < 0)
		return step;
	const uint8_t length = seq_trackLength(seq_activePattern, track);
	if(seq_loop == PERF_NONE)
	{
		if(offset == 0)
			return step;
		if(offset > 0)
			return (step + 1) % length;
		return step != 0 ? step - 1 : length - 1;
	}
	return (int8_t)((seq_loopStart[seq_loop][track] + seq_loopUnit(track, offset)) / seq_getStepUnits(track) % length);
}
//in which pass of its track (0-11, counted from the start or the pattern change) seq_playedStep is
static uint8_t seq_playedPass(const uint8_t track, const int8_t offset)
{
	const uint8_t length = seq_trackLength(seq_activePattern, track);
	uint8_t pass;
	if(seq_loop == PERF_NONE)
	{
		pass = seq_pass[track];
		if(offset > 0 && seq_stepIndex[track] + 1 >= length)
			pass++;
		else if(offset < 0 && seq_stepIndex[track] <= 0)
			pass += STEP_NUM_PASSES - 1;
	}
	else
	{
		pass = (uint8_t)(seq_loopPass[seq_loop][track]
			+ (seq_loopStart[seq_loop][track] + seq_loopUnit(track, offset)) / (seq_getStepUnits(track) * length));
	}
	return pass % STEP_NUM_PASSES;
}
static uint8_t seq_stepIsOnNow(uint8_t track, uint8_t step);
//is there a hit in the window that starts back grid steps before start?
static uint8_t seq_loopHasSteps(const uint32_t* start, const uint8_t back, const uint8_t size)
{
	for(uint8_t t=0;t<NUM_TRACKS;t++)
	{
		if(seq_mutedTracks & (1<<t))
			continue;
		const uint8_t units = seq_getStepUnits(t);
		const uint8_t length = seq_trackLength(seq_activePattern, t);
		//the windows before had all its steps
		if(back * SEQ_GRID >= units * length)
			continue;
		const uint32_t from = start[t] - back * SEQ_GRID;
		//(a slow track: only if its step starts in here)
		for(uint8_t i=(uint8_t)((units - from % units) % units);i<size*SEQ_GRID;i+=units)
		{
			if(seq_stepIsOnNow(t, (uint8_t)((from + i) / units % length)))
				return 1;
		}
	}
	return 0;
}
static void seq_captureLoop(const uint8_t loop)
{
	const uint8_t size = seq_loopSteps[loop];
	uint32_t start[NUM_TRACKS];
	for(uint8_t t=0;t<NUM_TRACKS;t++)
	{
		//from what is heard now: a shorter loop is a part of the one that plays
		//(1200 passes: a window can start many passes of a short track ago)
		const uint16_t length = (uint16_t)(seq_getStepUnits(t) * seq_trackLength(seq_activePattern, t));
		start[t] = seq_loop == PERF_NONE ? (seq_pass[t] + 100u * STEP_NUM_PASSES) * length + seq_gridUnit(t)
			: (seq_loopPass[seq_loop][t] + 100u * STEP_NUM_PASSES) * length + seq_loopStart[seq_loop][t]
				+ seq_loopClock % seq_loopSteps[seq_loop] * SEQ_GRID;
		start[t] -= seq_loopClock % size * SEQ_GRID;
	}
	//nothing to repeat there: the last window with a hit
	uint8_t back = 0;
	while(back < NUM_STEPS && !seq_loopHasSteps(start, back, size))
		back += size;
	if(back >= NUM_STEPS) back = 0;
	for(uint8_t t=0;t<NUM_TRACKS;t++)
	{
		const uint16_t length = (uint16_t)(seq_getStepUnits(t) * seq_trackLength(seq_activePattern, t));
		const uint32_t from = start[t] - back * SEQ_GRID;
		seq_loopStart[loop][t] = (uint16_t)(from % length);
		seq_loopPass[loop][t] = (uint8_t)(from / length % STEP_NUM_PASSES);
	}
	seq_loopCaptured |= (uint8_t)(1<<loop);
}
//before every tick (idx: 24 per step) is played
static void seq_updateLoop(const uint8_t idx)
{
	if(!seq_running)
	{
		seq_loop = PERF_NONE;
		seq_loopCaptured = 0;
		return;
	}
	seq_loopCaptured &= perfFx_held;
	const uint8_t wanted = perfFx_loop;
	if(wanted == seq_loop && (wanted == PERF_NONE || (seq_loopCaptured & (1<<wanted))))
		return;
	if(wanted == PERF_NONE)
	{
		seq_loop = PERF_NONE;
		return;
	}
	if(!(seq_loopCaptured & (1<<wanted)))
	{
		if(idx >= SEQ_LOOP_EARLY || seq_stepIndex[seq_longest] < 0)
			return;
		if(seq_loop == PERF_NONE)
			seq_loopClock = (uint8_t)(seq_masterPos / SEQ_GRID & 3);
		seq_captureLoop(wanted);
	}
	seq_loop = wanted;
}
//------------------------------------------------------------------------------
void seq_triggerVoice(uint8_t voiceNr, uint8_t vol, uint8_t note)
{
	uint8_t midiChan; // which midi channel to send a note on
	uint8_t midiNote; // which midi note to send

	if(voiceNr > 6) return;

	//the step index is -1 while stopped (e.g. rolls): no step to take automation and velocity from
	const int8_t step = seq_playedStep(voiceNr, 0);

#if USE_PATTERN_EDIT_BUFFER
	seq_parseAutomationNodes(voiceNr, &patternBackupBuffer.seq_subStepPattern[voiceNr][seq_stepIndex[voiceNr]]);
#else
	if(step >= 0)
		seq_parseAutomationNodes(voiceNr, &seq_patternSet.seq_subStepPattern[seq_activePattern][voiceNr][step]);
#endif

	//turn the trigger off before sending the next one
	/*
	if(voiceNr>=5)
	{
		//hihat channels choke each other
		trigger_triggerVoice(5, TRIGGER_OFF);
		trigger_triggerVoice(6, TRIGGER_OFF);
	} else {
		trigger_triggerVoice(voiceNr, TRIGGER_OFF);
	}
	*/

	// if a note is on for that channel send note-off first
	voiceControl_noteOff(voiceNr);

	//Trigger internal synth voice
	voiceControl_noteOn(voiceNr, note, vol);

	//external instrument: its note, transposed and in the scale, with a gate time
	if(midiVoice_isTrack(voiceNr))
	{
		midiVoice_noteOn(voiceNr, note, vol);
		return;
	}

	midiChan = midi_MidiChannels[voiceNr];

	// the note that is played will be whatever is received unless we have a note override set
	// A note override is any non-zero value for this parameter
	//if(midi_NoteOverride[voiceNr] == 0)
	if(activeParameters[PAR_MIDI_NOTE1 + voiceNr] == 0)
		midiNote = note;
	else
		//midiNote = midi_NoteOverride[voiceNr];
		midiNote = activeParameters[PAR_MIDI_NOTE1 + voiceNr];

	//send the new note to midi/usb out
#if USE_PATTERN_EDIT_BUFFER
	seq_sendMidiNoteOn(midiChan, midiNote, patternBackupBuffer.seq_subStepPattern[voiceNr][seq_stepIndex[voiceNr]].volume&STEP_VOLUME_MASK);
#else
	seq_sendMidiNoteOn(midiChan, midiNote, step >= 0 ? seq_patternSet.seq_subStepPattern[seq_activePattern][voiceNr][step].volume&STEP_VOLUME_MASK : vol);
#endif
}
//------------------------------------------------------------------------------
//has to be called AFTER the last pattern switch is finished, so the playing pattern is properly put into the temp buffer
#if 0
static void seq_CheckIfNextPatternNeedsBankSwitch()
{
	if(seq_songPositionPointer+1 < MAX_SONG_LENGTH)
	{
		//determine next bank to load
		const uint8_t nextPattern = seq_activeSong[seq_songPositionPointer+1];
		if(nextPattern==SONG_END || nextPattern == SONG_LOOP) return;
		const uint8_t nextBank = nextPattern/16;

		/*
		const uint8_t lowestPatternInMemory = menu_activePatternBank * 16;
		const uint8_t highestPatternInMemory = lowestPatternInMemory + 15;

		if( (nextPattern > lowestPatternInMemory) && (nextPattern  < highestPatternInMemory) )
		*/
		menu_activePatternBank = nextBank ;
	}
}
#endif
//------------------------------------------------------------------------------
static uint8_t seq_determineNextPattern(uint8_t autoIncrement)
{

	/*
	  extern uint8_t seq_songData[MAX_SONG_LENGTH];
	  extern uint8_t seq_songPositionPointer;
	 */
	if(seq_songModeEnabled)
	{
		if(autoIncrement)
		{
			if(seq_songRepeatsLeft)
			{
				seq_songRepeatsLeft--;
				return seq_songRepeatPattern;
			}
			//(bounded: REP entries that have nothing to repeat are skipped)
			for(uint8_t i=0;i<MAX_SONG_LENGTH;i++)
			{
				seq_songPositionPointer++;
				//TODO: this will loop when all 64 pattern slots are used... maybe a stop would be better?
				if(seq_songPositionPointer >= MAX_SONG_LENGTH) seq_songPositionPointer = 0;
				const uint8_t entry = seq_activeSong[seq_songPositionPointer];
				if(entry < SONG_REP_FIRST || entry > SONG_REP_LAST)
					return entry;
				//REP xNN: the pattern that just played, NN more times (this one is the first);
				//nothing to repeat at the song start
				if(seq_songPositionPointer > 0 && seq_activePattern < MAX_PATTERN)
				{
					seq_songRepeatPattern = seq_activePattern;
					seq_songRepeatsLeft = (uint8_t)(entry - SONG_REP_FIRST);
					return seq_songRepeatPattern;
				}
			}
			return SONG_END;
		}
		else
		{
			if(seq_songRepeatsLeft)
				return seq_songRepeatPattern;
			uint8_t pos = seq_songPositionPointer +1;
			if(pos >= MAX_SONG_LENGTH) pos = 0;
			if(seq_activeSong[pos] >= SONG_REP_FIRST && seq_activeSong[pos] <= SONG_REP_LAST)
				return seq_activePattern;
			return seq_activeSong[pos];
		}
	}
	else
		return seq_activePattern;

	/*
	const PatternSetting * const p=&seq_patternSet.seq_patternSettings[seq_activePattern];
	if(seq_barCounter % (p->changeBar+1) == 0)
		return p->nextPattern;
	else
		*/

}

#include "Soundengine/MIDI/Uart.h"

IN_ITCM_RAM void seq_setPendingPatternActive()
{
  midi_process_block = 1;
	if((seq_activePattern != seq_pendingPattern) || seq_loadPendigFlag)
	{
    seq_setStepIndexToStart();
		// if this setting is active and the user has manually changed patterns,
		// reset the bar counter. uncommenting the below will cause it to only reset
		// when a manual pattern change is invoked. to me the whole auto pattern change modulo stuff
		// above is a bit broken.

		/*
		if( seq_resetBarOnPatternChange)
			seq_barCounter=0;
			*/

		// TODO we need to also reset barCounter to 0 when the end of a repetition set of a pattern plays
		// EVEN IF the pattern is set to play itself again, this will facilitate having the bits that play
		// certain steps only on certain intervals of bar counter

		seq_loadPendigFlag = 0;

		/*//background loading removed
		//first check if 2 new pattern is available
		if(seq_newPatternAvailable)
		{
			seq_newPatternAvailable = 0;
			seq_activateTmpPattern();
		}
		*/
		//copy current backup to current slot (discarding unsaved changes)
		seq_copyBackupBufferToPattern(seq_activePattern);
		//copy pending pattern to backup buffer
		seq_copyPatternToBackupBuffer(seq_pendingPattern);

		seq_activePattern = seq_pendingPattern;
		//a pattern loaded from another project replaces the slot's restored version now
		preset_patternActivated();

		activeParameters[PAR_SHUFFLE] = seq_patternSet.shuffle[seq_activePattern];
		seq_setShuffle(activeParameters[PAR_SHUFFLE]/127.f);

		//A new pattern is activated here -> Load corresponding drumkit
		if(activeParameters[PAR_PATTERN_MODE] == SKIP_NEXT_KIT_AUTOLOAD)
		{
			activeParameters[PAR_PATTERN_MODE] = 1;
		}
		else if(activeParameters[PAR_PATTERN_MODE] == 1)
		{
			//turn FX off to save cycles
			fxBus.fxType = FX_OFF;
			//it renders audio in between, which calls seq_tick: that played the first step before
			//this pattern change was through if the kit took longer than a clock tick
			seq_loadingKit = 1;
			preset_loadDrumsetRam(seq_patternSet.kitNr[seq_activePattern], 0, 1);
			seq_loadingKit = 0;
			menu_selectedPresetNr[SAVE_TYPE_KIT] = seq_patternSet.kitNr[seq_activePattern];
			menu_loadedPresetNr[CURRENT_KIT] = seq_patternSet.kitNr[seq_activePattern];
			preset_touchTimer(PRESET_KIT_TIMER);
		}

		//use shuffle value from pattern
		//activeParameters[PAR_SHUFFLE] = seq_patternSet.shuffle[seq_activePattern];
		//seq_setShuffle(activeParameters[PAR_SHUFFLE]/127.f);

		//reset pattern position to pattern rotate starting position for the active pattern **PATROT
		// seq_setStepIndexToStart();

		//send the ack message to tell the front that a new pattern starts playing
		/*
		uart_sendFrontpanelByte(FRONT_SEQ_CC);
		uart_sendFrontpanelByte(FRONT_SEQ_CHANGE_PAT);
		uart_sendFrontpanelByte(seq_activePattern);
		*/

		//if(frontParser_midiMsg.data2 > 7) return;
		//ack message that the sequencer changed to the requested pattern

		//stop blinking pattern led
		led_setBlinkLed((uint8_t)(led_idx2StepLed(seq_activePattern)),0);
		//clear last pattern led



		menu_playedPattern = seq_activePattern;

		/*
		//step display follows pattern changes
		//if(parameter_values[PAR_FOLLOW] & FOLLOW_PATTERN ) {
		//Playing pattern is always the shown pattern. Makes more sense!
		if(1) {

			//update for song screen to follow patterns
			menu_songMenuPosition = seq_songPositionPointer;

			if( menu_activePage < PATTERN_LOAD_PAGE || menu_activePage > SONG_MODE_PAGE)
			{

				menu_setShownPattern(seq_activePattern);
				led_clearSequencerLeds();
				//query current sequencer step states and light up the corresponding leds
				const uint8_t trackNr = menu_getActiveVoice(); //max 6 => 0x6 = 0b110
				//uint8_t patternNr = menu_getViewedPattern(); //max 7 => 0x07 = 0b111
				//uint8_t value = (uint8_t)((trackNr<<4) | (patternNr&0x7));


				//frontPanel_sendData(LED_CC,LED_QUERY_SEQ_TRACK,value); muss gemacht werden
				//frontParser_updateTrackLeds(trackNr, patternNr);
				led_updateSeqLeds();
				activeParameters[PAR_TRACK_LENGTH] = seq_getTrackLength(trackNr);
				//parameter_values[PAR_TRACK_ROTATION] = seq_getTrackRotation(trackNr);

				//frontPanel_sendData(SEQ_CC,SEQ_REQUEST_PATTERN_PARAMS,frontParser_midiMsg.data2); muss auch gem,acht werdne!
				//parameter_values[PAR_PATTERN_BEAT] = seq_patternSet.seq_patternSettings[frontParser_shownPattern].changeBar;
				//parameter_values[PAR_PATTERN_NEXT] = seq_patternSet.seq_patternSettings[frontParser_shownPattern].nextPattern;
				menu_repaint();


			} else {
				//store the pending pattern update for shift button release handler
				menu_shownPattern = seq_activePattern;


			}
		}




		//if( (buttonHandler_getMode() == SELECT_MODE_PERF) || (buttonHandler_getMode() == SELECT_MODE_PAT_GEN) )
		if( (buttonHandler_getMode() == SELECT_MODE_PATTERN))
		{
			//only show pattern changes when in select pattern  mode

			led_clearSequencerLeds();
			//led_clearSelectLeds();
			led_clearAllBlinkLeds();
			// re init the LEDs showing active/viewed pattern
			led_initPatternSelectLeds();
			//led_setValue(1,LED_PART_SELECT1+frontParser_midiMsg.data2);
			menu_repaint();

		}
		else if(( (buttonHandler_getMode() == SELECT_MODE_SONG)))
		{
			//update song mode screen
			menu_repaintAll();
		}
		*/


		// send a pattern change message to midi/usb out
		seq_sendProgChg(seq_activePattern);


		// all notes off here since we are switching patterns
		voiceControl_noteOff(0xFF);

		//song mode - check for preload pattern bank
		/*
		if(seq_songModeEnabled)
		{
			seq_CheckIfNextPatternNeedsBankSwitch();
		}
		*/

	}
	else if(activeParameters[PAR_PATTERN_MODE] == SKIP_NEXT_KIT_AUTOLOAD)
	{
		activeParameters[PAR_PATTERN_MODE] = 1;
	}
	//moved song list display here to prevent skipping list on same consecutive patterns
	if(1) {

				//update for song screen to follow patterns (-1 = 255: the song hasn't started yet,
				//it starts at 0; never more than the 64 song slots)
				menu_songMenuPosition = seq_songPositionPointer < MAX_SONG_LENGTH ? seq_songPositionPointer : 0;

				if( menu_activePage < PATTERN_LOAD_PAGE || menu_activePage > SONG_MODE_PAGE)
				{

					menu_setShownPattern(seq_activePattern);
					led_clearSequencerLeds();
					//query current sequencer step states and light up the corresponding leds
					const uint8_t trackNr = menu_getActiveVoice(); //max 6 => 0x6 = 0b110
					//uint8_t patternNr = menu_getViewedPattern(); //max 7 => 0x07 = 0b111
					//uint8_t value = (uint8_t)((trackNr<<4) | (patternNr&0x7));


					//frontPanel_sendData(LED_CC,LED_QUERY_SEQ_TRACK,value); muss gemacht werden
					//frontParser_updateTrackLeds(trackNr, patternNr);
					led_updateSeqLeds();
					activeParameters[PAR_TRACK_LENGTH] = seq_getTrackLength(trackNr);
					//parameter_values[PAR_TRACK_ROTATION] = seq_getTrackRotation(trackNr);

					//frontPanel_sendData(SEQ_CC,SEQ_REQUEST_PATTERN_PARAMS,frontParser_midiMsg.data2); muss auch gem,acht werdne!
					//parameter_values[PAR_PATTERN_BEAT] = seq_patternSet.seq_patternSettings[frontParser_shownPattern].changeBar;
					//parameter_values[PAR_PATTERN_NEXT] = seq_patternSet.seq_patternSettings[frontParser_shownPattern].nextPattern;
					menu_repaint();


				} else {
					//store the pending pattern update for shift button release handler
					menu_shownPattern = seq_activePattern;

					//the song page shows the new song position
					if(menu_activePage == SONG_MODE_PAGE)
						menu_repaint();
				}
			}




			//if( (buttonHandler_getMode() == SELECT_MODE_PERF) || (buttonHandler_getMode() == SELECT_MODE_PAT_GEN) )
			if( (buttonHandler_getMode() == SELECT_MODE_PATTERN))
			{
				//only show pattern changes when in select pattern  mode

				led_clearSequencerLeds();
				//led_clearSelectLeds();
				led_clearAllBlinkLeds();
				// re init the LEDs showing active/viewed pattern
				led_initPatternSelectLeds();
				//led_setValue(1,LED_PART_SELECT1+frontParser_midiMsg.data2);
				menu_repaint();

			}
			else if(( (buttonHandler_getMode() == SELECT_MODE_SONG)))
			{
				//update song mode screen
				menu_repaintAll();
			}

  midi_process_block = 0;
}


//a track's length; a stored 0 means 16 (seq_triggerNextMasterStep, seq_getTrackLength). These
//readers used the byte as it is: a divisor, the longest-track key (upstream 4d0a4a1). noinline:
//some callers are in ITCM, one copy costs less of it than the rule in each of them.
__attribute__((noinline)) static uint8_t seq_trackLength(uint8_t pattern, uint8_t track)
{
	const uint8_t length = seq_patternSet.length[pattern][track];
	return length ? length : 16;		//one bar, not NUM_STEPS
}
//------------------------------------------------------------------------------
uint8_t seq_getLongestTrack()
{
	//the one that takes the longest: slow tracks count more
	uint8_t trackId = 0;
	uint16_t longest = 0;

	for(uint8_t i=0;i<NUM_TRACKS;i++)
	{
		const uint16_t length = (uint16_t)(seq_trackLength(seq_activePattern, i) * seq_getStepUnits(i));
		if(length > longest)
		{
			longest = length;
			trackId = i;
		}
	}
	return trackId;
}

int8_t getShiftValue(uint8_t in)
{
	switch(in)
	{
	case 0:
		return -7;
		break;

	case 1:
		return -6;
		break;

	case 2:
		return -5;
		break;

	case 3:
		return -4;
		break;

	case 4:
		return -3;
		break;

	case 5:
		return -2;
		break;

	case 6:
		return -1;
		break;

	default:
	case 7:
		return 0;
		break;

	case 8:
		return 1;
		break;

	case 9:
		return 2;
		break;

	case 10:
		return 3;
		break;

	case 11:
		return 4;
		break;

	case 12:
		return 5;
		break;

	case 13:
		return 6;
		break;

	case 14:
		return 7;
		break;
	}
}
uint32_t flamIdxToPattern(uint8_t flamIdx)
{
	switch(flamIdx)
	{
	default:
	case 0: //off
		return 0b100000000000000000000000;
		break;

	case 1: //x2
		return 0b100000000000100000000000;
		break;

	case 2: //x3
		return 0b100000001000000010000000;
		break;

	case 3: //x4
		return 0b100000100000100000100000;
		break;

	case 4: //x6
		return 0b100010001000100010001000;
		break;

	case 5: //x8
		return 0b100100100100100100100100;
		break;
	}
}
static uint8_t seq_conditionPlays(const uint8_t condition, const uint8_t pass)
{
	if(condition == 0)
		return 1;
	const uint8_t of = condition < 3 ? 2 : condition < 6 ? 3 : 4;
	const uint8_t first = condition < 3 ? 1 : condition < 6 ? 3 : 6;
	return pass % of == condition - first;
}
//does a step play? rnd: the step's random value, 1-100 (0: none yet). Its own probability times that of the track,
//and its condition. offset: of the step, see seq_playedStep
static uint8_t seq_stepPlays(const uint8_t track, const uint8_t step, const uint8_t rnd, const int8_t offset)
{
	const uint8_t condition = seq_patternSet.condition[seq_activePattern][track][step];
	if(condition && !seq_conditionPlays(condition, seq_playedPass(track, offset)))
		return 0;
	return (rnd ? rnd : 1) * 100 <= seq_patternSet.seq_subStepPattern[seq_activePattern][track][step].prob
						* seq_patternSet.trackPlay[seq_activePattern][track].prob;
}
//the velocity of a hit: that of the step, or a random one down to velRandom % below it (never silent)
static uint8_t seq_hitVolume(const uint8_t track, const uint8_t step)
{
	//a step that only plays in the Game of Life is as loud as the programmed one before it
	uint8_t from = step;
	const uint8_t length = seq_trackLength(seq_activePattern, track);
	for(uint8_t i=0;i<length && !seq_intIsMainStepActive(track, from, seq_activePattern);i++)
		from = from ? from - 1 : length - 1;
	const uint8_t vol = seq_patternSet.seq_subStepPattern[seq_activePattern][track][from].volume & STEP_VOLUME_MASK;
	const uint8_t range = (uint8_t)((vol * seq_patternSet.trackPlay[seq_activePattern][track].velRandom + 50) / 100);
	if(range == 0)
		return vol;
	return (uint8_t)(vol - GetRngValue() % (range < vol ? range + 1 : vol));
}
//------------------------------------------------------------------------------
//Humanizer. People don't scatter around the beat from hit to hit, they drift: their deviations
//are 1/f noise (H. Hennig et al., PLoS ONE 6(10), 2011). It is the sum of random values that change every
//step, every 2nd, 4th and 8th one (Voss). The sum of four is also close to a bell curve: at 100 %
//mostly within 7 ms, never more than 20 ms
#define SEQ_HUMANIZE_ROWS	4
#define SEQ_HUMANIZE_MAX	80		//0.25 ms
static int8_t seq_humanizeRow[NUM_TRACKS][SEQ_HUMANIZE_ROWS];
static uint8_t seq_humanizeStep[NUM_TRACKS];
static void seq_throwTiming(const uint8_t track, const uint8_t amount, const uint8_t mayBeEarly, SeqDice* dice)
{
	const uint8_t step = ++seq_humanizeStep[track];
	uint32_t random = GetRngValue();	//(it takes a while: one for all rows)
	int16_t sum = 0;
	for(uint8_t i=0;i<SEQ_HUMANIZE_ROWS;i++,random>>=8)
	{
		if((step & ((1u<<i)-1)) == 0)
			seq_humanizeRow[track][i] = (int8_t)((int32_t)((random & 0xFF) * 201 >> 8) - 100);
		sum += seq_humanizeRow[track][i];
	}
	float late = sum * amount * (SEQ_HUMANIZE_MAX / (SEQ_HUMANIZE_ROWS * 100.f * 100.f));
	if(late < 0.f && !mayBeEarly)
		late = 0.f;
	//whole ticks, and the rest as a delay
	const float tick = (1000.f * 60.f / 96.f * 4.f / SEQ_GRID) * seq_getStepUnits(track) / (seq_tempo ? seq_tempo : 120);
	const float ticks = floorf(late / tick);
	dice->ticks = (int8_t)(ticks < -23.f ? -23.f : ticks > 23.f ? 23.f : ticks);
	const float rest = late - ticks * tick;
	dice->delay = (uint16_t)rest;
}
//------------------------------------------------------------------------------
//Random notes: amount % of the steps play another note, 1 up to "range" notes of the scale away. The range grows
//from 1 to two octaves, all distances in it are as likely
__attribute__((noinline)) static int8_t seq_throwNote(const uint8_t amount)
{
	const uint32_t random = GetRngValue();
	if((random & 0xFFFF) * 100 >> 16 >= amount)
		return 0;
	const uint8_t range = (uint8_t)(1 + ((amount - 1) * (2 * scale_numNotes() - 1) + 49) / 99);
	const int8_t notes = (int8_t)(1 + ((random >> 16 & 0x7FFF) * range >> 15));
	return random >> 31 ? notes : (int8_t)-notes;
}
//------------------------------------------------------------------------------
//Conway's Game of Life on a track, like in Xynthesizr. A grid of its steps by up to 16 notes of the kit's scale, the edges
//are joined. Generation 0 is the pattern as programmed, the next one comes whenever the track starts over. A step
//plays if there is a living cell in its column, else it is silent. It never returns to the programmed pattern: when
//the cells stand still or die out, new ones come into the grid as it is
#define LIFE_MAX_ROWS	16
#define LIFE_MAX_STILL	2		//generations that repeat before new cells come in
#define LIFE_STIR		24		//generations until new cells come in anyway
#define LIFE_SILENT		0x80	//no living cell
static const int8_t seq_lifeShape[5][2] = {{0,0}, {0,1}, {1,1}, {-1,0}, {0,-1}};	//R-pentomino, the small shape that lives longest
static struct
{
	uint16_t column[NUM_STEPS];		//bit: row, 0 is the lowest note
	uint8_t row[NUM_STEPS];			//what each step plays, or played last and LIFE_SILENT
	uint32_t last[2];				//checksums of the last generations
	uint32_t steps;					//checksum of the programmed steps
	uint8_t rows;
	uint8_t middle;					//note of the row in the middle: the average of the track's steps
	uint8_t age;					//0: no cells yet, 1: the pattern as programmed, 2: developing
	uint8_t still;
	uint8_t stirred;				//generations since new cells came in
}seq_life[NUM_TRACKS];

static void seq_lifeEvolve(uint16_t* column, const uint16_t* old, const uint8_t columns, const uint8_t rows)
{
	const uint16_t all = (uint16_t)((1u << rows) - 1);
	for(uint8_t c=0;c<columns;c++)
	{
		//count the neighbours of all cells of the column at once: bit 0 and bit 1 of the number for each side
		uint16_t bit0[3], bit1[3];
		for(uint8_t i=0;i<3;i++)
		{
			const uint16_t cells = old[(c + columns-1 + i) % columns];
			const uint16_t up = (uint16_t)(cells << 1 | cells >> (rows-1)) & all;
			const uint16_t down = (uint16_t)(cells >> 1 | cells << (rows-1)) & all;
			const uint16_t same = i == 1 ? 0 : cells;		//a cell is not its own neighbour
			bit0[i] = up ^ down ^ same;
			bit1[i] = (up & down) | (same & (up | down));
		}
		const uint16_t odd = bit0[0] ^ bit0[1] ^ bit0[2];
		const uint16_t carry = (bit0[0] & bit0[1]) | (bit0[2] & (bit0[0] | bit0[1]));
		//2 or 3 neighbours: exactly one of the four twos
		const uint16_t twos = bit1[0] ^ bit1[1] ^ bit1[2] ^ carry;
		const uint16_t more = (bit1[0] & bit1[1]) | (bit1[2] & carry) | ((bit1[0] | bit1[1]) & (bit1[2] | carry));
		//3: born or stays, 2: stays
		column[c] = twos & (uint16_t)~more & (odd | old[c]);
	}
}
//note of a step with the coarse tuning of the voice
int16_t seq_playedPitch(const uint8_t track, const uint8_t note)
{
	const uint8_t slot = track < NUM_VOICE_SLOTS ? track : NUM_VOICE_SLOTS-1;
	return (voiceSlots[slot].u.c.osc.midiFreq>>8) + (note - SEQ_DEFAULT_NOTE);
}
static void seq_lifeAddShape(const uint8_t track, const uint8_t length, const uint8_t step, const uint8_t row, const uint8_t turn)
{
	const uint8_t rows = seq_life[track].rows;
	for(uint8_t i=0;i<5;i++)
	{
		int8_t x = seq_lifeShape[i][turn & 1];
		int8_t y = seq_lifeShape[i][!(turn & 1)];
		if(turn & 2) x = -x;
		if(turn & 4) y = -y;
		seq_life[track].column[(step + length + x) % length] |= (uint16_t)(1u << (row + rows + y) % rows);
	}
}
//Generation 0: a single cell would die at once, so every step brings a shape with its note in the middle. They are turned
//differently, else a pattern that repeats itself would do so forever
static void seq_lifeSeed(const uint8_t track, const uint8_t length)
{
	const uint8_t rows = seq_life[track].rows;
	const uint8_t middle = scale_quantize(seq_playedPitch(track, seq_life[track].middle));
	uint16_t turn = 0;
	memset(seq_life[track].column, 0, sizeof(seq_life[track].column));
	memset(seq_life[track].row, rows/2 | LIFE_SILENT, sizeof(seq_life[track].row));
	for(uint8_t s=0;s<length;s++)
	{
		if(!seq_intIsMainStepActive(track, s, seq_activePattern))
			continue;
		const uint8_t note = scale_quantize(seq_playedPitch(track, seq_patternSet.seq_subStepPattern[seq_activePattern][track][s].note));
		//(+ 16 octaves: never negative)
		const uint8_t row = (uint8_t)((rows/2 + scale_distance(middle, note) + 16*rows) % rows);
		seq_life[track].row[s] = row;
		turn += 40503;
		seq_lifeAddShape(track, length, s, row, turn >> 13);
	}
}
static void seq_lifeNextGeneration(const uint8_t track, const uint8_t length)
{
	//did the steps change?
	const uint8_t numNotes = scale_numNotes();
	uint32_t steps = (uint32_t)length << 8 | numNotes;
	uint16_t sum = 0, num = 0;
	for(uint8_t s=0;s<length;s++)
	{
		if(!seq_intIsMainStepActive(track, s, seq_activePattern))
			continue;
		const uint8_t note = seq_patternSet.seq_subStepPattern[seq_activePattern][track][s].note;
		steps = steps * 65599 + (uint32_t)(s << 8 | note);
		sum += note;
		num++;
	}
	if(num == 0)
	{
		seq_life[track].age = 0;		//nothing to begin with
		return;
	}
	if(seq_life[track].age == 0 || steps != seq_life[track].steps)
	{
		memset(&seq_life[track], 0, sizeof(seq_life[track]));
		seq_life[track].steps = steps;
		seq_life[track].middle = (uint8_t)((sum + num/2) / num);
		//(at most two octaves up and down in a scale with few notes)
		seq_life[track].rows = 4*numNotes < LIFE_MAX_ROWS ? 4*numNotes : LIFE_MAX_ROWS;
		seq_life[track].age = 1;
		seq_lifeSeed(track, length);
		return;
	}
	seq_life[track].age = 2;

	uint16_t old[NUM_STEPS];
	memcpy(old, seq_life[track].column, sizeof(old));
	seq_lifeEvolve(seq_life[track].column, old, length, seq_life[track].rows);
	uint32_t checksum = 0;
	uint8_t alive = 0;
	for(uint8_t c=0;c<length;c++)
	{
		alive += seq_life[track].column[c] != 0;
		checksum = checksum * 65599 + seq_life[track].column[c];
	}
	if(checksum == seq_life[track].last[0] || checksum == seq_life[track].last[1])
		seq_life[track].still++;
	else
		seq_life[track].still = 0;
	seq_life[track].last[1] = seq_life[track].last[0];
	seq_life[track].last[0] = checksum;
	if(alive <= length/8 || seq_life[track].still >= LIFE_MAX_STILL || ++seq_life[track].stirred >= LIFE_STIR)
	{
		seq_life[track].still = seq_life[track].stirred = 0;
		for(uint8_t i=0;i<=length/16;i++)
		{
			const uint32_t random = GetRngValue();
			seq_lifeAddShape(track, length, (uint8_t)((random & 0xFF) % length), (uint8_t)((random >> 8 & 0xFF) % seq_life[track].rows),
				random >> 16 & 7);
		}
	}

	for(uint8_t s=0;s<length;s++)
	{
		const uint8_t row = seq_life[track].row[s] & (uint8_t)~LIFE_SILENT;
		const uint16_t born = seq_life[track].column[s] & (uint16_t)~old[s];
		//one voice, one note: a new cell if there is one, so that every change is heard. Else the same as before, if it still lives
		const uint16_t cells = born ? born : seq_life[track].column[s];
		seq_life[track].row[s] = row | LIFE_SILENT;
		for(uint8_t d=0;d<LIFE_MAX_ROWS && cells;d++)
		{
			if(row + d < LIFE_MAX_ROWS && (cells >> (row + d) & 1))
				seq_life[track].row[s] = row + d;
			else if(row >= d && (cells >> (row - d) & 1))
				seq_life[track].row[s] = row - d;
			else
				continue;
			break;
		}
	}
}
//amount: % of the steps that follow the cells, always the same ones, spread over the track
static uint8_t seq_lifeMoves(const uint8_t step, const uint8_t length, const uint8_t amount)
{
	//golden ratio: any first few of them are far apart
	const uint16_t own = (uint16_t)((step + 1) * 40503u);
	uint8_t before = 0;
	for(uint8_t s=0;s<length;s++)
		before += (uint16_t)((s + 1) * 40503u) < own;
	const uint8_t moving = (uint8_t)((length * amount + 50) / 100);
	return before < (moving ? moving : 1);
}
//what a step plays in this generation
__attribute__((noinline)) static void seq_lifeNote(const uint8_t track, const uint8_t step, SeqDice* dice)
{
	const uint8_t noteRandom = seq_patternSet.trackPlay[seq_activePattern][track].noteRandom;
	dice->life = dice->cell = 0;
	dice->notes = 0;
	if(noteRandom == 0 || noteRandom > TRACK_NOTE_LIFE || seq_life[track].age < 2
		|| !seq_lifeMoves(step, seq_trackLength(seq_activePattern, track), (uint8_t)(noteRandom * 2)))
		return;
	const uint8_t row = seq_life[track].row[step];
	dice->cell = row & LIFE_SILENT ? SEQ_CELL_DEAD : SEQ_CELL_ALIVE;
	dice->notes = (int8_t)((row & (uint8_t)~LIFE_SILENT) - seq_life[track].rows/2);
	dice->life = seq_life[track].middle ? seq_life[track].middle : 1;
}
static uint8_t seq_stepIsOnNow(const uint8_t track, const uint8_t step)
{
	SeqDice dice;
	seq_lifeNote(track, step, &dice);
	return dice.cell == SEQ_CELL_NONE ? seq_intIsMainStepActive(track, step, seq_activePattern) : dice.cell == SEQ_CELL_ALIVE;
}
//------------------------------------------------------------------------------
static void seq_throwDice(const uint8_t track, const uint8_t step, const uint8_t mayBeEarly, SeqDice* dice)
{
	const TrackPlay* const play = &seq_patternSet.trackPlay[seq_activePattern][track];
	memset(dice, 0, sizeof(SeqDice));
	if(play->humanize)
		seq_throwTiming(track, play->humanize, mayBeEarly, dice);
	if(play->noteRandom > TRACK_NOTE_LIFE)
		dice->notes = seq_throwNote((uint8_t)((play->noteRandom - TRACK_NOTE_LIFE) * 2));
	else if(play->noteRandom)
	{
		//(a held loop repeats the same cells)
		if((step == 0 && seq_loop == PERF_NONE) || seq_life[track].age == 0)
			seq_lifeNextGeneration(track, seq_trackLength(seq_activePattern, track));
		seq_lifeNote(track, step, dice);
	}
	else
		seq_life[track].age = 0;		//switched on again: from the pattern
}
//a track goes on to its next step. first: the first one after the start or a pattern change, nobody could play it
//early. beforeEnd: the pattern may change after this step, so the next one must not be early
__attribute__((noinline)) static void seq_nextDice(const uint8_t track, const uint8_t first, const uint8_t beforeEnd)
{
	//(called before seq_stepIndex moves on)
	const uint8_t length = seq_trackLength(seq_activePattern, track);
	const uint8_t step = seq_stepIndex[track] + 1 >= length ? 0 : (uint8_t)(seq_stepIndex[track] + 1);
	if(step == 0)
		seq_pass[track] = (seq_pass[track] + 1) % STEP_NUM_PASSES;
	seq_dice[track].prev = seq_dice[track].current;
	seq_dice[track].current = seq_dice[track].next;
	//external clock: the step was too short for its last ticks, and the early hit in them: now on the beat
	if(seq_dice[track].current.ticks < 0 && seq_lastTickPlayed[track] < 24 + seq_dice[track].current.ticks)
		seq_dice[track].current.ticks = seq_dice[track].current.delay = 0;
	if(first)
	{
		memset(&seq_dice[track].prev, 0, sizeof(SeqDice));
		//the Game of Life starts anew from the steps
		seq_life[track].age = 0;
		seq_throwDice(track, step, 0, &seq_dice[track].current);
	}
	seq_throwDice(track, step + 1 >= length ? 0 : step + 1, !beforeEnd, &seq_dice[track].next);
}
static const SeqDice* seq_diceOf(const uint8_t track, const StepPosition stepPos)
{
	return stepPos == STEP_PREV ? &seq_dice[track].prev : stepPos == STEP_NEXT ? &seq_dice[track].next : &seq_dice[track].current;
}
//is there a hit in the step that a track plays now, before or after it? step: from seq_playedStep
static uint8_t seq_stepIsOn(const uint8_t track, const uint8_t step, const StepPosition stepPos)
{
	//a loop plays other steps than those the dice were thrown for
	if(seq_loop != PERF_NONE)
		return seq_stepIsOnNow(track, step);
	const uint8_t cell = seq_diceOf(track, stepPos)->cell;
	return cell == SEQ_CELL_NONE ? seq_intIsMainStepActive(track, step, seq_activePattern) : cell == SEQ_CELL_ALIVE;
}
//Timing of a step. Tracks 6 and 7 (closed and open hi-hat) share a voice, the last hit is the one that is heard. Do
//both play in a step, 6 moves with 7: it stays right before it, as without the humanizer, and never cuts it off (at the same speed)
#define SEQ_CLOSED_HAT	5
#define SEQ_OPEN_HAT	6
static const SeqDice* seq_timingOf(const uint8_t track, const StepPosition stepPos)
{
	if(track == SEQ_CLOSED_HAT && seq_speed[SEQ_CLOSED_HAT] == seq_speed[SEQ_OPEN_HAT] && !(seq_mutedTracks & (1<<SEQ_OPEN_HAT)) && seq_stepIndex[SEQ_OPEN_HAT] >= 0
		&& seq_stepIsOn(SEQ_OPEN_HAT, seq_playedStep(SEQ_OPEN_HAT, stepPos == STEP_PREV ? -1 : stepPos == STEP_NEXT ? 1 : 0), stepPos))
		return seq_diceOf(SEQ_OPEN_HAT, stepPos);
	return seq_diceOf(track, stepPos);
}
//how many ticks a step plays late (< 0: early): its own shift and the humanizer
static int8_t seq_stepShift(const uint8_t track, const uint8_t step, const StepPosition stepPos)
{
	//we have 24 pulses per step (96ppq) but only 8 possible shift values (0-7)
	const int8_t shift = (int8_t)(getShiftValue(seq_patternSet.seq_stepTiming[seq_activePattern][track][step].shift) * 3
			+ seq_timingOf(track, stepPos)->ticks);
	return shift < -23 ? -23 : shift > 23 ? 23 : shift;
}
//the note some notes of the kit's scale away from what the track plays with this one (its coarse tuning
//counts, as for the scale of the voice)
static uint8_t seq_moveNote(const uint8_t track, const uint8_t note, int8_t notes, const uint8_t life)
{
	const uint8_t slot = track < NUM_VOICE_SLOTS ? track : NUM_VOICE_SLOTS-1;
	const int16_t sum = seq_playedPitch(track, note);
	const int16_t from = life || scale_isOn(slot) ? scale_quantize(sum) : sum;
	for(uint8_t i=0;i<2;i++)
	{
		const int16_t to = scale_move(from, notes);
		const int16_t moved = note + to - sum;
		if(to >= 0 && to <= 127 && moved >= 0 && moved <= 127)
			return (uint8_t)moved;
		//out of range: the other way
		notes = (int8_t)-notes;
	}
	return note;
}
//------------------------------------------------------------------------------
//hits between two ticks. all: the next tick is here, nothing waits any longer
static void seq_playWaitingOf(const uint8_t track, const uint8_t all)
{
	const uint8_t what = seq_waiting[track].what;
	if(what == SEQ_WAIT_NOTHING || (!all && seq_running && (int32_t)(systick_ticks - seq_waiting[track].due) < 0))
		return;
	seq_waiting[track].what = SEQ_WAIT_NOTHING;
	if(what == SEQ_WAIT_OFF)
		voiceControl_noteOff(track);
	else if(seq_running)
		seq_triggerVoice(track, seq_waiting[track].vol, seq_waiting[track].note);
}
static void seq_playWaiting(const uint8_t all)
{
	for(uint8_t track=0;track<NUM_TRACKS;track++)
		seq_playWaitingOf(track, all);
}
static void seq_wait(const uint8_t track, const uint8_t what)
{
	seq_waiting[track].due = systick_ticks + seq_waiting[track].delay;
	seq_waiting[track].what = what;
}
//plays a hit of a step, or lets it wait
static uint8_t seq_hitNote(const uint8_t track, const uint8_t step, const StepPosition stepPos);
static void seq_playHit(const uint8_t track, const uint8_t step, const StepPosition stepPos)
{
	const uint8_t vol = seq_hitVolume(track, step);
	const uint8_t note = seq_hitNote(track, step, stepPos);
	seq_waiting[track].delay = seq_timingOf(track, stepPos)->delay;
	if(seq_waiting[track].delay == 0)
	{
		seq_triggerVoice(track, vol, note);
		return;
	}
	seq_waiting[track].vol = vol;
	seq_waiting[track].note = note;
	seq_wait(track, SEQ_WAIT_ON);
}
//------------------------------------------------------------------------------
//return pattern as 8 bit binary value (steps 0-7)
uint32_t seq_getShiftFlamPattern(const uint8_t track, uint8_t step, StepPosition stepPos)
{
#if 0
	const uint8_t length = seq_patternSet.length[seq_activePattern][track];
	const uint8_t nextStep = (step+1)%length;
	const uint8_t prevStep = step != 0 ? step - 1 : length-1;

	/* we have 3 possible step sources:
	 * - flammed AND positive shifted notes from the previous step
	 * - current step data
	 * - negative shifted data from the next step
	 */

	uint8_t prevStepActive = seq_intIsMainStepActive(track,prevStep,seq_activePattern);
	uint8_t currentStepActive = seq_intIsMainStepActive(track,step,seq_activePattern);
	uint8_t nextStepActive = seq_intIsMainStepActive(track,nextStep,seq_activePattern);


	const uint8_t flamCurrentStep = seq_patternSet.seq_stepTiming[seq_activePattern][track][step].flam;
	const uint8_t flamNextStep = seq_patternSet.seq_stepTiming[seq_activePattern][track][nextStep].flam;
	const uint8_t flamPrevStep = seq_patternSet.seq_stepTiming[seq_activePattern][track][prevStep].flam;
	const uint8_t shiftCurrentStep = seq_patternSet.seq_stepTiming[seq_activePattern][track][step].shift;
	const uint8_t shiftNextStep = seq_patternSet.seq_stepTiming[seq_activePattern][track][nextStep].shift;
	const uint8_t shiftPrevStep = seq_patternSet.seq_stepTiming[seq_activePattern][track][prevStep].shift;

	//calc flam step pattern
	StepPattern prev, current, next;

	//check probability
	if( (seq_rndValue[track].prev) > seq_patternSet.seq_subStepPattern[seq_activePattern][track][prevStep].prob ) prevStepActive = 0;
	if( (seq_rndValue[track].current) > seq_patternSet.seq_subStepPattern[seq_activePattern][track][step].prob ) currentStepActive = 0;
	if( (seq_rndValue[track].next) > seq_patternSet.seq_subStepPattern[seq_activePattern][track][nextStep].prob ) nextStepActive = 0;

	//add step pattern for active steps
	prev.StepData.prevStep = prevStepActive ? flamIdxToPattern(flamPrevStep) : 0;
	current.StepData.prevStep = currentStepActive ? flamIdxToPattern(flamCurrentStep) : 0;
	next.StepData.prevStep = nextStepActive ? flamIdxToPattern(flamNextStep) : 0;

	//add shift
	prev.completeData = shiftPrevStep >= 0 ? prev.completeData >> shiftPrevStep : prev.completeData << shiftPrevStep;
	current.completeData = shiftCurrentStep >= 0 ? current.completeData >> shiftCurrentStep : current.completeData << shiftCurrentStep;
	next.completeData = shiftNextStep >= 0 ? next.completeData >> shiftNextStep : next.completeData << shiftNextStep;

	//combine
	uint8_t pattern =  prev.StepData.currentStep | current.StepData.currentStep | next.StepData.currentStep;

	return pattern;
#else
		uint8_t currentStepActive = seq_stepIsOn(track, step, stepPos);
		if(!currentStepActive) return 0;


		const  uint8_t flamCurrentStep = seq_patternSet.seq_stepTiming[seq_activePattern][track][step].flam;
		int8_t shiftCurrentStep = seq_stepShift(track, step, stepPos);

		uint32_t stepPattern;

		//check probability
		switch(stepPos)
		{
		case STEP_PREV:
			if(!seq_stepPlays(track, step, seq_rndValue[track].prev, -1)) currentStepActive = 0;
			break;

		default:
		case STEP_CURRENT:
			if(!seq_stepPlays(track, step, seq_rndValue[track].current, 0)) currentStepActive = 0;
			break;

		case STEP_NEXT:
			if(!seq_stepPlays(track, step, seq_rndValue[track].next, 1)) currentStepActive = 0;
			break;
		}
		if(!currentStepActive) return 0;

		//add step pattern for active steps
		stepPattern = flamIdxToPattern(flamCurrentStep);

		//since we use this function to determine what to play at the current step, we have to look at different shifted sections depending of which step we calculate
		//i.e. we only play the data from the previous step, that was shifted into the current(next) step
		if(shiftCurrentStep == 0)
		{
			switch(stepPos)
			{
				case STEP_PREV:
					return 0;	//nothing from prev step is shifted forward to this one
					break;

				default:
				case STEP_CURRENT:
					return (stepPattern) & 0xFFFFFF;
					break;

				case STEP_NEXT:
					return 0;	//nothing from next step is shifted backwards to this one
					break;
			}
		}
		else if(shiftCurrentStep > 0)
		{
			switch(stepPos)
			{
				case STEP_PREV:
					//data from prev step is shifted forward to this one
					return (stepPattern << (24-shiftCurrentStep)) & 0xFFFFFF;
					break;

				default:
				case STEP_CURRENT:
					//data is shifted forward, but a rest remains in this step
					return (stepPattern >> shiftCurrentStep) & 0xFFFFFF;
					break;

				case STEP_NEXT:
					return 0;	//nothing from next step is shifted backwards to this one
					break;
			}
		}
		else
		{
			//make shift value positive
			shiftCurrentStep *= -1;
			switch(stepPos)
			{
				case STEP_PREV:
					//no data from prev step is shifted forward to this one
					return 0;
					break;

				default:
				case STEP_CURRENT:
					//data is shifted backwards, but a rest remains in this step
					return (stepPattern << shiftCurrentStep) & 0xFFFFFF;
					break;

				case STEP_NEXT:
					//data from next step is shifted backwards to this one
					return (stepPattern >> (24-shiftCurrentStep)) & 0xFFFFFF;
					break;
			}
		}
#endif
}

//------------------------------------------------------------------------------
//the note the hits of a step play. stepPos tells where the current step is relative to step: the step before (STEP_PREV,
//shifted forward), the step (STEP_CURRENT) or the step after (STEP_NEXT, shifted backwards)
static uint8_t seq_hitNote(const uint8_t track, const uint8_t step, const StepPosition stepPos)
{
	uint8_t note = seq_patternSet.seq_subStepPattern[seq_activePattern][track][step].note;
	const SeqDice* dice = seq_diceOf(track, stepPos);
	//a loop plays other steps than those the notes were thrown for: the cells of a step stay with it
	SeqDice looped = {0};
	const uint8_t noteRandom = seq_patternSet.trackPlay[seq_activePattern][track].noteRandom;
	if(seq_loop != PERF_NONE && noteRandom && noteRandom <= TRACK_NOTE_LIFE)
	{
		seq_lifeNote(track, step, &looped);
		dice = &looped;
	}
	if(dice->life)
		note = seq_moveNote(track, dice->life, dice->notes, 1);
	else if(dice->notes)
		note = seq_moveNote(track, note, dice->notes, 0);
	return note;
}
//------------------------------------------------------------------------------
//tracks whose own hits in the step cut off the shifted ones of the step before / of the next one
static uint8_t seq_chokeCurrent;
static uint8_t seq_chokeNext;
//the track's own ticks (24 per step) that fall into a tick of the grid: the first one, and how many there are (0: none, the step is
//longer than a 1/16). looped: of the step that is heard, in a loop maybe another one
static uint8_t seq_ownTick(const uint8_t track, const uint8_t idx, const uint8_t looped, uint8_t* count)
{
	const uint8_t units = seq_getStepUnits(track);
	uint8_t ticks;		//since the start of the step
	if(looped && seq_loop != PERF_NONE)
	{
		seq_unit[track] = idx / 2;
		ticks = (uint8_t)((seq_loopStart[seq_loop][track] + seq_loopUnit(track, 0)) % units * 2 + idx % 2);
	}
	else if(idx < 2 * seq_stepAt[track])
	{
		//(after MIDI continue: the step begins later in this grid step)
		*count = 0;
		return 0;
	}
	else
		ticks = (uint8_t)(idx - 2 * seq_stepAt[track]);
	//own tick n comes n * units/SEQ_GRID ticks after the start
	const uint8_t first = (uint8_t)((ticks * SEQ_GRID + units - 1) / units);
	*count = (uint8_t)(((ticks + 1) * SEQ_GRID + units - 1) / units - first);
	return first;
}
//which hits a track has in a tick of the grid. Three possible sources:
// - flammed AND positive shifted notes from the previous step
// - current step data
// - negative shifted data from the next step
enum { SEQ_HIT_PREV = 1, SEQ_HIT_CURRENT = 2, SEQ_HIT_NEXT = 4 };
static uint8_t seq_hitsAt(const uint8_t track, const uint8_t idx)
{
	uint8_t count;
	const uint8_t first = seq_ownTick(track, idx, 1, &count);
	if(count == 0)
		return 0;
	const uint32_t ticks = ((1UL<<count) - 1) << (24 - first - count);
	uint8_t hits = 0;
	if(seq_getShiftFlamPattern(track, seq_playedStep(track, 1), STEP_NEXT) & ticks)
		hits |= SEQ_HIT_NEXT;
	if(seq_getShiftFlamPattern(track, seq_playedStep(track, 0), STEP_CURRENT) & ticks)
		hits |= SEQ_HIT_CURRENT;
	if(seq_getShiftFlamPattern(track, seq_playedStep(track, -1), STEP_PREV) & ticks)
		hits |= SEQ_HIT_PREV;
	return hits;
}
static void seq_playTrackTick(const uint8_t track, const uint8_t idx)
{
	//the step index is -1 until the first step (e.g. with external clock)
	if(seq_stepIndex[track] < 0)
		return;
	uint8_t count;
	const uint8_t last = seq_ownTick(track, idx, 0, &count);
	seq_lastTickPlayed[track] = (uint8_t)(last + count - 1);
	seq_ticksPlayed[track] = (uint8_t)(last + count);

	//loop 1/32: both halves of the grid step play what is in either of them
	const uint8_t half = seq_loop == PERF_LOOP_32;
	const uint8_t tick = half ? idx % 12 : idx;
	uint8_t count2 = 0;
	if(half)
		seq_ownTick(track, tick + 12, 1, &count2);
	const uint8_t own = seq_ownTick(track, tick, 1, &count);
	if(count == 0 && count2 == 0)
		return;
	const uint8_t bit = (uint8_t)(1<<track);
	if((own == 0 && count) || (seq_loop != PERF_NONE && idx == 0) || (half && idx == 12))
	{
		seq_chokeCurrent &= (uint8_t)~bit;
		seq_chokeNext &= (uint8_t)~bit;
	}
	if(seq_mutedTracks & bit)
		return;

	uint8_t hits = seq_hitsAt(track, tick);
	if(half && hits == 0)
		hits = seq_hitsAt(track, tick + 12);

	//priority: next > current > prev
	StepPosition stepPos;
	int8_t offset;
	if(hits & SEQ_HIT_NEXT)
	{
		seq_chokeNext |= bit;
		stepPos = STEP_NEXT;
		offset = 1;
	}
	else if((hits & SEQ_HIT_CURRENT) && !(seq_chokeNext & bit))
	{
		seq_chokeCurrent |= bit;
		stepPos = STEP_CURRENT;
		offset = 0;
	}
	else if((hits & SEQ_HIT_PREV) && !((seq_chokeNext | seq_chokeCurrent) & bit))
	{
		stepPos = STEP_PREV;
		offset = -1;
	}
	else
	{
		if(lastWasNoteOn[track])
		{
			lastWasNoteOn[track] = 0;
			if(midiVoice_isTrack(track))	//these have a gate time
				return;
			if(seq_waiting[track].delay)
				seq_wait(track, SEQ_WAIT_OFF);
			else
				voiceControl_noteOff(track);
		}
		return;
	}
	lastWasNoteOn[track] = 1;
	seq_playHit(track, seq_playedStep(track, offset), stepPos);
}
//the next tick of a track is here: nothing waits any longer
static void seq_endWaiting(const uint8_t track, const uint8_t idx)
{
	uint8_t count = 1;
	if(seq_stepIndex[track] >= 0)
		seq_ownTick(track, idx, 0, &count);
	if(count)
		seq_playWaitingOf(track, 1);
}
//------------------------------------------------------------------------------
//Tracks with steps between the 1/16 (3/4, 3/2, x2, x4) have a clock of their own within the grid step. The ticks of the others
//come at once at the start of a shuffled step, as its time is short: those steps would fall together. This way they divide the
//time there is
static uint8_t seq_isFree(const uint8_t track)
{
	return seq_getStepUnits(track) % SEQ_GRID != 0;
}
static uint32_t seq_freeStart;
static float seq_freeLate;			//how late this start was
static float seq_freeTime;			//of the grid step in systick_ticks
static void seq_startFreeTracks(void)
{
	seq_freeTick = SEQ_LAST_TICK;
	for(uint8_t track=0;track<NUM_TRACKS;track++)
	{
		if(seq_isFree(track))
			seq_freeTick = 0;
	}
	//shuffle: every second grid step comes up to 16 ticks later
	const float ticks = 24.f + (seq_masterStepCnt & 1 ? 16.f : -16.f) * seq_shuffle;
	seq_freeTime = ticks * (1000.f * 60.f / 96.f * 4.f) / (seq_tempo ? seq_tempo : 120);
	seq_freeStart = seq_lastTick;
	seq_freeLate = seq_tickLate;
}
static void seq_advanceTrack(const uint8_t track);
static void seq_showPosition(void);
static void seq_playFreeTick(const uint8_t idx)
{
	for(uint8_t track=0;track<NUM_TRACKS;track++)
	{
		if(seq_isFree(track))
			seq_endWaiting(track, idx);
	}
	for(uint8_t track=0;track<NUM_TRACKS;track++)
	{
		if(!seq_isFree(track))
			continue;
		if(seq_stepIndex[track] >= 0 && idx == 2 * (seq_stepAt[track] + seq_getStepUnits(track)))
		{
			seq_advanceTrack(track);
			if(track == frontParser_activeTrack)
				seq_showPosition();
		}
		seq_playTrackTick(track, idx);
	}
}
//from seq_tick: the ticks that are due
__attribute__((noinline)) static void seq_playFreeTracks(void)
{
	if(!seq_running || seq_freeTick >= SEQ_LAST_TICK)
		return;
	const float due = ((float)(systick_ticks - seq_freeStart) + seq_freeLate) * 24.f / seq_freeTime;
	while(seq_freeTick < SEQ_LAST_TICK && seq_freeTick + 1 <= due)
		seq_playFreeTick(++seq_freeTick);
}
//the next grid step is here
__attribute__((noinline)) static void seq_finishFreeTracks(void)
{
	//no more steps to come in this one: with external clock it often comes a little early
	if(seq_freeTick >= 18)
	{
		while(seq_freeTick < SEQ_LAST_TICK)
			seq_playFreeTick(++seq_freeTick);
	}
	seq_freeTick = SEQ_LAST_TICK;
	//much too early: go on without a sound, but in time
	for(uint8_t track=0;track<NUM_TRACKS;track++)
	{
		while(seq_stepIndex[track] >= 0 && seq_stepAt[track] + seq_getStepUnits(track) < SEQ_GRID)
			seq_advanceTrack(track);
	}
}
//------------------------------------------------------------------------------
void seq_processFlam(uint8_t idx)
{
	seq_updateLoop(idx);
	if(!seq_running)
	{
		seq_playWaiting(1);
		//(MIDI continue: early hits of the next step were not missed by a short step)
		memset(seq_lastTickPlayed, idx, NUM_TRACKS);
		return;
	}
	if(idx == 0)
		seq_startFreeTracks();

	//tracks with their own clock: only the first tick
	for(uint8_t track=0;track<NUM_TRACKS;track++)
	{
		if(idx == 0 || !seq_isFree(track))
			seq_endWaiting(track, idx);
	}
	for(uint8_t track=0;track<NUM_TRACKS;track++)
	{
		if(idx == 0 || !seq_isFree(track))
			seq_playTrackTick(track, idx);
	}
}
//------------------------------------------------------------------------------
static uint8_t seq_storedSpeed(const uint8_t track)
{
	const uint8_t speed = seq_patternSet.trackPlay[seq_activePattern][track].speed;
	return speed < NUM_TRACK_SPEEDS ? speed : TRACK_SPEED_DEFAULT;
}
//where a track is after clock grid steps from the start, before seq_nextStep. The step index is that of the step before, if one
//begins there (-1: of the last pass)
static void seq_placeTrack(const uint8_t track, const uint32_t clock, int8_t* step, int8_t* at, uint8_t* pass)
{
	const uint8_t units = seq_getStepUnits(track);
	const uint8_t length = seq_trackLength(seq_activePattern, track);
	const uint32_t steps = clock * SEQ_GRID / units;
	const uint8_t into = (uint8_t)(clock * SEQ_GRID % units);
	*step = (int8_t)(steps % length);
	*pass = (uint8_t)(steps / length % STEP_NUM_PASSES);
	*at = (int8_t)(SEQ_GRID - into);
	if(into == 0)
	{
		*at = (int8_t)(SEQ_GRID - units);
		if((*step)-- == 0)
			*pass = (*pass + STEP_NUM_PASSES - 1) % STEP_NUM_PASSES;
	}
}
//a new pattern, or the speed was changed while it plays: the track goes on where it would be if it had always had this speed. So
//it is in time with the others again, whatever it had before
__attribute__((noinline)) static void seq_updateSpeeds(void)
{
	for(uint8_t track=0;track<NUM_TRACKS;track++)
	{
		const uint8_t speed = seq_storedSpeed(track);
		if(speed == seq_speed[track])
			continue;
		seq_speed[track] = speed;
		if(seq_stepIndex[track] < 0)
			continue;
		seq_placeTrack(track, seq_clock, &seq_stepIndex[track], &seq_stepAt[track], &seq_pass[track]);
		seq_wrapped &= (uint8_t)~(1<<track);
		const uint8_t length = seq_trackLength(seq_activePattern, track);
		if(seq_stepIndex[track] < 0)
			seq_stepIndex[track] = (int8_t)(length - 1);
		//they were thrown for other steps
		if(seq_stepAt[track] + seq_getStepUnits(track) != SEQ_GRID)
			seq_throwDice(track, (uint8_t)seq_stepIndex[track], 0, &seq_dice[track].current);
		seq_throwDice(track, seq_stepIndex[track] + 1 >= length ? 0 : (uint8_t)(seq_stepIndex[track] + 1), 0, &seq_dice[track].next);
	}
}
//------------------------------------------------------------------------------
//the next grid step, counted from the start of the longest track. 0: it starts over
__attribute__((noinline)) static uint16_t seq_nextMasterStep(void)
{
	const uint8_t track = seq_getLongestTrack();
	const uint8_t wrapped = seq_wrapped & (1<<track);
	seq_wrapped = 0;
	if(seq_stepIndex[track] < 0)
		return 0;
	const uint8_t next = (uint8_t)(seq_stepIndex[track] + 1);
	const uint8_t starts = seq_stepAt[track] + seq_getStepUnits(track) == SEQ_GRID;
	//(a track may start over between two 1/16: the pattern ends at the next one)
	if(wrapped || (starts && ((next & 0x3f) == 0 || next >= seq_trackLength(seq_activePattern, track))))
		return 0;
	return (uint16_t)((seq_gridUnit(track) + SEQ_GRID) / SEQ_GRID);
}
//------------------------------------------------------------------------------
//a track goes on to its next step
__attribute__((noinline)) static void seq_advanceTrack(const uint8_t track)
{
	const uint8_t units = seq_getStepUnits(track);
	const uint8_t first = seq_stepIndex[track] < 0;
	const int8_t at = first ? 0 : (int8_t)(seq_stepAt[track] + units);
	const uint8_t beforeEnd = seq_masterPos + at + units
		>= seq_trackLength(seq_activePattern, seq_longest) * seq_getStepUnits(seq_longest);
	seq_nextDice(track, first, beforeEnd);
	seq_ticksPlayed[track] = 0;
	seq_stepAt[track] = at;
	seq_unit[track] = (uint8_t)at;
	//increment the step index
	seq_stepIndex[track]++;
	//if end is reached reset track to step 0
	if(seq_stepIndex[track] >= seq_trackLength(seq_activePattern, track) || (seq_stepIndex[track] & 0x3f) == 0)
	{
		seq_stepIndex[track] = 0;
		if(at)
			seq_wrapped |= (uint8_t)(1<<track);
	}

	if(seq_mutedTracks & (1<<track))
		return;
	const uint8_t played = seq_playedStep(track, 0);
	const uint8_t programmed = seq_intIsMainStepActive(track,played,seq_activePattern);
	if(!programmed && !seq_stepIsOn(track, played, STEP_CURRENT))
		return;
	// **RECORD if we are in erase mode (shift clear while record and playing)
	// and this is the active track on the front, we erase the note value
	if(programmed && seq_eraseActive && track==frontParser_activeTrack)
	{
		//sub steps are ditched, so only remove main step
		seq_setMainStep(seq_activePattern, frontParser_activeTrack, played,0);
		//if steps are shown, (active bar) turn off LED
		if( (played >= (menu_activeBar*16)) && (played < (menu_activeBar+1)*16))
		{
			led_setValue(0,led_idx2StepLed(played%16));
		}
		return;
	}
	//every step gets a random value (probability)
	seq_rndValue[track].prev = seq_rndValue[track].current;
	seq_rndValue[track].current = seq_rndValue[track].next;
	seq_rndValue[track].next = GetRngValue()% 100 + 1; //value between 0 and 100
}
//------------------------------------------------------------------------------
//a track at the start of a grid step
__attribute__((noinline)) static void seq_gridStep(const uint8_t track)
{
	seq_unit[track] = 0;
	if(seq_stepIndex[track] < 0 || seq_stepAt[track] + seq_getStepUnits(track) == 0)
		seq_advanceTrack(track);

	//---- check if the roll mode has to trigger the voice (0xff: oneshot). Its rate is in 1/16, whatever the track's speed is
	if(seq_rollRate!=0xff && (seq_rollState & (1<<track)) && (seq_gridUnit(track)/SEQ_GRID % seq_rollRate)==0)
	{
		const uint8_t vol = ROLL_VOLUME;
		const uint8_t note = seq_patternSet.seq_subStepPattern[seq_activePattern][track][seq_stepIndex[track] & (NUM_STEPS-1)].note;
		seq_triggerVoice(track,vol,note);

		seq_addNote(track,vol, note); // todo should this be note or should it be SEQ_DEFAULT_NOTE (before my change it would have been SEQ_DEFAULT_NOTE)
	}
}
//------------------------------------------------------------------------------
//step LEDs of the selected track: the running light and the bar it is in
__attribute__((noinline)) static void seq_showPosition(void)
{
	//TODO can maybe be combined with pattern change follow above?!
	//step display follows bars
	if(activeParameters[PAR_FOLLOW] & FOLLOW_BAR ) {

		//only update if bar changed
		if(menu_activeBar != seq_stepIndex[menu_getActiveVoice()]/16)
		{
			if( menu_activePage < PATTERN_LOAD_PAGE || menu_activePage > SONG_MODE_PAGE)
			{
				menu_setShownPattern(seq_activePattern);
				led_clearSequencerLeds();
				//query current sequencer step states and light up the corresponding leds
				const uint8_t trackNr = menu_getActiveVoice(); //max 6 => 0x6 = 0b110

				//update menu_activeBar and Bar LEDs
				menu_activeBar = seq_stepIndex[trackNr]/16;

				led_updateSeqLeds();
			}
		}
	}

	//display the current step
	const uint8_t shownPattern = menu_getViewedPattern();
	const uint8_t playedPattern = menu_playedPattern;

	const uint8_t stepIdx = seq_stepIndex[frontParser_activeTrack];

	const uint8_t isOnActivePage = (stepIdx >= menu_activeBar*16) && (stepIdx < (menu_activeBar*16+16));

	if( (shownPattern == playedPattern) && (isOnActivePage)) {
		//only update chaselight LED when in step edit mode
		if( (menu_activePage < MENU_MIDI_PAGE) || menu_activePage == PERF_PAGE ||menu_activePage == SEQ_PAGE || menu_activePage == EUKLID_PAGE) {
			led_setActive_step(stepIdx%16);
		}
	} else {
		led_clearActive_step();
	}
}
//------------------------------------------------------------------------------
void seq_MidiSyncQueue(uint8_t cnt)
{

	seq_prescaleCounter = cnt;
	trigger_reset(1);
	seq_lastTick = systick_ticks;



	//seq_calcDeltaT(seq_tempo, isStepShuffled);
	if(seq_tempo !=0)
	{
		seq_calcDeltaT(seq_tempo, 0);
	}

}


IN_ITCM_RAM void seq_nextStep()
{
  midi_process_block = 1;
	led_blinkHandler(); //blink leds in sync to tempo/seq

	if(!seq_running)
		return;
	seq_playWaiting(1);		//(they belong to the step before)
	//with external clock the next step often comes just before the last tick of this one, where slightly early hits are
	if(seq_getExtSync() && (seq_prescaleCounter == 22 || seq_prescaleCounter == 23))
		for(uint8_t tick=seq_prescaleCounter;tick<24;tick++)
			seq_processFlam(tick);
	seq_finishFreeTracks();
	seq_updateSpeeds();

	seq_masterStepCnt++;

	//---- calc master step position (in 1/16) from the track that takes the longest (make sure all bars play before
	//the pattern changes). 0: it starts over -----
	const uint16_t masterStepPos = seq_nextMasterStep();

	//-------- check if the master track has ended and check if a pattern switch is necessary --------
	if(masterStepPos == 0)
	{
		if(seq_activePattern == seq_pendingPattern)
		{
			//check pattern settings if we have to auto change patterns
			seq_pendingPattern = seq_determineNextPattern(1);
			/*
			if(seq_pendingPattern >= SEQ_NEXT_RANDOM)
			{
				uint8_t limit = seq_pendingPattern - SEQ_NEXT_RANDOM +2;
				uint8_t rnd = GetRngValue() % limit;
				seq_pendingPattern = rnd;
			}
			*/
			if(seq_pendingPattern == SONG_LOOP)
			{
				//reset to song start
				seq_pendingPattern = seq_activeSong[0];
				seq_songPositionPointer = 0;
				seq_songRepeatsLeft = 0;
			}
			//the end of the song, or a loop to a song that has no pattern before its
			//end/loop mark (that played "pattern 65" and edits went past the patterns)
			if(seq_pendingPattern >= MAX_PATTERN)
			{
				seq_setRunning(0);
				//make sure pending pattern does not remain at 64 resulting in a seg fault.
				seq_pendingPattern = seq_activeSong[0];
				if(seq_pendingPattern >= MAX_PATTERN) seq_pendingPattern  = 0;
				//like pressing stop: MIDI stop, notes off, position reset, and tell
				//the front panel (it still showed running, so the next start press stopped)
				seq_resetPosition();
				uart_sendFrontpanelByte(FRONT_SEQ_CC);
				uart_sendFrontpanelByte(FRONT_SEQ_RUN_STOP);
				uart_sendFrontpanelByte(0);
				return;
			}

		}

		// a new pattern is about to start
		// set pendingPattern active
		seq_setPendingPatternActive();

    midi_process_block = 0;
	}

	//---------- now check if the master track is at a full beat position to flash the start/stop button --------
	if((masterStepPos&3) == 0)
	{
		//&32 <=> %32
		//a quarter beat occured (multiple of 4 steps in the 16 step pattern)
		//turn on the start/stop led (beat indicator)
		led_setValue(1,LED_START_STOP);

	}
	else if ((masterStepPos&3) == 1)
	{
		//TODO datenmenge zur front reduzieren
		//turn it of again on the next step
		led_setValue(0,LED_START_STOP);
	}

	//--------- Time to process the single tracks -------------------------
	//trigger_clockTick(seq_stepIndex[0]+1);
//	trigger_clockTick(1, 0);

	seq_loopClock++;
	seq_updateSpeeds();		//(of a new pattern)
	seq_longest = seq_getLongestTrack();
	for(uint8_t i=0;i<NUM_TRACKS;i++)
		seq_stepAt[i] -= SEQ_GRID;
	seq_masterPos = (uint16_t)(seq_gridUnit(seq_longest) % (seq_trackLength(seq_activePattern, seq_longest) * seq_getStepUnits(seq_longest)));
	for(uint8_t i=0;i<NUM_TRACKS;i++)
		seq_gridStep(i);
	seq_clock++;
	seq_showPosition();

	// check mtc, which might stop the sequencer if we haven't seen one in a while
	midiParser_checkMtc();

}
//------------------------------------------------------------------------------
uint8_t seq_getExtSync()
{
	return seq_isSyncExternal;
}
//------------------------------------------------------------------------------
void seq_setExtSync(uint8_t isExt)
{
	seq_isSyncExternal = isExt;
}
//------------------------------------------------------------------------------
void seq_armAutomationStep(uint8_t stepNr, uint8_t track,uint8_t isArmed)
{
	if(isArmed) {
		seq_armedArmedAutomationStep 	= stepNr;
		seq_armedArmedAutomationTrack 	= track;
	} else {
		seq_armedArmedAutomationStep 	= -1;
		seq_armedArmedAutomationTrack 	= -1;
	}
}
//------------------------------------------------------------------------------
void seq_setDeltaT(float delta)
{
	seq_deltaT = delta;
}
//------------------------------------------------------------------------------

/*This is called from IRQ handler when an external clock tick is received
 * master steps are used to keep the sync with the external clocks
 * a master step is a step that is directly triggered by the external clock signal.
 * non master steps are derived from the internaly calculated phase accumulator.
 * spacing is defined by the prescaler value
 * - with 32ppq every step is a master step
 * - with 4ppq only every 8th step is a master step
 * We set the next step index to a value - 1 because seq_nextStep() will
 * increment the value itself
 */
void seq_triggerNextMasterStep(uint8_t stepSize)
{
	uint8_t i, sn, len;
	for(i=0;i<NUM_TRACKS;i++) {
		len = seq_patternSet.length[seq_activePattern][i];
		if(!len) // length of 0 means length of 16 (since we are using 4 bits)
			len=16;
		len *= 8; // need length in steps

		if(seq_lastMasterStep[i] == 0) // need to set it so next step will inc it to 0
			sn=len-1; // set to last step before wrap around, effectively 0
		else
			sn=seq_lastMasterStep[i]-1; // adjust for seq_nextStep

		// establish the next step for this track for the sequencer
		seq_stepIndex[i] = sn;

		// save the position where we will trigger on the next external clock tick.
		// wrap around if we would exceed our track length
		seq_lastMasterStep[i] += stepSize;
		if(seq_lastMasterStep[i] >= len)
			seq_lastMasterStep[i] -= len;

		//set time to next step to zero, forcing the sequencer to process the next step now
		seq_setDeltaT(-1);
	}
}
//------------------------------------------------------------------------------
/*
void seq_resetDeltaAndTick()
{
	//if there are unplayed steps jump over them
	while(!seq_isNextStepSyncStep())
	{
		seq_nextStep();
	}

	//is shuffle delay necessary?

	if(seq_shuffle != 0)
	{
		//seq_deltaT = 0;^

		seq_deltaT 	= (1000*60)/seq_tempo; 	//bei 12 = 500ms = time for one beat
		seq_deltaT /= 96.f; //we run the internal clock at 96ppq -> seq clock 32 ppq == prescaler 3, midi clock 24 ppq == prescale 4
		seq_deltaT *= 4;

		seq_lastTick = systick_ticks;

		uint8_t stepInHalfBeat = seq_masterStepCnt&0xf;
		const float shuffleFactor = seq_shuffleTable[stepInHalfBeat] * seq_shuffle;
		const float originalDeltaT = seq_deltaT;

		seq_deltaT = shuffleFactor * originalDeltaT * 16.f;
		seq_lastShuffle = shuffleFactor;

		if(seq_deltaT <= 0)
		{
			seq_nextStep();
			seq_lastTick = systick_ticks;
			seq_calcDeltaT(seq_tempo);
		} else
		{
			seq_delayedSyncStepFlag =1;
		}

		seq_prescaleCounter = 0;

	}
	else
	{
		//play next sync step
		seq_nextStep();

		seq_lastTick = systick_ticks;
		seq_calcDeltaT(seq_tempo);

		seq_prescaleCounter = 0;
	}


}
*/
//------------------------------------------------------------------------------
//returns how many % [0:99] of the current step have elapsed (time to next step)
// used for MIDI recording quantisation.
// if current step is elapsed more than 50%, record step to next step
float seq_getElapsedStepTimePercent(uint8_t trackNr)
{
		// not really exact, but close enough for the midi record purpose
		return seq_ticksPlayed[trackNr] / 23.f * 100.f;
}
//------------------------------------------------------------------------------
/** call periodically to check if the next step has to be processed */

/*IN_ITCM_RAM*/ void seq_tick()
{
	//the ticks missed meanwhile follow right after (seq_deltaT keeps the rest)
	if(seq_loadingKit)
		return;
	seq_playWaiting(0);
	seq_playFreeTracks();

	if(seq_getExtSync())
	{

		if(sync_delayedStepTimer != 0)
		{
			if(systick_ticks >= sync_delayedStepTimer)
			{
				sync_delayedStepTimer = 0;
				seq_nextStep();
				seq_prescaleCounter=0;

				seq_MidiSyncQueue(0);
			}
		}
#if !HANDLE_SEQ_IN_CLOCK_INTERRUPT
			while(trigger_clockReceived != 0) //analogue clock
			{
				trigger_clockReceived--;

				//trigger_prescalerClockInput
				//seq_nextStep();

					uint8_t isStepShuffled = seq_getMasterStepCnt()%2 == 1;

					if(isStepShuffled)
					{
						float dt = seq_getDeltaTShuffleDelay(seq_getBpm());
						sync_delayedStepTimer = systick_ticks + dt;
					}
					else
					{
						seq_nextStep();
						//seq_MidiSyncQueue(0);
						seq_prescaleCounter=0;
						seq_MidiSyncQueue(0);
					}


				//reset internal clock cycle for next step
				//seq_prescaleCounter=0;
			}

			//midi clock flam stuff
			if(systick_ticks-seq_lastTick >= seq_deltaT)
			{


				float rest = systick_ticks-seq_lastTick - seq_deltaT;
				seq_lastTick = systick_ticks;
				seq_tickLate = rest;



				//seq_calcDeltaT(seq_tempo, isStepShuffled);
				if(seq_tempo !=0)
				{
					seq_calcDeltaT(seq_tempo, 0);
				}
				//isStepShuffled = 0;
				seq_deltaT = seq_deltaT - rest;

				//do not autorun, internal clock used to upscale 24ppq MIDI clock for flam processing
				if(seq_prescaleCounter!=24)
				{


					//if(seq_prescaleCounter==12)
					if(seq_isRunning()==1)
					{
							trigger_clockTick(0, seq_prescaleCounter);
					}

					//flam

					// if((seq_prescaleCounter%3) == 0)
					 {
							seq_processFlam(seq_prescaleCounter);
					 }

					//seq_processFlam(seq_prescaleCounter);

					seq_prescaleCounter++;
					/*
					if(seq_prescaleCounter==23)
					{
						isStepShuffled = seq_masterStepCnt%2 == 1;
					}*/
					if(seq_prescaleCounter>=24)
					{
						//reset is done by midi or analogue clock
						//seq_prescaleCounter=0;


					}
				}
			}

			//TODO this has to be properly implemented once the clock in ppq prescaler is implemented as well
			//should work the same way as the midi implementation with uscaling the clock accordingly
			/*
			if(seq_prescaleCounter==12)
			{
					trigger_clockTick(0);
			}

			//flam
			 if((seq_prescaleCounter%3) == 0)
			 {
					seq_processFlam(seq_prescaleCounter/3);
			 }
			 */


#endif
	}
	else
	{
		if(seq_deltaT == -1)
		{
			seq_deltaT = 32000;
			seq_nextStep();

			return;
		}

		if(systick_ticks-seq_lastTick >= seq_deltaT)
		{

			float rest = systick_ticks-seq_lastTick - seq_deltaT;
#if CPU_METER
			if(seq_isRunning())
				cpuMeter_seqTickLate(rest);
#endif
			seq_lastTick = systick_ticks;
			seq_tickLate = rest;



			seq_calcDeltaT(seq_tempo, isStepShuffled);
			isStepShuffled = 0;
			seq_deltaT = seq_deltaT - rest;
			//-1 means "wait for the next external clock" (see above)
			if(seq_deltaT == -1)
				seq_deltaT = -0.5f;



			//if((seq_prescaleCounter%SEQ_PRESCALER_MASK) == 0)
			if(seq_prescaleCounter == 0)
			{


				if(seq_getExtSync()) {

					//MIDI sync is handled directly from clockSync.c functions

	#if 0
					//for external sync we have a ratio of 3/4 ppq/steps
					//so when the 3rd ppq is received we have to activate the 4th step etc
					//advance only 2 steps automatically, then wait for sync message
					if(seq_isNextStepSyncStep()==0) {
						seq_delayedSyncStepFlag = 0;

						seq_nextStep();

					}
	#endif
				} else {
				//	seq_flamCnt = 0;
					seq_nextStep();
				}
			}



			//else if(seq_prescaleCounter==12)
			if(seq_isRunning())
			{
					trigger_clockTick(0, seq_prescaleCounter);
			}

			//flam

			// if((seq_prescaleCounter%3) == 0)
			 {
					seq_processFlam(seq_prescaleCounter);
			 }

			//seq_processFlam(seq_prescaleCounter);

			if(!seq_getExtSync()) //only send internal MIDI clock to output when external sync is off
			{
				if((seq_prescaleCounter%MIDI_PRESCALER_MASK) == 0)
				{
					seq_sendRealtime(MIDI_CLOCK);
				}
			}
			seq_prescaleCounter++;
			if(seq_prescaleCounter==23)
			{
				isStepShuffled = seq_masterStepCnt%2 == 1;
			}
			if(seq_prescaleCounter>=24)
			{
				seq_prescaleCounter=0;


			}
		}
	}

}

//------------------------------------------------------------------------------
void seq_setQuantisation(uint8_t value)
{
	seq_quantisation = value;
}
//------------------------------------------------------------------------------
void seq_toggleStep(uint8_t voice, uint8_t stepNr, uint8_t patternNr)
{
	if((seq_patternSet.seq_subStepPattern[patternNr][voice][stepNr].volume&STEP_ACTIVE_MASK)==0)
	{
		seq_patternSet.seq_subStepPattern[patternNr][voice][stepNr].volume |= STEP_ACTIVE_MASK;
	} else {
		seq_patternSet.seq_subStepPattern[patternNr][voice][stepNr].volume &= ~STEP_ACTIVE_MASK;
	}
}
//------------------------------------------------------------------------------
void seq_toggleMainStep(uint8_t voice, uint8_t stepNr, uint8_t patternNr)
{
	const uint8_t bar 	= stepNr / 16;
	const uint8_t shift = stepNr - bar*16;
	seq_patternSet.seq_mainSteps[bar][patternNr][voice] ^= (1<<shift);
}
//------------------------------------------------------------------------------
void seq_setMainStep(uint8_t patternNr, uint8_t voice, uint8_t stepNr, uint8_t onOff)
{
	const uint8_t bar 	= stepNr / 16;
	const uint8_t shift = stepNr - bar*16;

	if(onOff)
	{
		seq_patternSet.seq_mainSteps[bar][patternNr][voice] |= (1<<shift);
	}
	else
	{
		seq_patternSet.seq_mainSteps[bar][patternNr][voice] &= ~(1<<shift);
	}
}
//------------------------------------------------------------------------------
// this appears unused
//void seq_setStep(uint8_t voice, uint8_t stepNr, uint8_t onOff)
//{
//	if(onOff)
//	{
//		seq_patternSet.seq_subStepPattern[seq_activePattern][voice][stepNr].volume |= STEP_ACTIVE_MASK;
//	}
//	else
//	{
//		seq_patternSet.seq_subStepPattern[seq_activePattern][voice][stepNr].volume &= ~STEP_ACTIVE_MASK;
//	}
//}
//------------------------------------------------------------------------------
uint8_t seq_isRunning() {
	return seq_running;
}
//------------------------------------------------------------------------------
uint8_t seq_isLoadingKit(void)
{
	return seq_loadingKit;
}
//------------------------------------------------------------------------------
void seq_savePosition(void)
{
	memcpy(seq_saved.stepIndex, seq_stepIndex, NUM_TRACKS);
	memcpy(seq_saved.stepAt, seq_stepAt, NUM_TRACKS);
	memcpy(seq_saved.pass, seq_pass, NUM_TRACKS);
	seq_saved.clock = seq_clock;
	seq_saved.masterStepCnt = seq_masterStepCnt;
	seq_saved.valid = 1;
}
//------------------------------------------------------------------------------
void seq_setSavedPosition(uint16_t position)
{
	for(uint8_t i=0;i<NUM_TRACKS;i++)
	{
		seq_speed[i] = seq_storedSpeed(i);
		seq_placeTrack(i, position, &seq_saved.stepIndex[i], &seq_saved.stepAt[i], &seq_saved.pass[i]);
	}
	seq_saved.clock = position;
	seq_saved.masterStepCnt = (uint8_t)position;
	seq_saved.valid = 1;
}
//------------------------------------------------------------------------------
uint8_t seq_restorePosition(void)
{
	if(!seq_saved.valid)
		return 0;
	seq_saved.valid = 0;
	memcpy(seq_stepIndex, seq_saved.stepIndex, NUM_TRACKS);
	memcpy(seq_stepAt, seq_saved.stepAt, NUM_TRACKS);
	memcpy(seq_pass, seq_saved.pass, NUM_TRACKS);
	seq_clock = seq_saved.clock;
	seq_masterStepCnt = seq_saved.masterStepCnt;
	return 1;
}
//------------------------------------------------------------------------------
void seq_resetPosition()
{
	led_resetBlinkTimer();

	// reset all track rotations to 0. We are not saving rotated value. it's a performance tool.
	/*
	uint8_t i;
	for(i=0;i<NUM_TRACKS;i++) {
		seq_patternSet.seq_patternLengthRotate[seq_activePattern][i].rotate=0;
		// let the front know this is happening


		parameter_values[PAR_TRACK_ROTATION] = seq_getTrackRotation(i);
		menu_repaint(); // TODO we might not need this
	}
	*/

	//reset song position bar counter
	seq_lastShuffle = 0;
//	seq_barCounter = 0;
	seq_masterStepCnt = 0;
	seq_saved.valid = 0;
	seq_songPositionPointer = -1;
	seq_songRepeatsLeft = 0;
	//so the next seq_tick call will trigger the next step immediately
	seq_deltaT = 0;
	seq_sendRealtime(MIDI_STOP);

	// send notes off on all channels that have notes playing and reset our bitmap to reflect that
	voiceControl_noteOff(0xFF);

	trigger_reset(0);
	//trigger_allOff();


	// if mtc was doing it's thing, tell it to stop it.
	midiParser_checkMtc();


	// set start points back to default (happens on start and stop. needs to happen on start
		// in case the user has entered a rotate value while stopped)
		seq_setStepIndexToStart();
}
//------------------------------------------------------------------------------
void seq_setRunning(uint8_t isRunning)
{
	seq_running = isRunning;
	//jump to 1st step if sequencer is stopped
	if(!seq_running)
	{
		preset_touchTimer(PRESET_PAT_TIMER);
		sampleSource_stopAll();
		//moved to seq_resetPosition()
	} else {
		//abort pattern save timer, since seq is running again...
		preset_touchTimer(PRESET_STOP_PAT_TIMER);

		trigger_clockReceived = 0;
		seq_prescaleCounter = 0;
		seq_sendRealtime(MIDI_START);
		trigger_reset(1);
	}

	/*
	// set start points back to default (happens on start and stop. needs to happen on start
	// in case the user has entered a rotate value while stopped)
	seq_setStepIndexToStart();
	*/
	seq_setStepIndexToStart();

}
//------------------------------------------------------------------------------
uint8_t seq_isSongModeEnabled(void)
{
	return seq_songModeEnabled;
}
//------------------------------------------------------------------------------
void seq_setSongModeEnabled(uint8_t onOff)
{
	seq_songModeEnabled = onOff;
	if(onOff)
	{
		seq_songPositionPointer = -1; //because nextStep() will first increase it
		seq_songRepeatsLeft = 0;
		//the song page shows where the song starts
		menu_songMenuPosition = 0;
		//the first step starts the song (at slot 0) only if no other pattern change is waiting:
		//that one would play first and the song page showed position 255 meanwhile
		if(!seq_running)
			seq_pendingPattern = seq_activePattern;
	}
}
//------------------------------------------------------------------------------
void seq_addPatternToSong(uint8_t patternNr)
{
	seq_activeSong[menu_songMenuPosition] = patternNr;
	if(menu_songMenuPosition < (MAX_SONG_LENGTH-1))
	{
		menu_songMenuPosition++;
	}
}
//------------------------------------------------------------------------------
void seq_deleteRow()
{
	 //seq_songData[NUM_KIT_SLOTS][MAX_SONG_LENGTH];
	for(int i=menu_songMenuPosition; i < MAX_SONG_LENGTH-1 ;i++)
	{
		seq_activeSong[i] = seq_activeSong[i+1];
	}

}
//------------------------------------------------------------------------------
void seq_insertRow()
{
	//for(int i=menu_songMenuPosition; i < MAX_SONG_LENGTH-1 ;i++)
	for(int i=MAX_SONG_LENGTH-1; i > menu_songMenuPosition ;i--)
	{
		seq_activeSong[i] = seq_activeSong[i-1];
	}
}
//------------------------------------------------------------------------------
static uint8_t seq_intIsStepActive(uint8_t voice, uint8_t stepNr, uint8_t patternNr)
{
	//return ((seq_patternSet.seq_subStepPattern[patternNr][voice][stepNr].volume & STEP_ACTIVE_MASK) > 0);

	//TODO since we don't have substeps anymore, we can probably ditch the whole active flag/mask thing
	return 1;
}
// above will be inlined, below is for ext linkage
uint8_t seq_isStepActive(uint8_t voice, uint8_t stepNr, uint8_t patternNr)
{
	return seq_intIsStepActive(voice,stepNr,patternNr);
}

//------------------------------------------------------------------------------
static uint8_t seq_intIsMainStepActive(uint8_t voice, uint8_t mainStepNr, uint8_t pattern)
{
	const uint8_t bar = mainStepNr / 16;
	const uint8_t shift = mainStepNr - bar*16;
	return (seq_patternSet.seq_mainSteps[bar][pattern][voice] & (1<<shift)) > 0;
}
// above is inlined below for ext linkage
uint8_t seq_isMainStepActive(uint8_t voice, uint8_t mainStepNr, uint8_t pattern)
{
	return seq_intIsMainStepActive(voice, mainStepNr, pattern);
}

//------------------------------------------------------------------------------
IN_ITCM_RAM void seq_setMute(uint8_t trackNr, uint8_t isMuted)
{
	if(trackNr==7)
	{
		//unmute all
		seq_mutedTracks = 0;
	} else {
		//mute/unmute tracks
		if(isMuted) {
			//mute track
			seq_mutedTracks |= (1<<trackNr);
			// turn off the midi note that may be playing on that track
			voiceControl_noteOff(trackNr);
			sampleSource_stopTrack(trackNr);
		} else {
			//unmute track
			seq_mutedTracks &= ~(1<<trackNr);
		}
	}
};
//------------------------------------------------------------------------------
uint8_t seq_isTrackMuted(uint8_t trackNr)
{
	if(seq_mutedTracks & (1<<trackNr) )
	{
		return 1;
	}
	return 0;
}
//------------------------------------------------------------------------------
// given a pattern and a track:
// this sends the main step info (which main steps are on/off) in addition
// to the length of the track
/*
void seq_sendMainStepInfoToFront(uint16_t stepNr)
{
	//the absolute number of patterns
	const uint8_t currentPattern	= stepNr / 7;
	const uint8_t currentTrack  	= stepNr - currentPattern*7;

	uint16_t dataToSend = seq_patternSet.seq_mainSteps[currentPattern][currentTrack];

	uart_sendFrontpanelSysExByte(  dataToSend	  & 0x7f); //1st 7 bit
	uart_sendFrontpanelSysExByte( (dataToSend>>7) & 0x7f); //2nd 7 bit
	uart_sendFrontpanelSysExByte( (dataToSend>>14)& 0x7f); //last 2 bit

	// send the track length
	uart_sendFrontpanelSysExByte( seq_patternSet.seq_patternLengthRotate[currentPattern][currentTrack].length);

}
*/
//--------------------------------------------------------------------
/** this one is more complicated than the 14 bit upper/lower nibble when transmitting the requested step number via SysEx.
 * because we have to transmit seven 8-bit values that make up the StepStruct we have to pack the data clever into the 7-bit
 * SysEx packets.
 *
 * first we send the lower 7-bit of all 7 values
 * then we transmit an additional 7-bit value containing all the MSBs from the previous seven values.
 *
 * 1st - (value1 & 0x7f)
 * 2nd - (value2 & 0x7f)
 * 3rd - (value3 & 0x7f)
 * 4th - (value4 & 0x7f)
 * 5th - (value5 & 0x7f)
 * 6th - (value6 & 0x7f)
 * 7th - (value7 & 0x7f)
 *
 * 8th - (0 MSB7 MSB6 MSB5 MSB4 MSB3 MSB2 MSB1)
 */
void seq_sendStepInfoToFront(uint16_t stepNr)
{

	//decode the step number
	//the step number is between 0 and NUMBER_STEPS*NUM_TRACKS*NUM_PATTERN = 64*7*8 = 7168 steps
	// stepNr / 64 = absolute number of patterns (each track has 8 patterns * 7 tracks)
	// numPatterns / 8 = the current track

	//the absolute number of patterns
	const uint8_t absPat 			= stepNr/NUM_STEPS;
	const uint8_t currentTrack 		= absPat / 8;
	const uint8_t currentPattern 	= absPat - currentTrack*8;
	const uint8_t currentStep		= stepNr - absPat*NUM_STEPS;

	//encode the data and send it back
	Step *dataToSend = &seq_patternSet.seq_subStepPattern[currentPattern][currentTrack][currentStep];

	uart_sendFrontpanelSysExByte(dataToSend->volume	& 0x7f);
	uart_sendFrontpanelSysExByte(dataToSend->prob	& 0x7f);
	uart_sendFrontpanelSysExByte(dataToSend->note	& 0x7f);

	uart_sendFrontpanelSysExByte(dataToSend->param1Nr	& 0x7f);
	uart_sendFrontpanelSysExByte(dataToSend->param1Val	& 0x7f);

	uart_sendFrontpanelSysExByte(dataToSend->param2Nr	& 0x7f);
	uart_sendFrontpanelSysExByte(dataToSend->param2Val	& 0x7f);

	//now the MSBs from all 7 values
	uart_sendFrontpanelSysExByte( 	(((dataToSend->volume 	& 0x80)>>7) |
									((dataToSend->prob	 	& 0x80)>>6) |
									((dataToSend->note	 	& 0x80)>>5) |
									((dataToSend->param1Nr	& 0x80)>>4) |
									((dataToSend->param1Val	& 0x80)>>3) |
									((dataToSend->param2Nr	& 0x80)>>2) |
									((dataToSend->param2Val	& 0x80)>>1))&0x7f
									);
}
//-------------------------------------------------------------------------------
void seq_setRoll(uint8_t voice, uint8_t onOff)
{
	if(voice >= 7) return;

	if(onOff) {
		seq_rollState |= (1<<voice);
		//if seq is stopped, always use oneshot mode
		if((seq_rollRate == 0xff) || (seq_isRunning() == 0) ) {
			//trigger one shot
			seq_triggerVoice(voice,ROLL_VOLUME,SEQ_DEFAULT_NOTE);
			//record roll notes
			seq_addNote(voice,ROLL_VOLUME,SEQ_DEFAULT_NOTE);
		}
	} else {
		seq_rollState &= ~(1<<voice);
	}
};
//--------------------------------------------------------------------------------
void seq_setRollRate(uint8_t rate)
{
	/*
	0 - one shot immediate trigger

	{"1/1"},
	{"1/2"},
	{"1/4"},
	{"1/8"},
	{"16"},
	{"24"},
	{"32"},
	{"48"},
	{"64"},
	{"128"},
	{"1/3"},
	{"1/6"},
	{"12"},
				*/

	switch(rate)
	{
	case 0:
		seq_rollRate = 0xfe;
		break;
	case 1: // 1/1
		seq_rollRate = 15;
		break;

	case 2: // 1/2
		seq_rollRate = 7;
		break;



	case 3:// 1/4
		seq_rollRate = 3;
			break;



	case 4:// 1/8
			seq_rollRate = 1;
			break;


default:
	case 5:// 1/16
		seq_rollRate = 0;
			break;
/*
	case 6: // 1/24
		seq_rollRate = 0x05;
		break;

	case 7:// 1/32
		seq_rollRate = 0x03;
		break;

	case 8:// 1/48
		seq_rollRate = 0x02;
		break;

	case 9://1/64
		seq_rollRate = 0x01;
		break;

	case 10://1/128
		seq_rollRate = 0x00;
		break;

	case 11:// 1/3
		seq_rollRate = 0x6;
			break;
	case 12:// 1/6
		seq_rollRate = 0x31;
			break;
	case 13:// 1/12
		seq_rollRate = 0x0a;
			break;
			*/
	}
	seq_rollRate +=1; //is there a reason for this offset here? seems the value could be assigned directly!?!

}
//------------------------------------------------------------------------
/** quantize a step to the seq_quantisation value*/
/*
#define QUANT(x) (NUM_STEPS/x)
static int8_t seq_quantize(int8_t step)
{
	uint8_t quantisationMultiplier=1;
	switch(seq_quantisation)
	{
	case QUANT_8:
		quantisationMultiplier = QUANT(8);
		break;

	case QUANT_16:
		quantisationMultiplier = QUANT(16);
		break;

	case QUANT_32:
		quantisationMultiplier = QUANT(32);
		break;

	case QUANT_64:
		quantisationMultiplier = QUANT(64);
		break;

	case NO_QUANTISATION:
	default:
		return step;
		break;
	}

	//now calc the quantisation
	float frac = step/(float)quantisationMultiplier;
	int8_t itg = (int8_t)frac;
	frac = frac - itg;

	if(frac>=0.5f)
	{
		return ((itg + 1)*quantisationMultiplier)&0x7f;
	}
	return itg*quantisationMultiplier;
}
*/

//------------------------------------------------------------------------
uint8_t seq_isAutomationStepArmed()
{
	if(seq_armedArmedAutomationStep	!= -1) return 1;
	return 0;
}
//------------------------------------------------------------------------
void seq_recordAutomation(uint8_t voice, uint8_t dest, uint8_t value)
{
	//(the step index is -1 while stopped)
	if(seq_recordActive && seq_stepIndex[voice] >= 0)
	{
		//uint8_t quantizedStep = seq_quantize(seq_stepIndex[voice]);
		const uint8_t step = seq_stepIndex[voice];

		//only record to active steps
		/*

		if( seq_intIsMainStepActive(voice,quantizedStep/8,seq_activePattern) &&
				seq_intIsStepActive(voice,quantizedStep,seq_activePattern))
			*/
		if( seq_intIsMainStepActive(voice,step,seq_activePattern) )
		{
      if(seq_activeAutomTrack == 0) {
        seq_patternSet.seq_subStepPattern[seq_activePattern][voice][step].param1Nr = dest;
        seq_patternSet.seq_subStepPattern[seq_activePattern][voice][step].param1Val = value;
      } else {
        seq_patternSet.seq_subStepPattern[seq_activePattern][voice][step].param2Nr = dest;
        seq_patternSet.seq_subStepPattern[seq_activePattern][voice][step].param2Val = value;
      }
      
      // seq_patternSet.seq_subStepPattern[seq_activePattern][voice][step].paramNr[seq_activeAutomTrack] = dest;
      // seq_patternSet.seq_subStepPattern[seq_activePattern][voice][step].paramVal[seq_activeAutomTrack] = value;
      
		}
	}

	if( (seq_armedArmedAutomationStep	!= -1) && (seq_armedArmedAutomationTrack != -1) )
	{
		//step button is held down
		//-> set step automation parameters
		if(seq_activeAutomTrack == 0) {
			seq_patternSet.seq_subStepPattern[seq_activePattern]
			                                  [seq_armedArmedAutomationTrack]
			                                   [seq_armedArmedAutomationStep].param1Nr = dest;
			seq_patternSet.seq_subStepPattern[seq_activePattern]
			                                  [seq_armedArmedAutomationTrack]
			                                   [seq_armedArmedAutomationStep].param1Val = value;
		} else {
			seq_patternSet.seq_subStepPattern[seq_activePattern]
			                                  [seq_armedArmedAutomationTrack]
			                                   [seq_armedArmedAutomationStep].param2Nr = dest;
			seq_patternSet.seq_subStepPattern[seq_activePattern]
			                                  [seq_armedArmedAutomationTrack]
			                                   [seq_armedArmedAutomationStep].param2Val = value;
		}
	}
}

PatternSet* get_seq_patternSet_p(void)
{
  return &seq_patternSet;
}

//------------------------------------------------------------------------
void seq_addNote(uint8_t trackNr,uint8_t vel, uint8_t note)
{
	uint8_t targetPattern;
	Step *stepPtr;
	//only record notes when seq is running and recording
	if(seq_running && seq_recordActive)
	{
		//const int8_t quantizedStep = seq_quantize(seq_stepIndex[trackNr]);

		uint8_t step = seq_stepIndex[trackNr];
		int8_t quantizedStep = (seq_getElapsedStepTimePercent(trackNr) >= 50.f) ? seq_stepIndex[trackNr] + 1 : seq_stepIndex[trackNr];



		// **RECORD fix for recording across patterns
		if(step==0 && seq_stepIndex[trackNr] > (NUM_STEPS/2)) {
			// this means that we hit a note in 2nd half of the bar and quantization pushed
			// the note to position 0 of the next bar.
			// need to see if there is about to be a pattern change so that the note
			// ends up on 0 of the next pattern
			targetPattern=seq_determineNextPattern(0);

		} else
			targetPattern=seq_activePattern;

		//special care must be taken when recording midi notes!
		//since per default the 1st substep of a mainstep cluster is always active
		//we will get double notes when a substep other than ss1 is recorded
		/*
		if(!seq_intIsMainStepActive(trackNr, step, targetPattern))
		{
			//if the mainstep is not active, we clear the 1st substep
			//to prevent double notes while recording
			seq_patternSet.seq_subStepPattern[targetPattern][trackNr][(quantizedStep/8)*8].volume 	&= ~STEP_ACTIVE_MASK;
		}
		*/

		//limit to track length
		quantizedStep = quantizedStep%seq_trackLength(targetPattern, trackNr);
		if(step != quantizedStep)
		{
			step = quantizedStep;
			seq_stepToSkip[trackNr] = step;
		}

		//set the current step in the requested track active
		stepPtr=&seq_patternSet.seq_subStepPattern[targetPattern][trackNr][step];
		stepPtr->note 		= note;				// note (was SEQ_DEFAULT_NOTE)
		stepPtr->volume		= vel;				// new velocity
		stepPtr->prob		= 100;				// 100% probability
		stepPtr->volume 	|= STEP_ACTIVE_MASK;

		//activate corresponding main step
		seq_setMainStep(targetPattern, trackNr, step,1);

		if( (frontParser_shownPattern == targetPattern) && ( frontParser_activeTrack == trackNr) && (menu_activeBar == (step/16)) )
		{

			if(menu_activePage != PERF_PAGE) //do not show active steps on perf. page
			{
				//limit to 16 steps
				uint8_t stepNr = (uint8_t)(step%16);
				uint8_t led = 0;
				switch(stepNr)
				{
					case 0:
						led = LED_STEP1;
						break;
					case 1:
						led = LED_STEP2;
						break;
					case 2:
						led = LED_STEP3;
						break;
					case 3:
						led = LED_STEP4;
						break;
					case 4:
						led = LED_STEP5;
						break;
					case 5:
						led = LED_STEP6;
						break;
					case 6:
						led = LED_STEP7;
						break;
					case 7:
						led = LED_STEP8;
						break;
					case 8:
						led = LED_STEP9;
						break;
					case 9:
						led = LED_STEP10;
						break;
					case 10:
						led = LED_STEP11;
						break;
					case 11:
						led = LED_STEP12;
						break;
					case 12:
						led = LED_STEP13;
						break;
					case 13:
						led = LED_STEP14;
						break;
					case 14:
						led = LED_STEP15;
						break;
					case 15:
						led = LED_STEP16;
						break;


				}
				led_setValue(1,led);
			}
		}
	}
}

//------------------------------------------------------------------------
// **RECORD erase a main step and all it's sub steps on the active pattern
// for the specified voice
/*
static void seq_eraseStepAndSubSteps(const uint8_t voice, const uint8_t mainStep)
{
	uint8_t i;
	// turn off the main step
	seq_setMainStep(seq_activePattern, voice, mainStep,0);

	// turn off all substeps
	for(i=(uint8_t)(mainStep*8);i<(uint8_t)((mainStep+1)*8);i++) {
		seq_resetNote(&seq_patternSet.seq_subStepPattern[seq_activePattern][voice][i]);
	}

	// first substep needs to be made active
	seq_patternSet.seq_subStepPattern[seq_activePattern][voice][(uint8_t)(mainStep*8)].volume |= STEP_ACTIVE_MASK;

	//if( (frontParser_shownPattern == seq_activePattern) && ( frontParser_activeTrack == voice) )
	//{
		// todo if the pattern is shown on the front, update the leds
		// 		figure out. Right now it clears the LED's after shift is released... which is fine for now.
	//}

}
*/

//------------------------------------------------------------------------
void seq_setRecordingMode(uint8_t active)
{
	seq_recordActive = active;
}

void seq_setErasingMode(uint8_t active)
{
	seq_eraseActive = active;
}

//------------------------------------------------------------------------------
// reset a step to it's default state
static void seq_resetNote(Step *step)
{
	step->note 		= SEQ_DEFAULT_NOTE;
	step->param1Nr 	= NO_AUTOMATION;
	step->param1Val = 0;
	step->param2Nr	= NO_AUTOMATION;
	step->param2Val	= 0;
	step->prob		= 100;
	step->volume	= 127; // clears active bit as well
}
//------------------------------------------------------------------------------
//(not the speed: like the length, it stays when the steps are reset)
static void seq_resetTrackPlay(uint8_t trackNr, uint8_t pattern)
{
	seq_patternSet.trackPlay[pattern][trackNr].prob = TRACK_PROB_DEFAULT;
	seq_patternSet.trackPlay[pattern][trackNr].velRandom = TRACK_VEL_RANDOM_DEFAULT;
	seq_patternSet.trackPlay[pattern][trackNr].humanize = TRACK_HUMANIZE_DEFAULT;
	seq_patternSet.trackPlay[pattern][trackNr].noteRandom = TRACK_NOTE_RANDOM_DEFAULT;
}
//------------------------------------------------------------------------------
void seq_resetSteps(uint8_t trackNr, uint8_t pattern)
{
	for(uint8_t k=0;k<NUM_STEPS;k++)
	{
		Step* const step = &seq_patternSet.seq_subStepPattern[pattern][trackNr][k];
		const uint8_t active = step->volume & STEP_ACTIVE_MASK;
		seq_resetNote(step);
		step->volume |= active;
		seq_patternSet.seq_stepTiming[pattern][trackNr][k].shift = 7;   // 7 = no shift
		seq_patternSet.condition[pattern][trackNr][k] = 0;
	}
	seq_resetTrackPlay(trackNr, pattern);
}
//------------------------------------------------------------------------------
void seq_clearTrack(uint8_t trackNr, uint8_t pattern)
{
	int k;
	for(k=0;k<NUM_STEPS;k++)
	{
		seq_resetNote(&seq_patternSet.seq_subStepPattern[pattern][trackNr][k]);

		seq_patternSet.seq_stepTiming[pattern][trackNr][k].flam = 0;
		seq_patternSet.seq_stepTiming[pattern][trackNr][k].shift = 7;   // 7 = no shift
		seq_patternSet.condition[pattern][trackNr][k] = 0;

		//every 1st step in a substep pattern active
		if( (k%8) == 0)
			seq_patternSet.seq_subStepPattern[pattern][trackNr][k].volume |= STEP_ACTIVE_MASK ;
	}

	// all main steps off for this track
	for(uint8_t i=0;i<NUM_BARS;i++)	seq_patternSet.seq_mainSteps[i][pattern][trackNr] = 0;

	//**PATROT all pattern rotations off and all patterns set to length 16
	seq_patternSet.length[pattern][trackNr]=16;
	seq_patternSet.trackPlay[pattern][trackNr].speed = TRACK_SPEED_DEFAULT;

	seq_resetTrackPlay(trackNr, pattern);

}
//------------------------------------------------------------------------------
void seq_clearPattern(uint8_t pattern)
{
	int i;
	for(i=0;i<NUM_TRACKS;i++)
		seq_clearTrack(i, pattern);
}

//------------------------------------------------------------------------------
void seq_clearAutomation(uint8_t trackNr, uint8_t pattern, uint8_t automTrack)
{
	int k;

	if(automTrack==0)
	{
		for(k=0;k<NUM_STEPS;k++)
		{
			seq_patternSet.seq_subStepPattern[pattern][trackNr][k].param1Nr 	= NO_AUTOMATION;
			seq_patternSet.seq_subStepPattern[pattern][trackNr][k].param1Val 	= 0;
		}
	} else {
		for(k=0;k<NUM_STEPS;k++)
		{
			seq_patternSet.seq_subStepPattern[pattern][trackNr][k].param2Nr		= NO_AUTOMATION;
			seq_patternSet.seq_subStepPattern[pattern][trackNr][k].param2Val	= 0;
		}
	}
}
//------------------------------------------------------------------------------
void seq_copyTrack(uint8_t srcNr, uint8_t dstNr, uint8_t pattern)
{
	// todo this fn and the next are very similar. Add a new fn that takes src, dest track and src, dest pat
	// and then have these two fn's call it instead.
	int k;
	Step *src, *dst;
	for(k=0;k<NUM_STEPS;k++)
	{
		dst=&seq_patternSet.seq_subStepPattern[pattern][dstNr][k];
		src=&seq_patternSet.seq_subStepPattern[pattern][srcNr][k];
		dst->note		= src->note;
		dst->param1Nr 	= src->param1Nr;
		dst->param1Val 	= src->param1Val;
		dst->param2Nr	= src->param2Nr;
		dst->param2Val	= src->param2Val;
		dst->prob		= src->prob;
		dst->volume		= src->volume;

		seq_patternSet.seq_stepTiming[pattern][dstNr][k] = seq_patternSet.seq_stepTiming[pattern][srcNr][k];
		seq_patternSet.condition[pattern][dstNr][k] = seq_patternSet.condition[pattern][srcNr][k];
	}

	// copy which main steps are on/off
	for(uint8_t i=0;i<NUM_BARS;i++)	seq_patternSet.seq_mainSteps[i][pattern][dstNr] = seq_patternSet.seq_mainSteps[i][pattern][srcNr];

	// copy length and rotation offset from source track
	seq_patternSet.length[pattern][dstNr] = seq_patternSet.length[pattern][srcNr];
	seq_patternSet.trackPlay[pattern][dstNr] = seq_patternSet.trackPlay[pattern][srcNr];


}
//------------------------------------------------------------------------------
uint8_t seq_patternHasSteps(uint8_t pattern)
{
	for(uint8_t bar=0;bar<NUM_BARS;bar++)
	{
		for(uint8_t track=0;track<NUM_TRACKS;track++)
		{
			if(seq_patternSet.seq_mainSteps[bar][pattern][track])
				return 1;
		}
	}
	return 0;
}
//------------------------------------------------------------------------------
void seq_copyPattern(uint8_t src, uint8_t dst)
{
	int k,j;
	Step *psrc, *pdst;
	for(j=0;j<NUM_TRACKS;j++)
	{
		for(k=0;k<NUM_STEPS;k++)
		{
			pdst=&seq_patternSet.seq_subStepPattern[dst][j][k];
			psrc=&seq_patternSet.seq_subStepPattern[src][j][k];
			pdst->note			= psrc->note;
			pdst->param1Nr 		= psrc->param1Nr;
			pdst->param1Val 	= psrc->param1Val;
			pdst->param2Nr		= psrc->param2Nr;
			pdst->param2Val		= psrc->param2Val;
			pdst->prob			= psrc->prob;
			pdst->volume		= psrc->volume;

			seq_patternSet.seq_stepTiming[dst][j][k] = seq_patternSet.seq_stepTiming[src][j][k];
			seq_patternSet.condition[dst][j][k] = seq_patternSet.condition[src][j][k];
		}

		for( uint8_t i=0;i<NUM_BARS;i++)
		{
			seq_patternSet.seq_mainSteps[i][dst][j] = seq_patternSet.seq_mainSteps[i][src][j];
		}

		// copy length and rotation offset from source pattern for the track
		seq_patternSet.length[dst][j] = seq_patternSet.length[src][j];
		seq_patternSet.trackPlay[dst][j] = seq_patternSet.trackPlay[src][j];

		seq_patternSet.shuffle[dst] = seq_patternSet.shuffle[src];
		seq_patternSet.kitNr[dst] = seq_patternSet.kitNr[src];
	}
}
//------------------------------------------------------------------------------
void seq_setActiveAutomationTrack(uint8_t trackNr)
{
	seq_activeAutomTrack = trackNr;
}

uint8_t seq_getActiveAutomationTrack(void)
{
  return seq_activeAutomTrack;
}
//------------------------------------------------------------------------------
/*
static uint8_t seq_isNextStepSyncStep()
{
	if(seq_delayedSyncStepFlag)
	{
		seq_delayedSyncStepFlag = 0;
		seq_prescaleCounter = 0;
		return 0;
	}
	if( ((seq_stepIndex[0] & 0x3) % 4) == 3) {
		return 1;
	}
	return 0;
}
*/
//------------------------------------------------------------------------------

void seq_midiNoteOff(uint8_t chan)
{
	uint8_t i;
	MidiMsg msg;

	// we are not filtering according to tx filter because they might have turned that
	// setting on while a note was sustaining

	msg.bits.length=2;
	msg.data2=0;

	if(chan==0xff) { // all notes off
		for(i=0; i<16; i++)
			if((1<<i) & midi_notes_on) {
				msg.status=	NOTE_OFF | i;
				msg.data1=midi_chan_notes[i];
				seq_sendMidi(msg);
			}
		// reset all
		midi_notes_on=0;
		return;
	}
	// The proper way to do a note off is with 0x80. 0x90 with velocity 0 is also used, however I think there is still
	// synth gear out there that doesn't recognize that properly.
	if((1<<chan) & midi_notes_on) {
		msg.status=	NOTE_OFF | chan;
		msg.data1=midi_chan_notes[chan];
		seq_sendMidi(msg);
		// turn off our knowledge of that note playing
		midi_notes_on &= (~(1<<chan));
	}
}

static void seq_sendRealtime(const uint8_t status)
{
	static MidiMsg msg = {0};
	// FILT filter out realtime msgs if appropriate
	if((midiParser_txRxFilter & (MIDI_FILTER_SYSTEM<<4))==0)
		return;
	msg.status=status;
	seq_sendMidi(msg);

}

/* Send a note on message. This will filter out these messages if appropriate
 */
void seq_sendMidiNoteOn(const uint8_t channel, const uint8_t note, const uint8_t veloc)
{
	static MidiMsg msg = { .bits = { .length = 2 } };  // status + 2 data bytes
	// FILT filter out note msgs if appropriate
	if((midiParser_txRxFilter & (MIDI_FILTER_NOTES<<4))==0)
		return;

	msg.status=NOTE_ON | channel;
	msg.data1=note;
	msg.data2=veloc;
	seq_sendMidi(msg);


	// keep track of which notes are on so we can turn them off later
	midi_chan_notes[channel]=note;
	midi_notes_on |= (1 << channel);

}


void seq_sendMidiCC(const uint8_t channel, const uint8_t cc, const uint8_t value)
{
	MidiMsg msg = { .bits = { .length = 2 } };  // status + 2 data bytes
	// FILT filter out CCs if appropriate
	if((midiParser_txRxFilter & (MIDI_FILTER_CC<<4))==0)
		return;

	msg.status=MIDI_CC | channel;
	msg.data1=cc;
	msg.data2=value;
	seq_sendMidi(msg);
}


uint8_t seq_getStepIndex(uint8_t trackNr)
{
	return seq_stepIndex[trackNr];
}

/* This will send a prog change on the global channel and will filter
 * out the message if appropriate
 */
static void seq_sendProgChg(const uint8_t ptn)
{
	static MidiMsg msg = { .bits = { .length = 1 } };  // status + 1 data byte

	// FILT filter out PC msgs if appropriate
	if((midiParser_txRxFilter & (MIDI_FILTER_PROG_C<<4))==0)
		return;

	msg.status = PROG_CHANGE | midi_MidiChannels[7];
	msg.data1=ptn;
	msg.bits.length=1;
	seq_sendMidi(msg);
}

/* **PATROT set the step starting index to the position where the pattern rotation would have it start.
 *  A pattern rotation of 0 means start at the beginning of the pattern. max value is 15.
 *  Each value represents a main step interval (which contains 8 substeps)
 *
 *  This is called when the sequencer starts/stops running, also when a pattern change takes place
 */

static void seq_setStepIndexToStart()
{
	/*
	uint8_t len, rot, i;
	for(i=0;i<NUM_TRACKS;i++) {
		// adjust rot in case the pattern length is less than the rotated amount
		// len is 0-15 where a value of 0 means 16
		rot=seq_patternSet.seq_patternLengthRotate[seq_activePattern][i].rotate;
		len=seq_patternSet.seq_patternLengthRotate[seq_activePattern][i].length;
		if(len && (rot > len))
			rot = rot % len;

		// this is for external clock sync via trigger expansion kit (the ext tick will adjust this -1)
		seq_lastMasterStep[i] = (8 * rot);

		// -1 here because we increment it first thing when we start
		seq_stepIndex[i] = ( 8 * rot) - 1;

	}
	*/
	for(uint8_t i=0;i<NUM_TRACKS;i++) {
		seq_pass[i] = STEP_NUM_PASSES - 1;		//step 0 begins the first one
		// this is for external clock sync via trigger expansion kit (the ext tick will adjust this -1)
		seq_lastMasterStep[i] = 0;

		// -1 here because we increment it first thing when we start
		seq_stepIndex[i] =  - 1;
		seq_stepAt[i] = 0;

	}
	seq_clock = 0;
	seq_wrapped = 0;
	seq_freeTick = SEQ_LAST_TICK;

}

