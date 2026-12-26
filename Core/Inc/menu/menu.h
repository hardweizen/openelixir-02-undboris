/*
 * Copyright (C) 2012-2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */

//---------------------------------------------------
/*! \file menu.h
    \brief handles the menu structure on the LCD
    
    
*/

// Created:      2012-04-21 (13:47), by Julian Schmidt
// Coypright(c): Julian Schmidt
//---------------------------------------------------

#ifndef __LCD_MENU_MANAGER__
#define __LCD_MENU_MANAGER__

//#include <avr/io.h>
//#include <avr/pgmspace.h>
#include "main.h"
#include "../Parameters.h"
//-----------------------------------------------------------------
//#define NUM_PAGES 12		
//sub pages of FX_MODE_PAGE behind the pages of the effects
#define FX_REVERB_SUB_PAGE 6
#define FX_COMP_SUB_PAGE 7	//master compressor
#define FX_EQ_SUB_PAGE 8	//master EQ, the last one
#define MIX_SUB_PAGE 7		//voice pages: the last select button ...
#define MIX_SUB_PAGE_2 8	//... and its third screen, without a button of its own
#define NUM_SUB_PAGES 9
#define CARD_SUB_PAGE 3			//MENU_MIDI_PAGE (config): the SD card as a USB drive
#define LOAD_WAVES_SUB_PAGE 2	//MENU_MIDI_PAGE (config): wavetables from the card into the flash
#define MIKADO_SUB_PAGE 1		//EUKLID_PAGE: random patterns
#define MASK_PARAMETER 0x07

#define MASK_PAGE 0xf8
#define PAGE_SHIFT 3
//-----------------------------------------------------------------
  #define PROGMEM
  #define PGM_P const char *
  #define PSTR(s) ((const PROGMEM char *)(s))
  #define pgm_read_byte(x) (*((uint8_t *)(x)))
  #define pgm_read_word(x) (*((uint16_t *)(x)))
  #define pgm_read_dword(x) (*((uint32_t *)(x)))
//-----------------------------------------------------------------
//#define PATTERN_END_MARKER 127
//the currently shown page from the LCD
extern uint8_t menu_activePage;
extern uint8_t menu_activeVoice;
extern uint8_t menu_playedPattern;
extern uint8_t menu_activePatternBank;
extern uint8_t menu_shownPattern;
extern uint8_t menu_muteModeActive;
extern uint8_t menu_activeBar;
extern uint8_t menu_songMenuPosition; //used to show the list in the display and scroll through it

#define NUM_PRESET_LOCATIONS 6 //kit, pattern, morph, Song, project, all
extern uint8_t menu_selectedPresetNr[NUM_PRESET_LOCATIONS];

enum
{
	CURRENT_KIT,
	CURRENT_MORPH,
	CURRENT_SONG,
	CURRENT_PROJECT,
	NUM_CURRENT
};

extern uint8_t menu_loadedPresetNr[NUM_CURRENT];
extern uint32_t sucessTimer;
//menus of the Modal engine's settings (the others are in MenuText.h)
#define MENU_USB_AUDIO		28
#define MENU_MODAL_EXCITER	29
#define MENU_MODAL_PARTIALS	30
#define MENU_MIDI_INPUT		34
#define MENU_USB_12			35
#define MENU_USB_34			36
#define MENU_SAMPLE_TRIGGER	39
#define MENU_SAMPLE_LENGTH	40
#define MENU_WAVETABLE_LENGTH	41
#define MENU_WAVETABLE_SHAPE	42
#define MENU_WAVETABLE_NUMBER	43

//pattern save page: slot with steps that the next press on the same step button overwrites
#define NO_PATTERN 0xFF
extern uint8_t menu_patternOverwriteTarget;

void menu_setShownPattern(uint8_t patternNr);
uint8_t menu_getViewedPattern();
//pattern load/save pages: the slot under the encoder cursor (the bank follows it)
uint8_t menu_getPatternCursor(void);
void menu_patternCursorSet(uint8_t pattern);
//pattern save into target: "Edit Name? [y/N]" and the name editor, then menu_savePattern()
void menu_patternSaveDialog(uint8_t target);
//back to the active project's list (step and bank buttons act on the active project)
void menu_patternLeaveOtherProject(void);
void menu_savePattern(uint8_t target);


enum PageNames
{
	VOICE1_PAGE,
	VOICE2_PAGE,
	VOICE3_PAGE,
	VOICE4_PAGE,
	VOICE5_PAGE,
	VOICE6_PAGE,
	VOICE7_PAGE,
	MENU_MIDI_PAGE, // this is the global settings page
	LOAD_PAGE,
	SAVE_PAGE,
	/*
	LFO1_PAGE, //TODO load und savepage verschwenden speicher... nicht gefuellt. ans ende und aus dem array nehmen?
	LFO2_PAGE,
	LFO3_PAGE,
	LFO4_PAGE,
	LFO5_PAGE,
	LFO6_PAGE,
	*/
	
