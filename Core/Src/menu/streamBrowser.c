/*
 * streamBrowser.c
 *
 * Copyright (C) 2026 OLXR2+boris contributors
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */
#include "menu/streamBrowser.h"
#include "menu/menu.h"
#include "Preset/PresetManager.h"
#include "Preset/KitEngines.h"
#include "Soundengine/Soundengine.h"
#include "Soundengine/SampleStream.h"
#include "Soundengine/DSPAudio/SampleSource.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include <frontPanelParser_ui.h>
#include <stdio.h>
#include <string.h>

//the list: "back..." (not in the first folder), the folders, the files

static WavName browser_files[NUM_SAMPLES];
static uint8_t browser_slot;
static uint8_t browser_folder;
static uint8_t browser_numFolders;
static uint8_t browser_numFiles;
static uint8_t browser_cursor;
static uint8_t browser_numBack;		//0 in the first folder, else 1

//---------------------------------------------------
static uint8_t browser_slotOf(const uint16_t par)
{
	uint8_t slot = 0;
	while(slot < NUM_VOICE_SLOTS && (kitEngines[slot] != ENGINE_STREAM || slot_rolePar[slot][SAMPLE_ROLE_NUMBER] != par))
		slot++;
	return slot;
}
uint8_t streamBrowser_isFor(const uint16_t par)
{
	return browser_slotOf(par) < NUM_VOICE_SLOTS;
}
//---------------------------------------------------
//number of the file at a place among the files, and the other way round
static uint8_t browser_fileAt(uint8_t place)
{
	uint8_t number = 0;
	for(;number<NUM_SAMPLES-1;number++)
	{
		if(browser_files[number][0] && place-- == 0)
			break;
	}
	return number;
}
static uint8_t browser_placeOf(const uint8_t number)
{
	uint8_t place = 0;
	for(uint8_t i=0;i<number;i++)
		place += browser_files[i][0] != 0;
	return place;
}
static void browser_show(const uint8_t folder)
{
	const uint8_t bg = soundengine_backgroundAudioBegin();
	browser_folder = sampleStream_folderExists(folder) ? folder : 0;
	browser_numFiles = sampleStream_listFiles(browser_folder, browser_files);
	soundengine_backgroundAudioEnd(bg);
	browser_numBack = browser_folder != 0;
	browser_numFolders = 0;
	while(sampleStream_subFolder(browser_folder, browser_numFolders))
		browser_numFolders++;
}
//---------------------------------------------------
void streamBrowser_open(const uint16_t par)
{
	browser_slot = browser_slotOf(par);
	const uint8_t folder = activeParameters[slot_rolePar[browser_slot][SAMPLE_ROLE_FOLDER]];
	const uint8_t number = activeParameters[par];
	browser_show(folder);
	browser_cursor = 0;
	if(folder == browser_folder && number < NUM_SAMPLES && browser_files[number][0])
		browser_cursor = (uint8_t)(browser_numBack + browser_numFolders + browser_placeOf(number));
}
//---------------------------------------------------
void streamBrowser_encoder(const int8_t inc)
{
	const int16_t num = browser_numBack + browser_numFolders + browser_numFiles;
	const int16_t cursor = browser_cursor + inc;
	browser_cursor = (uint8_t)(cursor < 0 || num == 0 ? 0 : cursor >= num ? num - 1 : cursor);
}
//---------------------------------------------------
static void browser_set(const uint8_t role, const uint8_t value)
{
	const uint8_t par = slot_rolePar[browser_slot][role];
	activeParameters[par] = value;
	if(par < 128)
		frontPanel_sendData(MIDI_CC, par, value);
	else
		frontPanel_sendData(CC_2, (uint8_t)(par - 128), value);
}
uint8_t streamBrowser_click(void)
{
	if(browser_cursor < browser_numBack)
	{
		//the cursor on the folder that was open
		const uint8_t from = browser_folder;
		browser_show(sampleStream_parentFolder(from));
		uint8_t place = 0;
		while(place + 1 < browser_numFolders && sampleStream_subFolder(browser_folder, place) != from)
			place++;
		browser_cursor = browser_numBack + place;
		return 0;
	}
	const uint8_t place = browser_cursor - browser_numBack;
	if(place < browser_numFolders)
	{
		browser_show(sampleStream_subFolder(browser_folder, place));
		browser_cursor = browser_numFolders + browser_numFiles ? browser_numBack : 0;
		return 0;
	}
	if(browser_numFiles == 0)
		return 1;		//nothing on the card
	preset_touchTimer(PRESET_KIT_TIMER);
	browser_set(SAMPLE_ROLE_FOLDER, browser_folder);
	browser_set(SAMPLE_ROLE_NUMBER, browser_fileAt((uint8_t)(place - browser_numFolders)));
	return 1;
}
//---------------------------------------------------
//"DRUMS           " / ">BREAKS" or "KICK         007"
void streamBrowser_repaint(char lines[2][17])
{
	char name[12], text[17];
	memset(lines[0], ' ', 16);
	memset(lines[1], ' ', 16);
	sampleStream_folderName(browser_folder, name);
	memcpy(lines[0], name, strlen(name));
	const uint8_t place = browser_cursor - browser_numBack;
	if(browser_cursor < browser_numBack)
		strcpy(text, "back...");
	else if(place < browser_numFolders)
	{
		sampleStream_folderName(sampleStream_subFolder(browser_folder, place), name);
		snprintf(text, sizeof(text), ">%s", name);
	}
	else if(browser_numFiles == 0)
		strcpy(text, "no files");
	else
	{
		const uint8_t number = browser_fileAt((uint8_t)(place - browser_numFolders));
		wavFile_text(browser_files[number], WAV_OK, name);
		snprintf(text, sizeof(text), "%-13s%3u", name, number);
	}
	memcpy(lines[1], text, strlen(text));
}
