/* Generated no-op stubs for symbols outside the audio engine (sequencer, UI, UART, USB, codec). */
#include "stm32f7xx_hal.h"
#include "IO/adcPots.h"
#include "Preset/PresetManager.h"
#include "Soundengine/AudioCodecManager.h"
#include "Soundengine/DSPAudio/random.h"
#include "Soundengine/MIDI/Uart.h"
#include "Soundengine/Sequencer/EuklidGenerator.h"
#include "Soundengine/Sequencer/clockSync.h"
#include "Soundengine/Sequencer/sequencer.h"
#include "Soundengine/TriggerOut.h"
#include "Soundengine/USB/usb_manager.h"
#include "Soundengine/cs4344_cs5343.h"
#include "Soundengine/globals.h"
#include "ledHandler.h"
#include "main.h"
#include "menu/menu.h"
int CodecInit(void) { return 0; }
HAL_StatusTypeDef HAL_TIM_Base_Start_IT(TIM_HandleTypeDef *htim) { return HAL_OK; }
HAL_StatusTypeDef HAL_TIM_Base_Stop_IT(TIM_HandleTypeDef *htim) { return HAL_OK; }
void preset_touchTimer(PresetTimer type) { }
void menu_updateVoicePages(void) { }
uint8_t euklid_getLength(uint8_t trackNr) { return 0; }
uint8_t euklid_getRotation(uint8_t trackNr) { return 0; }
uint8_t euklid_getSteps(uint8_t trackNr) { return 0; }
void euklid_init(void) { }
void euklid_setLength(uint8_t trackNr, uint8_t value) { }
void euklid_open(uint8_t trackNr) { }
void euklid_setRotation(uint8_t trackNr, uint8_t value, uint8_t patternNr) { }
void euklid_setSteps(uint8_t trackNr, uint8_t value, uint8_t patternNr) { }
void led_updateSeqLeds(void) { }
uint8_t menu_getActiveVoice(void) { return 0; }
uint8_t menu_getSubPage(void) { return 0; }
uint8_t menu_getViewedPattern(void) { return 0; }
void menu_repaint(void) { }
void menu_switchSubPage(uint8_t subPageNr, uint8_t toggle) { }
void preset_morph_tick(void) { }
void seq_addNote(uint8_t trackNr,uint8_t vel, uint8_t note) { }
void seq_armAutomationStep(uint8_t stepNr, uint8_t track,uint8_t isArmed) { }
void seq_clearAutomation(uint8_t trackNr, uint8_t pattern, uint8_t automTrack) { }
void seq_clearTrack(uint8_t trackNr, uint8_t pattern) { }
void seq_copyPattern(uint8_t src, uint8_t dst) { }
void seq_copyTrack(uint8_t srcNr, uint8_t dstNr, uint8_t pattern) { }
uint16_t stub_bpm = 0;
uint8_t stub_extSync = 0;
uint16_t seq_getBpm(void) { return stub_bpm; }
uint8_t seq_getExtSync(void) { return stub_extSync; }
uint8_t seq_getStepUnits(uint8_t trackNr) { return 12; }
void seq_init(void) { }
uint8_t seq_isAutomationStepArmed(void) { return 0; }
uint8_t seq_isRunning(void) { return 0; }
uint8_t seq_isTrackMuted(uint8_t trackNr) { return 0; }
static void midiStub_add(uint8_t status, uint8_t a, uint8_t b);
void seq_midiNoteOff(uint8_t chan) { midiStub_add(0x80 | (chan & 15), 0, 0); }
int stub_djFilter, stub_djReso, stub_recorded, stub_globalPar, stub_globalValue;	//what the MIDI parser has sent
void menu_parseGlobalParam(uint16_t paramNr, uint8_t value)
{
	stub_globalPar = paramNr;
	stub_globalValue = value;
	if(paramNr == PAR_DJ_FILTER) stub_djFilter = value;
	if(paramNr == PAR_DJ_RESO) stub_djReso = value;
}
void seq_recordAutomation(uint8_t voice, uint8_t dest, uint8_t value) { stub_recorded++; }
void seq_resetPosition(void) { }
//MIDI out: the last messages as status, data 1, data 2
uint8_t midiStub[256][3];
int midiStub_num;
static void midiStub_add(uint8_t status, uint8_t a, uint8_t b)
{
	if(midiStub_num < 256) midiStub[midiStub_num][0] = status, midiStub[midiStub_num][1] = a, midiStub[midiStub_num][2] = b;
	midiStub_num++;
}
void seq_sendMidiNoteOn(const uint8_t channel, const uint8_t note, const uint8_t veloc) { midiStub_add(0x90 | channel, note, veloc); }
void seq_sendMidiCC(const uint8_t channel, const uint8_t cc, const uint8_t value) { midiStub_add(0xb0 | channel, cc, value); }
void seq_sendStepInfoToFront(uint16_t stepNr) { }
void seq_setActiveAutomationTrack(uint8_t trackNr) { }
void seq_setBpm(uint16_t bpm) { }
void seq_setErasingMode(uint8_t active) { }
void seq_setExtSync(uint8_t isExt) { }
void seq_setMute(uint8_t trackNr, uint8_t isMuted) { }
void seq_setNextPattern(const uint8_t patNr) { }
void seq_setQuantisation(uint8_t value) { }
void seq_setRecordingMode(uint8_t active) { }
void seq_setRoll(uint8_t voice, uint8_t onOff) { }
void seq_setRollRate(uint8_t rate) { }
void seq_setRunning(uint8_t isRunning) { }
void seq_setShuffle(float shuffle) { }
void seq_setTrackLength(uint8_t trackNr, uint8_t length) { }
void seq_sync(void) { }
void seq_tick(void) { }
void sync_midiResetPosition(void) { }
void sync_midiStartStop(uint8_t isStart) { }
void sync_midiContinue(void) { }
void sync_midiSongPosition(uint16_t position) { }
void uart_clearFrontFifo(void) { }
void uart_processMidi(void) { }
void uart_sendFrontpanelByte(uint8_t data) { }
void uart_sendFrontpanelSysExByte(uint8_t data) { }
void uart_sendMidi(MidiMsg msg) { }
void usb_sendMidi(MidiMsg msg) { }
void usb_process(void) { }
uint8_t activeParameters[NUM_PARAMS];
volatile  uint8_t bCurrentSampleValid;
int16_t dma_buffer[OUTPUT_DMA_SIZE*4];
int16_t dma_buffer2[OUTPUT_DMA_SIZE*4];
RNG_HandleTypeDef hrng;
TIM_HandleTypeDef htim2;
uint8_t menu_activePage;
PatternSet seq_patternSet;
uint8_t seq_resetBarOnPatternChange;
uint8_t seq_selectedStep;
volatile uint32_t systick_ticks;
uint8_t trigger_dividerClockOut1;
uint8_t trigger_prescalerClockInput;
//USB audio (usb_audio.c): the host plays usbStub_host, and what is sent to it is kept
#define USB_STUB_FRAMES OUTPUT_DMA_SIZE
uint8_t usbStub_active, usbStub_stereo;
int16_t usbStub_host[USB_STUB_FRAMES*4];
int16_t usbStub_sent[USB_STUB_FRAMES*6];
int usbStub_numSent;
const int16_t* usbAudio_receive(uint32_t frames) { (void)frames; return usbStub_active ? usbStub_host : 0; }
int16_t* usbAudio_beginSend(uint32_t frames) { (void)frames; return usbStub_active ? usbStub_sent : 0; }
void usbAudio_endSend(uint32_t frames) { usbStub_numSent += frames; }
uint8_t usbAudio_isActive(void) { return usbStub_active; }
uint8_t usbAudio_isStereo(void) { return usbStub_stereo; }
uint8_t usbAudio_isSwitching(void) { return 0; }
//trees up to 0.8
void usbAudio_process(const int32_t* send, int16_t* out, const float* gain, uint32_t frames) { (void)send; (void)out; (void)gain; (void)frames; }
#if __has_include("Soundengine/SampleStream.h")
//no card (the stream itself: test/engine/stream.sh)
#include "Soundengine/SampleStream.h"
SampleStream sampleStream;
uint8_t sampleStream_ring[SAMPLE_RING_SECTORS * SAMPLE_SECTOR];
volatile SampleStreamStats sampleStream_stats;
#ifdef SAMPLE_PASSES
SamplePass sampleStream_pass(const uint32_t from, const uint32_t to, const uint32_t sector, const uint32_t base) { return (SamplePass){ .from = from, .to = to, .sector = sector, .base = base, .repeats = 1 }; }
uint32_t sampleStream_sector(const uint32_t frame) { (void)frame; return 0; }
#endif
#endif
#if __has_include("Soundengine/SampleMemory.h")
//no samples in the flash (the engine sample: also stream.sh)
#include "Soundengine/SampleMemory.h"
uint8_t sampleMemory_numLoaded(void) { return 0; }
uint8_t sampleMemory_get(const uint8_t number, FlashSample* sample) { (void)number; (void)sample; return 0; }
#endif