	PERF_PAGE,
	SEQ_PAGE,
	EUKLID_PAGE,
	PATTERN_SETTINGS_PAGE,
	RECORDING_PAGE,
	FX_MODE_PAGE,




	//keep the following 3 grouped together at the end
	//otherwise >=PATTERN LOAD && <= SONG_MODE code will be broken

	PATTERN_LOAD_PAGE,
	PATTERN_SAVE_PAGE,
	PATTERN_SAVE_PAGE_OK,
	MENU_LAST_STEP_PAGE,
	KIT_SAVE_PAGE_OK,
	SONG_MODE_PAGE,

	ENGINE_PAGE,	//engine menu (OpenElixir-02), drawn by engineMenu.c
	VOICE_LOAD_PAGE,	//load a voice from another kit (OpenElixir-02), drawn by voiceLoad.c

	//must be last... special case
	//CLEAR_PAGE,




	//The Voice settings -> Midi Channel, Audio Out...
	/*
	VOICE1_SETTINGS_PAGE,
	VOICE2_SETTINGS_PAGE,
	VOICE3_SETTINGS_PAGE,
	VOICE4_SETTINGS_PAGE,
	VOICE5_SETTINGS_PAGE,
	VOICE6_SETTINGS_PAGE,
	*/
	
	NUM_PAGES
};
//-----------------------------------------------------------------
// These are indices into the valueNames array in menu.c
enum NamesEnum
{
	TEXT_EMPTY = 0,					//0
	TEXT_COARSE,
	TEXT_FINE,
	TEXT_ATTACK,
	TEXT_DECAY,
	TEXT_PITCH_DECAY,
	TEXT_MOD_AMOUNT,
	TEXT_FM_AMOUNT,
	TEXT_FM_FREQ,
	TEXT_DRIVE,
	TEXT_VOLUME,					//10
	TEXT_PAN,
	TEXT_NOISE,
	TEXT_MIX,
	TEXT_REPEAT,
	TEXT_FILTER_F,
	TEXT_FILTER_RESO,
	TEXT_FILTER_TYPE,
	TEXT_MOD_OSC1_FREQ,
	TEXT_MOD_OSC2_FREQ,
	TEXT_MOD_OSC1_GAIN,				//20
	TEXT_MOD_OSC2_GAIN,
	
	TEXT_FREQ_LFO,
	TEXT_MOD_LFO,
	TEXT_WAVE_LFO,
	TEXT_TARGET_LFO,
	TEXT_SYNC_LFO,
	TEXT_RETRIGGER_LFO,
	TEXT_OFFSET_LFO,
	TEXT_TARGET_VOICE_LFO,
	TEXT_EG_SLOPE,					//30
	TEXT_DECAY_CLOSED,
	TEXT_DECAY_OPEN,
	TEXT_WAVEFORM,
	
	TEXT_TRANSIENT_WAVE,
	TEXT_TRANSIENT_VOLUME,
	TEXT_TRANSIENT_FREQ,
	
	TEXT_EQ_GAIN,
	TEXT_EQ_FREQ,
#if USE_CODEC_EQ
	TEXT_CODEC_EQ_ENABLE,
	TEXT_CODEC_EQ_FB,
	TEXT_CODEC_EQ_FT,
	TEXT_CODEC_EQ_GB,
	TEXT_CODEC_EQ_GT,
	
	TEXT_CODEC_LIMIT_ENABLE,
	TEXT_CODEC_LIMIT_ATTACK,
	TEXT_CODEC_LIMIT_RELEASE,
	TEXT_CODEC_LIMIT_MAX,
	TEXT_CODEC_LIMIT_MIN,
#endif
	TEXT_ROLL_SPEED,
	TEXT_X_FADE,					//40
	
	TEXT_STEP_VELOCITY,
	TEXT_NOTE,
	TEXT_PROBABILITY,
	TEXT_ACTIVE_STEP,
	TEXT_PAT_LENGTH,
	TEXT_NUM_STEPS,
	TEXT_ROTATION,
	TEXT_STEP_FLAM,
	TEXT_STEP_SHIFT,
	
	//Global Parameters
	TEXT_BPM,
	TEXT_MIDI_CHANNEL,
	TEXT_AUDIO_OUT,				 	//50
	TEXT_SAMPLE_RATE,
	TEXT_PATTERN_BEAT,
	TEXT_PATTERN_NEXT,
	
	
	//TEXT_OSC_PHASE,
	TEXT_MODE,
	TEXT_OSC_VOLUME,
	TEXT_FILTER_DRIVE,
	
	TEXT_VEL_DEST,
	TEXT_VEL_AMT,
	TEXT_VEL_MOD_VOL,
	TEXT_FETCH,						//60
	TEXT_FOLLOW,
	TEXT_QUANTISATION,
	TEXT_AUTOMATION_TRACK,
	TEXT_PARAM_DEST,	
	TEXT_PARAM_VAL,
	TEXT_SHUFFLE,
	TEXT_SCREENSAVER_ON_OFF,
	
	TEXT_SKIP, //spacer to insert if 1st of 2 pages has only 3 parameters
	
	TEXT_POS_X,
	TEXT_POS_Y,						//70
	TEXT_FLUX,
	TEXT_SOM_FREQ,
	TEXT_MIDI_MODE,	// This is now unused
	TEXT_MIDI_ROUTING,
	TEXT_MIDI_FILT_TX,
	TEXT_MIDI_FILT_RX,
	TEXT_TRIGGER_IN_PPQ,
	TEXT_TRIGGER_OUT1_PPQ,
	TEXT_TRIGGER_OUT2_PPQ,
	TEXT_TRIGGER_GATE_MODE,
	TEXT_BAR_RESET_MODE,
	TEXT_MIDI_CHAN_GLOBAL,
	TEXT_PWM,
	TEXT_FX_TYPE,
	TEXT_FX_ROUTING,
	TEXT_FX_DRY_WET,


	TEXT_FX_DIST_DRIVE,
	TEXT_FX_COLOR,
	TEXT_FX_RATIO,
	TEXT_FX_COMP_ATTACK,
	TEXT_FX_COMP_DECAY,
	TEXT_FX_COMP_THRESHOLD,
	TEXT_FX_FREQ,
	TEXT_FX_WAVE,
	TEXT_FX_VOLUME,
	TEXT_FX_TONE,
	TEXT_FX_GAIN,
	TEXT_FX_FEEDBACK,
	TEXT_FX_RANGE,
	TEXT_FX_TIME,
	TEXT_FX_PREDELAY,
	TEXT_FX_REFLECTION,
	TEXT_FX_P1,
	TEXT_FX_P2,
	TEXT_FX_P3,
	TEXT_FX_P4,
	TEXT_PATTERN_MODE,
	TEXT_MIXER_LIMITER,
	TEXT_DJ_FILTER,
	TEXT_DJ_RESO,
	TEXT_PERF_SRT,
	TEXT_PERF_DJ,
	TEXT_PERF_RES,
	TEXT_MODAL_EXCITER,
	TEXT_MODAL_DAMPING,
	TEXT_MODAL_STRUCTURE,
	TEXT_MODAL_BRIGHTNESS,
	TEXT_MODAL_POSITION,
	TEXT_MODAL_HARDNESS,
	TEXT_MODAL_PARTIALS,
	TEXT_WAVETABLE_OCTAVES,
	TEXT_USB_AUDIO,
	TEXT_RVB_SEND,
	TEXT_RVB_DECAY,
	TEXT_RVB_DAMP,
	TEXT_DUCK_LEVEL,
	TEXT_COMP_THRESH,
	TEXT_COMP_ATTACK,
	TEXT_COMP_RELEASE,
	TEXT_STRING_DAMPING,
	TEXT_STRING_STRUCTURE,
	TEXT_STRING_BRIGHTNESS,
	TEXT_STRING_EXCITER,
	TEXT_PARTICLE_RESO,
	TEXT_PARTICLE_SPREAD,
	TEXT_PARTICLE_DENSITY,
	TEXT_SINE_HARMONIC,
	TEXT_SINE_SWEEP_DECAY,
	TEXT_SINE_SWEEP,
	TEXT_SINE_CLICK,
	TEXT_SINE_FOLD,
	TEXT_SINE_SUB,
	TEXT_SINE_NOISE,
	TEXT_FM_RATIO1,
	TEXT_FM_FINE1,
	TEXT_FM_DEPTH1,
	TEXT_FM_FEEDBACK1,
	TEXT_FM_RATIO2,
	TEXT_FM_DEPTH2,
	TEXT_FM_TONE,
	TEXT_SCALE_ROOT,
	TEXT_SCALE_TYPE,
	TEXT_IN_SCALE,
	TEXT_TRACK_PROB,
	TEXT_TRACK_VEL_RANDOM,
	TEXT_TRACK_HUMANIZE,
	TEXT_TRACK_NOTE_RANDOM,
	TEXT_STEP_CONDITION,
	TEXT_VA_DETUNE,
	TEXT_VA_ENV_DECAY,
	TEXT_VA_ENV_AMOUNT,
	TEXT_VA_GLIDE,
	TEXT_VA_SHAPE,
	TEXT_VA_WIDTH,
	TEXT_VA_SUB,
	TEXT_SEND_FX,
	TEXT_SEND_RVB,
	TEXT_MIDI_ATTACK,
	TEXT_MIDI_DECAY,
	TEXT_MIDI_SUSTAIN,
	TEXT_MIDI_RELEASE,
	TEXT_MIDI_CC16,
	TEXT_MIDI_CC17,
	TEXT_MIDI_CC18,
	TEXT_MIDI_CC19,
	TEXT_MIDI_CC20,
	TEXT_MIDI_CC21,
	TEXT_MIDI_CC22,
	TEXT_MIDI_CC23,
	TEXT_MIDI_CC24,
	TEXT_MIDI_CC25,
	TEXT_MIDI_CUTOFF,
	TEXT_MIDI_RESO,
	TEXT_MIDI_MOD,
	TEXT_MIDI_GATE,
	TEXT_MIDI_INPUT,
	TEXT_USB_12,
	TEXT_USB_34,
	TEXT_RVB_USB,
	TEXT_MASTER_EQ_LOW,
	TEXT_MASTER_EQ_MID,
	TEXT_MASTER_EQ_HIGH,
	TEXT_MASTER_EQ_FREQ,
	TEXT_MIKADO_DENSITY,
	TEXT_MIKADO_RANGE,
	TEXT_SAMPLE_NUMBER,
	TEXT_SAMPLE_LOOP,
	TEXT_SAMPLE_TRIGGER,
	TEXT_SAMPLE_START,
	TEXT_SAMPLE_LENGTH,
	TEXT_WAVETABLE_NUMBER,
	TEXT_WAVETABLE_POSITION,
	TEXT_WAVETABLE_LENGTH,
	TEXT_WAVETABLE_SUB,
	TEXT_WAVETABLE_SHAPE,
	TEXT_LOAD_WAVES,
	TEXT_CARD,


	NUM_NAMES
};
//-----------------------------------------------------------------
enum WaveformNamesEnum
{
	WAVEFORM_SINE,
	WAVEFORM_TRI,
	WAVEFORM_SAW,
	WAVEFORM_REC,
	WAVEFORM_NOISE,
	WAVEFORM_PWM,
};	
//-----------------------------------------------------------------
enum shortNamesEnum
{ // these must correspond with shortNames
	SHORT_EMPTY,
	SHORT_COARSE,
	SHORT_FINE,
	SHORT_ATTACK,
	SHORT_DECAY,
	SHORT_EG2,
	SHORT_MOD,
	SHORT_AMNT,
	SHORT_FREQ,
	SHORT_DRIVE,
	SHORT_VOL,
	SHORT_PAN,
	SHORT_NOISE,
	SHORT_REPEAT,
	SHORT_MIX,
	SHORT_FIL_RESO,
	SHORT_TYPE,
	SHORT_MOD_OSC1_FREQ,
	SHORT_MOD_OSC2_FREQ,
	SHORT_MOD_OSC1_GAIN,
	SHORT_MOD_OSC2_GAIN,
	SHORT_WAVE,
	SHORT_DEST,
	SHORT_SYNC,
	SHORT_RETRIGGER,
	SHORT_OFFSET,
	SHORT_VOICE,
	SHORT_SLOPE,
	SHORT_DECAY1,
	SHORT_DECAY2,
	SHORT_EQ_GAIN,
	SHORT_EQ_FREQ,
#if USE_CODEC_EQ	
	SHORT_EQ,
	SHORT_LIMITER,
	SHORT_RELEASE,
	SHORT_MAX,
	SHORT_MIN,
#endif	
	SHORT_ROLL,
	SHORT_MORPH,
	SHORT_NOTE,
	SHORT_PROBABILITY,
	SHORT_STEP,
	SHORT_LENGTH,
	SHORT_ROTATION,
	
	SHORT_BPM,
	SHORT_CHANNEL,
	SHORT_OUT,
	SHORT_SR,
	
	SHORT_NXT,

	SHORT_MODE,
	SHORT_VELOCITY,
	SHORT_FETCH,
	SHORT_FOLLOW,
	SHORT_QUANT,
	SHORT_TRACK,
	SHORT_VALUE,
	SHORT_SHUFFLE,
	SHORT_SCREEN_SAVER,
	SHORT_X,
	SHORT_Y,
	SHORT_FLUX,
	SHORT_MIDI,
	SHORT_MIDI_ROUTING,
	SHORT_MIDI_FILT_TX,
	SHORT_MIDI_FILT_RX,
	SHORT_TRIGGER_IN,
	SHORT_TRIGGER_OUT1,
	SHORT_TRIGGER_OUT2,
	SHORT_BAR_RESET_MODE,
	SHORT_PWM,
	SHORT_COLOR,
	SHORT_DRY_WET,
	SHORT_RATIO,
	SHORT_THRESH,
	SHORT_TONE,
	SHORT_GAIN,
	SHORT_FEEDBACK,
	SHORT_RANGE,
	SHORT_TIME,
	SHORT_PRE,
	SHORT_REF,
	SHORT_P1,
	SHORT_P2,
	SHORT_P3,
	SHORT_P4,
	SHORT_KCM,
	SHORT_FLAM,
	SHORT_SHIFT,
	SHORT_LIMITER,
	SHORT_DJ_FILTER,
	SHORT_MODAL_EXCITER,
	SHORT_MODAL_DAMPING,
	SHORT_MODAL_STRUCTURE,
	SHORT_MODAL_BRIGHTNESS,
	SHORT_MODAL_POSITION,
	SHORT_MODAL_HARDNESS,
	SHORT_MODAL_PARTIALS,
	SHORT_WAVETABLE_OCTAVES,
	SHORT_USB_AUDIO,
	SHORT_RVB_SEND,
	SHORT_DUCK_LEVEL,
	SHORT_COMP_RELEASE,
	SHORT_SPREAD,
	SHORT_DENSITY,
	SHORT_SWEEP_DECAY,
	SHORT_SWEEP,
	SHORT_CLICK,
	SHORT_SCALE_ROOT,
	SHORT_SCALE_TYPE,
	SHORT_IN_SCALE,
	SHORT_HARMONIC,
	SHORT_FOLD,
	SHORT_SUB,
	SHORT_FM_RATIO1,
	SHORT_FM_FINE1,
	SHORT_FM_DEPTH1,
	SHORT_FM_FEEDBACK1,
	SHORT_FM_RATIO2,
	SHORT_FM_DEPTH2,
	SHORT_FM_TONE,
	SHORT_VEL_RANDOM,
	SHORT_HUMANIZE,
	SHORT_NOTE_RANDOM,
	SHORT_CONDITION,
	SHORT_VA_DETUNE,
	SHORT_VA_ENV_DECAY,
	SHORT_VA_ENV_AMOUNT,
	SHORT_VA_GLIDE,
	SHORT_VA_SHAPE,
	SHORT_VA_WIDTH,
	SHORT_SEND_FX,
	SHORT_FX_TO_RVB,
	SHORT_MIDI_ATTACK,
	SHORT_MIDI_DECAY,
	SHORT_MIDI_SUSTAIN,
	SHORT_MIDI_RELEASE,
	SHORT_MIDI_CC16,
	SHORT_MIDI_CC17,
	SHORT_MIDI_CC18,
	SHORT_MIDI_CC19,
	SHORT_MIDI_CC20,
	SHORT_MIDI_CC21,
	SHORT_MIDI_CC22,
	SHORT_MIDI_CC23,
	SHORT_MIDI_CC24,
	SHORT_MIDI_CC25,
	SHORT_MIDI_CUTOFF,
	SHORT_MIDI_RESO,
	SHORT_MIDI_MOD,
	SHORT_MIDI_GATE,
	SHORT_MIDI_INPUT,
	SHORT_USB_12,
	SHORT_USB_34,
	SHORT_EQ_LOW,
	SHORT_EQ_MID,
	SHORT_EQ_HIGH,
	SHORT_SAMPLE,
	SHORT_LOOP,
	SHORT_TRIGGER,
	SHORT_START,
	SHORT_POSITION,
	SHORT_LOAD,
	SHORT_SUB_WAVE,

	
};
//-----------------------------------------------------------------
// These correspond with catNames in MenuText.h
enum catNamesEnum
{
	CAT_EMPTY,
	CAT_OSC,
	CAT_VELO_EG,
	CAT_PITCH_EG,
	CAT_PITCH_MOD,
	CAT_FM,
	CAT_VOICE,
	CAT_NOISE,
	CAT_NOISE_OSC,
	CAT_FILTER,
	CAT_MOD_OSC,
	CAT_LFO,
	CAT_TRANS,
	CAT_EQ,
#if USE_CODEC_EQ	
	CAT_LIMIT,
#endif
	CAT_PATTERN,
	CAT_SOUND,
	CAT_STEP,
	CAT_EUKLID,
	CAT_GLOBAL,
	CAT_VELOCITY,
	CAT_PARAMETER,
	CAT_SEQUENCER,
	CAT_GENERATOR,
	CAT_MIDI,
	CAT_CLOCK,
	CAT_FX,
	CAT_DJ_FILTER,
	CAT_PERF,
	CAT_MODAL,
	CAT_STRING,
	CAT_PARTICLE,
	CAT_SINE,
	CAT_SCALE,
	CAT_TRACK,
	CAT_VA,
	CAT_MIKADO,
	CAT_STREAM,
	CAT_WAVETABLE
};
//-----------------------------------------------------------------
// these must correspond with longNames in MenuText.h
enum longNamesEnum
{
	LONG_EMPTY,
	LONG_COARSE,
	LONG_FINE,
	LONG_ATTACK,
	LONG_DECAY,
	LONG_AMOUNT,
	LONG_FREQ,
	LONG_DRIVE,
	LONG_VOL,
	LONG_PAN,
	LONG_MIX,
	LONG_REPEAT_CNT,
	LONG_RESONANCE,
	LONG_TYPE,
	LONG_GAIN,
	LONG_WAVE,
	LONG_DEST_PARAM,
	LONG_CLOCKSYNC,
	LONG_RETRIGGER,
	LONG_OFFSET,
	LONG_DEST_VOICE,
	LONG_SLOPE,
	LONG_DECAY_CLOSED,
	LONG_DECAY_OPEN,
#if USE_CODEC_EQ	
	LONG_ENABLE,
	LONG_RELEASE,
	LONG_THRESH_MAX,
	LONG_THRESH_MIN,
#endif
	LONG_ROLLRATE,
	LONG_MORPH,
	LONG_NOTE,
	LONG_PROBABILITY,
	LONG_NUMBER,
	LONG_LENGTH,
	LONG_STEPS,
	LONG_ROTATION,
	LONG_TEMPO,
	LONG_AUDIO_OUT,
	LONG_MIDI_CHANNEL,
	LONG_SAMPLE_RATE,
	LONG_NEXT_PAT,
	LONG_PHASE,
	LONG_MODE,
	LONG_VOLUME_MOD,
	LONG_FETCH,
	LONG_FOLLOW,
	LONG_QUANTISATION,
	LONG_AUTOMATION_TRACK,
	LONG_AUTOMATION_DEST,
	LONG_AUTOMATION_VAL,
	LONG_SHUFFLE,
	LONG_SCREENSAVER,
	LONG_X,
	LONG_Y,
	LONG_FLUX,
	LONG_VELOCITY,
	LONG_FREQ1,
	LONG_FREQ2,
	LONG_GAIN1,
	LONG_GAIN2,
	LONG_MIDI_ROUTING,
	LONG_MIDI_FILT_TX,
	LONG_MIDI_FILT_RX,
	LONG_CLOCK_IN,
	LONG_CLOCK_OUT1,
	LONG_TRIGGER_OUT2,
	LONG_TRIGGER_GATE_MODE,
	LONG_BAR_RESET_MODE,
	LONG_PWM,
	LONG_COLOR,
	LONG_DRY_WET,
	LONG_RATIO,
	LONG_THRESH,
	LONG_TONE,
	LONG_FEEDBACK,
	LONG_RANGE,
	LONG_TIME,
	LONG_PREDELAY,
	LONG_REFLECTION,
	LONG_P1,
	LONG_P2,
	LONG_P3,
	LONG_P4,
	LONG_PATTERN_MODE,
	LONG_FLAM,
	LONG_SHIFT,
	LONG_LIMITER,
	LONG_DJ_FILTER,
	LONG_DJ_RESO,
	LONG_PERF_DJ,
	LONG_PERF_RES,
	LONG_MODAL_EXCITER,
	LONG_MODAL_DAMPING,
	LONG_MODAL_STRUCTURE,
	LONG_MODAL_BRIGHTNESS,
	LONG_MODAL_POSITION,
	LONG_MODAL_HARDNESS,
	LONG_MODAL_PARTIALS,
	LONG_WAVETABLE_OCTAVES,
	LONG_USB_AUDIO,
	LONG_RVB_SEND,
	LONG_RVB_DECAY,
	LONG_RVB_DAMP,
	LONG_DUCK_LEVEL,
	LONG_COMP_THRESH,
	LONG_COMP_ATTACK,
	LONG_COMP_RELEASE,
	LONG_PARTICLE_RESO,
	LONG_SPREAD,
	LONG_DENSITY,
	LONG_SWEEP_DECAY,
	LONG_SWEEP,
	LONG_CLICK,
	LONG_SCALE_ROOT,
	LONG_SCALE_TYPE,
	LONG_IN_SCALE,
	LONG_HARMONIC,
	LONG_FOLD,
	LONG_SUB,
	LONG_NOISE_LEVEL,
	LONG_FM_RATIO1,
	LONG_FM_FINE1,
	LONG_FM_DEPTH1,
	LONG_FM_FEEDBACK1,
	LONG_FM_RATIO2,
	LONG_FM_DEPTH2,
	LONG_FM_TONE,
	LONG_VEL_RANDOM,
	LONG_HUMANIZE,
	LONG_NOTE_RANDOM,
	LONG_CONDITION,
	LONG_VA_DETUNE,
	LONG_VA_ENV_DECAY,
	LONG_VA_ENV_AMOUNT,
	LONG_VA_GLIDE,
	LONG_VA_SHAPE,
	LONG_VA_WIDTH,
	LONG_SEND_FX,
	LONG_FX_TO_RVB,
	LONG_MIDI_ATTACK,
	LONG_MIDI_DECAY,
	LONG_MIDI_SUSTAIN,
	LONG_MIDI_RELEASE,
	LONG_MIDI_CC16,
	LONG_MIDI_CC17,
	LONG_MIDI_CC18,
	LONG_MIDI_CC19,
	LONG_MIDI_CC20,
	LONG_MIDI_CC21,
	LONG_MIDI_CC22,
	LONG_MIDI_CC23,
	LONG_MIDI_CC24,
	LONG_MIDI_CC25,
	LONG_MIDI_CUTOFF,
	LONG_MIDI_RESO,
	LONG_MIDI_MOD,
	LONG_MIDI_GATE,
	LONG_MIDI_INPUT,
	LONG_USB_12,
	LONG_USB_34,
	LONG_RVB_USB,
	LONG_EQ_LOW,
	LONG_EQ_MID,
	LONG_EQ_HIGH,
	LONG_EQ_MID_FREQ,
	LONG_SAMPLE,
	LONG_LOOP,
	LONG_TRIGGER,
	LONG_START,
	LONG_POSITION,
	LONG_WINDOW,
	LONG_LOAD_WAVES,
	LONG_SUB_WAVE,
	LONG_CARD,
	
};

//enum for the save category parameter
enum loadSaveEnum
{
	SAVE_TYPE_KIT = 0,
	SAVE_TYPE_PATTERN,
	SAVE_TYPE_SONG,
	SAVE_TYPE_MORPH,

	SAVE_TYPE_PROJECT,	// kit data, pattern data and BPM
	SAVE_TYPE_ALL,			// all global settings, kit data and pattern data
	SAVE_TYPE_GLO,
	//SAVE_TYPE_SAMPLES,
	NUM_SAVE_TYPES
};

//-----------------------------------------------------------------

//-----------------------------------------------------------------
/** struct describing a display page.
top values are from the 'NamesEnum' selecting a text to display.
bottom values are from the 'ParamEnums' selecting the parameter value to show*/
typedef struct PageStruct
{
	uint8_t top1;
	uint8_t top2;
	uint8_t top3;
	uint8_t top4;
	
	uint8_t top5;
	uint8_t top6;
	uint8_t top7;
	uint8_t top8;
	
	uint16_t bot1;
	uint16_t bot2;
	uint16_t bot3;
	uint16_t bot4;
		
	uint16_t bot5;
	uint16_t bot6;
	uint16_t bot7;
	uint16_t bot8;
}Page;
//a menu page (use instead of menuPages: voice pages follow the engine of their slot)
const Page* menu_getPage(const uint8_t page, const uint8_t sub);
//rebuild the voice pages after an engine change
void menu_updateVoicePages();

//-----------------------------------------------------------------
// for storing valueNames which is defined in menu.c
typedef struct NameStruct
{
	const uint8_t shortName; /**< 3 letter short name id*/
	const uint8_t category; /**< category name id e.g. Filter, Noise, Velocity etc...*/
	const uint8_t longName; /**< full name id of the parameter*/
}Name;

//-----------------------------------------------------------------
// **AUTOM declare ModTarg struct
typedef struct ModTargStruct {
	const uint8_t nameIdx; 	// index into NameStruct (valueNames)
	const uint16_t param;	// equivalent param number
} ModTarg;

//**AUTOM declare ModTargetVoiceOffset struct
// see cc2text.c for the array of these
typedef struct ModTargetVoiceOffsetStruct {
	uint8_t start;
	uint8_t end;
}  ModTargetVoiceOffset;

//LFO target voice 7 "Prf": the target group Perf (performance page settings of the whole
//unit) after the 6 voices
#define LFO_VOICE_PERF			7
#define MOD_TARGET_PERF_START	(modTargetVoiceOffsets[LFO_VOICE_PERF-1].start)



// need array corresponding to parameters with indices into above array
// later will need an array of 6 or 7 for indices into above to target indiv voices

//-----------------------------------------------------------------
enum Datatypes
{
	DTYPE_0B255,	//0:255
	DTYPE_0B127,	//0-127
	DTYPE_PM100,	//-100:100
	DTYPE_MENU,		//text type outputs 
	DTYPE_PM63,		//-63 <-> 63
	DTYPE_1B16,		//1-16
	DTYPE_ON_OFF,	//0-1
//	DTYPE_MIX_FM,	//0-1
	DTYPE_TARGET_SELECTION_LFO,
	DTYPE_TARGET_SELECTION_VELO,	
	DTYPE_VOICE_LFO,
	DTYPE_AUTOM_TARGET,
	DTYPE_0b1,
	DTYPE_NOTE_NAME, // eg C#0, D 1 for note name
	DTYPE_0B15,		//0-15
	DTYPE_1B64,		//1-64
	DTYPE_0B100,	// 0-100
	//mööp - only 8 bit available, the others are used for menu :-/
	//DTYPE_BPM,		// 0=EXT then 1 to 255

    Internal_ForceMyEnumIntSize = 0xffff //to make enum 16 bit
};

//-----------------------------------------------------------------
extern const enum Datatypes parameter_dtypes[NUM_PARAMS];
//the type of a parameter, following the engine of its slot (use instead of parameter_dtypes)
uint16_t menu_paramDtype(const uint16_t par);
/** a kit was loaded: its delay time counts, not the one from before the synced delay was chosen */
void menu_forgetDelayTime(void);
extern uint8_t mainParameters[NUM_KIT_SLOTS][END_OF_SOUND_PARAMETERS];		// keeps all kits from sd card in memory
extern uint8_t activeParameters[NUM_PARAMS];					// keeps the currently used kit in memory -> editBuffer
//extern uint8_t morphParameters[END_OF_SOUND_PARAMETERS];
extern uint8_t *morphParameters;
//extern uint8_t abs_pot_Parameter_position[NUM_PARAMS];

extern const Page menuPages[NUM_PAGES][NUM_SUB_PAGES];


// **AUTOM declare modTargets array
// this is used for better organizing modulation targets. An index into this
// array is stored in PAR_P*_DEST in front. this table is used to display values
// as well as translate the value to a parameter. Param value in "Front" represents an index
// into this array, but is translated to a real param number when going back to "cortex"
// also, translated the other way when coming back
// we have a separate array of indices into this array called modTargetVoiceOffsets that determines
// where a voice starts and ends in modTargets array.
extern const ModTarg modTargets[];
extern const ModTargetVoiceOffset modTargetVoiceOffsets[LFO_VOICE_PERF];

// **AUTOM declare paramToModTarget array
// this is an array of indices into modTargets which is defined in cc2text.c
// It is calculated at runtime TODO move this to progmem sometime
extern uint8_t paramToModTarget[END_OF_SOUND_PARAMETERS];


void menu_showSdError(uint8_t res);

/** returns the current menu index (page and parameter, see MASK_PAGE / MASK_PARAMETER) */
uint8_t getMenuIndx(void);

//-----------------------------------------------------------------
/** forces a complete repaint of the display*/
void menu_repaintAll();
#if CPU_METER
/** development builds: show/hide the CPU load page (see Soundengine/CpuMeter.h) */
void menu_toggleCpuMeter();
//CPU meter page shown: 0 off, 1 load, 2 sections, 3 timing, 4 stalls
uint8_t menu_cpuMeterPage();
#endif
//-----------------------------------------------------------------
//repaint the screen. show all changes*/
void menu_repaint();
//-----------------------------------------------------------------
//For nonblocking display refreshs
void menu_tick();
//page timers and full repaints (main loop)
void menu_uiTick();
//-----------------------------------------------------------------
//blocking display refresh
//void menu_fastRefreshDisplay();
//-----------------------------------------------------------------
//number of user samples in flash
void menu_setNumSamples(uint8_t num);
//-----------------------------------------------------------------
/**set all save state parameters to 0*/
void menu_resetSaveParameters();
//-----------------------------------------------------------------
void menu_setLoadSaveCategory(uint8_t cat);
//-----------------------------------------------------------------
void menu_init();
//-----------------------------------------------------------------
/** takes the values received from the encoder and translates it to menu changes*/
void menu_parseEncoder(int8_t inc, uint8_t button);
//-----------------------------------------------------------------
void menu_switchPage(uint8_t pageNr);
/** at power-on: the folder "wavetable" of the card into the flash, if it isn't the one there */
void menu_loadChangedWaves(void);
/** a voice page with its first screen (OSC) and first parameter */
void menu_openFirstPage(const uint8_t pageNr);
//-----------------------------------------------------------------
void menu_switchSubPage(uint8_t subPageNr, uint8_t toggle);
//-----------------------------------------------------------------
/** FX page: the screen(s) of the effect, then those of the reverb and master compressor, then again */
void menu_nextFxScreen(void);
//-----------------------------------------------------------------
void menu_resetActiveParameter();
//-----------------------------------------------------------------
uint8_t menu_getSubPage();
//-----------------------------------------------------------------
/** Last Step page: the encoder starts with the length */
void menu_openLastStep(void);
uint8_t menu_getDisplayParameterType(uint8_t pos);
//-----------------------------------------------------------------
uint8_t menu_parseKnobValue(uint8_t potNr, int16_t diff);
//-----------------------------------------------------------------
void menu_parseGlobalParam(uint16_t paramNr, uint8_t value);
void menu_resetDjFilter(void);
//the note name as on the edit page, 4 characters ("C#-1", " C 4"), not terminated
void menu_noteNameLong(uint8_t num, char *buf);
//-----------------------------------------------------------------
/** all parameters are send to the cortex soundchip. called after loading a preset into the avr ram*/
void menu_sendAllParameters();
//-----------------------------------------------------------------
/** get the currently active page nr*/
uint8_t menu_getActivePage();
//-----------------------------------------------------------------
uint8_t menu_areMuteLedsShown();
//-----------------------------------------------------------------
/** get the currently active voice nr*/
uint8_t menu_getActiveVoice();
//-----------------------------------------------------------------
void menu_setActiveVoice(uint8_t voiceNr);
//-----------------------------------------------------------------
/** used to upodate all global parameters that need processing after a preset is loaded*/
void menu_sendAllGlobals();
//-----------------------------------------------------------------
uint8_t sendDisplayBuffer();
//-----------------------------------------------------------------
void numtostrpu_2Bytes(char *buf, uint8_t num, char pad);
/* fill up to 3 bytes of a buffer with string representation of a number */
// left padded with specified char unsigned
void numtostrpu(char *buf, uint8_t num, char pad);
// space padded signed
void numtostrps(char *buf, int8_t num);
// non space padded unsigned
void numtostru(char *buf, uint8_t num);
// non space padded signed
//void numtostrs(char *buf, int8_t num);

#endif
