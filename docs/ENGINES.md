# Voice engines

Each of the 6 voice slots can run any of the 8 engines: drum, snare, cymbal, hi-hat, modal, string,
particle or trx-bd. Track 7
is always the second trigger of slot 6, for any engine: track 6 plays with decay A, track 7 with
decay B, and each cuts the other off (like closed and open hi-hat).

## Changing an engine

On the device: select a voice and press SHIFT + KIT (step button 8) to open the engine menu (like the
load/save menu, it stays open and the step buttons don't show the voice's steps). Turn the encoder to
choose the engine and press the encoder button to apply it. The voice buttons select the voice; a
select button (OSC, AEG, ...) opens that page of the voice, any mode button another menu. Voice 6 and 7 share slot 6.

Via MIDI: NRPN 98 (CC 99 = 0, CC 98 = 98, CC 6 = value), value = slot × 4 + engine, with slots
0-5 and engines 0 drum, 1 snare, 2 cymbal, 3 hi-hat. Example for slot 4 → drum: `B0 63 00 B0 62 62
B0 06 0C`. The other engines have the values 24-29 (modal, 24 + slot), 30-35 (string, 30 + slot),
36-41 (particle, 36 + slot) and 42-47 (trx-bd, 42 + slot). Only a received NRPN changes the
engine; it is not a kit parameter.

When a slot changes its engine, all its sound parameters (including volume, pan, output and LFO)
start from the new engine's defaults (the init kit), its own LFO and velocity targets are turned
off, and modulation and step automation of its engine specific settings are turned off.

The menu pages, value ranges and modulation target names of a slot follow its engine.

## Modal engine

A struck resonator: an exciter drives up to 24 tuned resonators (modes), whose frequency ratios,
decay and levels decide the material, from strings and wooden bars to drum skins and bells. The
resonator replaces the oscillator; filter, amp envelope, drive, transient, LFO, velocity, pan and
output work as with every engine. The pitch comes from coarse, fine and the step note (so the step
arp works); the amp envelope works on top of the ringing as a gate (slot 6: decay A/B as usual).
The menu pages are Drum 1's without oscillator waveform and PWM.

| Role | Name | Setting |
|---|---|---|
| 0 | `exc` exciter | `mlt` mallet (a short hit), `nse` noise burst, `bow` sustained noise while the amp envelope is open |
| 1 | `dmp` damping | how long it rings (30 ms - 9 s); with `bow`, low values turn the tone into breathy, filtered noise |
| 2 | `str` structure | material: harmonic (string) → bar → membrane (drum skin) → bell |
| 3 | `brt` brightness | high modes quieter and shorter when turned down |
| 4 | `pos` position | where it is struck: edge → middle |
| 5 | `hrd` hardness | harder = shorter and brighter hit (mallet, noise burst) |
| 6 | `prt` partials | 8, 12, 16 or 24 modes (more = richer bells and plates, more CPU) |

## String, particle and trx-bd

Three engines from [SHARD-02](https://github.com/olloylv/shard-lxr02); string and particle come from
Plaits by Mutable Instruments. As with modal, they replace the oscillator, and the rest of the voice
(filter, amp envelope, drive, transient, LFO, velocity, pan, output) works as usual. They start with an open
filter; string and trx-bd also with an open amp envelope, as they decay by themselves.

**String**: a plucked string (Karplus-Strong). Velocity makes it brighter and longer.

| Role | Name | Setting |
|---|---|---|
| 1 | `dmp` damping | higher = longer, at the top it doesn't end. Low notes ring for many seconds; the amp envelope can shorten them |
| 2 | `str` structure | below about 30 a buzzing, curved bridge (sitar), about 32 a plain string, above it stiffer and more inharmonic |
| 3 | `brt` brightness | of the pluck and the string |
| 4 | `exc` exciter | level of the pluck's noise in the output |

**Particle**: random grains through 6 resonators. The amp envelope decides how long they run; every hit
starts with a grain.

| Role | Name | Setting |
|---|---|---|
| 1 | `res` diffusion/resonance | below the middle a small diffuse room, above it resonance |
| 2 | `spr` spread | range of the random pitches |
| 3 | `den` density | grains per second |

There is memory for one diffuser: if several particle voices with diffusion sound at once, the first one
gets it and the others are dry meanwhile.

**TRX-BD**: a bass drum with a sine, pitch sweep, click and drive.

| Role | Name | Setting |
|---|---|---|
| 0 | `drv` drive | |
| 1 | `swd` sweep decay | 2 - 250 ms |
| 2 | `swp` sweep | start pitch, up to 60 semitones higher |
| 3 | `hld` hold | time at full level before the decay, up to 120 ms |
| 4 | `clk` click | level of the noise click |
| 5 | `dec` decay | 40 ms - 3 s |

SHARD-02's kits can't be exchanged with OpenElixir-02's: its engines have other numbers.

Older OpenElixir-02 versions and the stock firmware load a slot with an engine they don't know with
the slot's stock engine.

## Scales

The kit has one root note and scale (PERF, third screen: `roo`, `scl`; default C, minor pentatonic), and each voice
slot a switch (`qnt`, OSC page; default off). For a slot that is on, coarse tuning + played note - 60 is moved to the
nearest note of the scale (the lower one if two are as near) and the fine tuning is ignored. FM modulators move
along, so the FM sound stays the same. The knobs keep their values: with `qnt` off everything is as before.
Snap, pitch envelope and pitch modulation by LFO or velocity are not limited, and notes sent by MIDI
are the notes of the steps, not those of the scale. Drums, modal, string, particle and trx-bd have a clear
pitch; with noise or a lot of FM the scale is hard to hear.

Root, scale and switches are saved with the kit. They are not morphed, automated or modulated, and loading a single
voice from another kit keeps them.

## Loading a voice from another kit

Hold LOAD and press one of the step buttons 1-7 (Drum 1 ... OP HH) to load that voice from another
kit, also from other projects, into the active kit. The top line shows "Load: Drum 1", the bottom
line a kit with its number, name and the engine the voice has there. Turn the encoder to choose the
kit and press the encoder button to load the voice; the menu stays open, so several kits can be
tried one after the other, and the voice buttons switch to another voice.

"Change Project" (below kit 0) lists the projects ("Select Project:"); confirming one lists its kits
(its number is shown at the end of the top line). The active project's kits come from memory,
including unsaved changes, like in the load kit menu; other projects' from the SD card. Kits that
were never saved show "Empty".

The voice is loaded completely: its engine and all its sound parameters, volume, pan, output and LFO.
Its LFO target comes along only if that LFO modulated the voice itself or the Perf group. CL HH and OP HH both load
slot 6 (both decays). If the engine changes, the same rules apply as in the engine menu.

## Kits from other projects

The load kit and save kit menus (LOAD/SAVE + KIT) have "Change Project" below kit 0 as well:

- **Load** a kit of another project: it replaces all parameters of the active kit (all voices,
  engines, LFOs incl. targets in other voices, FX, ...). It stays temporary until you save it into a
  slot (of any project, renaming it if you like): nothing writes it, neither a project save (the kit
  slot you had loaded before keeps its sound) nor the autosave, also not after editing it. Loading
  another kit, or a pattern change that loads the pattern's kit, discards it.
- **Save** the active kit into another project: the encoder button on a slot saves it there right
  away with the kit's name (the name of the kit it was loaded from), without the name dialog. To
  rename it, save it into a slot of the active project. Only existing projects can be chosen.

## Patterns from other projects

The pattern load and save pages (LOAD/SAVE + PATTERN) have "Change Project" above slot 1. While
another project is listed, the step buttons keep showing the active project; a step or bank button
returns to it and acts there as usual.

- **Load** a pattern of another project: it replaces the playing pattern at the next pattern change
  (at once while stopped; the playing slot blinks fast meanwhile), only the pattern, the kit stays.
  It is temporary until you save it into a slot: a project save keeps the slot's saved pattern, the
  autosave leaves it out, and a change to another pattern discards it, like unsaved changes.
- **Save** the playing pattern into another project: like saving into a slot of the active project
  (overwrite question for a slot with steps, then "Edit Name?"). Only that project's file is written;
  the saved pattern uses kit 1 there.

## Kits

The engines are saved in kits, projects and the autosave (a block after the 247 parameter bytes of
the `.snd` file). Kits without it, from the stock firmware or anywhere else, load with the stock
engines and sound as before. The stock firmware loads OpenElixir-02 kits too, but plays every slot
with its stock engine.

The same block holds LFO targets in the Perf group (target voice `Prf`: global sample rate, DJ filter
cutoff and resonance). In the parameter bytes such an LFO is stored as targeting nothing, so in the
stock firmware it is simply off.

It ends with the settings of the reverb and the master compressor (kits saved before there was a dry/wet
are converted when they load), followed by the scale. Kits without them load with both off and all voices free;
OpenElixir-02 1.5 ignores them. They are not morphed.

Morph keeps the engines of the source kit; the engine specific settings of a slot whose engine
differs in the morph kit are not morphed.

## MIDI CCs

| Control | Number |
|---|---|
| DJ filter | CC 1 (mod wheel) or NRPN 138 |
| DJ filter resonance | NRPN 139 |

DJ filter: 0 low-pass closed, 63 off, 127 high-pass closed. The channel is any of the voices' or the
global one. CC 1 was the only CC without a function. Some DAWs send CC 1 = 0 when they
stop or reset controllers: that closes the filter; don't route the mod wheel to the LXR then, or turn `dj` back to the
middle. NRPN 138 is `CC 99 = 1, CC 98 = 10, CC 6 = value`, NRPN 139 is `CC 99 = 1, CC 98 = 11, CC 6 = value`. They
aren't recorded as step automation.

All other CC and NRPN numbers are unchanged from the stock firmware. Parameters every engine has (pitch,
filter, envelope, volume, pan, LFO, transient, ...) keep their meaning. Slot 6 decay A is CC 61,
decay B CC 62, for any engine.

Each slot has 7 engine specific controls. Analogous controls of the engines share a role, so a
controller mapping stays meaningful when the engine changes:

| Role | Drum | Snare | Cymbal | Hi-hat | Modal | String | Particle | TRX-BD |
|---|---|---|---|---|---|---|---|---|
| 0 | mod osc wave | – | mod osc 1 wave | mod osc 1 wave | exciter | – | – | drive |
| 1 | pitch EG decay | pitch EG decay | mod osc 2 wave | mod osc 2 wave | damping | damping | diffusion/resonance | sweep decay |
| 2 | pitch EG amount | pitch EG amount | mod osc 2 freq | mod osc 2 freq | structure | structure | spread | sweep |
| 3 | pitch EG slope | pitch EG slope | mod osc 2 gain | mod osc 2 gain | brightness | brightness | density | hold |
| 4 | FM amount | tone/noise mix | mod osc 1 gain | mod osc 1 gain | position | exciter | – | click |
| 5 | FM freq | noise freq | mod osc 1 freq | mod osc 1 freq | hardness | – | – | decay |
| 6 | mix/FM mode | repeat | repeat | – | partials | – | – | – |

The role's CC or NRPN per slot (for the slot's stock engine these are its stock controls):

| Role | Slot 1 | Slot 2 | Slot 3 | Slot 4 | Slot 5 | Slot 6 |
|---|---|---|---|---|---|---|
| 0 | CC 21 | CC 22 | CC 23 | NRPN 95 | CC 24 | CC 26 |
| 1 | CC 71 | CC 72 | CC 73 | CC 74 | CC 25 | CC 27 |
| 2 | CC 75 | CC 76 | CC 77 | CC 78 | CC 31 | CC 35 |
| 3 | CC 79 | CC 80 | CC 81 | CC 82 | CC 33 | CC 37 |
| 4 | CC 83 | CC 85 | CC 87 | CC 29 | CC 32 | CC 36 |
| 5 | CC 84 | CC 86 | CC 88 | CC 28 | CC 30 | CC 34 |
| 6 | NRPN 6 | NRPN 7 | NRPN 8 | CC 69 | CC 70 | NRPN 96 |

NRPN 95 and 96 (formerly unused) are only needed when slot 4 runs a drum, cymbal, hi-hat, modal or
trx-bd engine (role 0) or slot 6 runs a drum, snare, cymbal or modal engine (role 6); they can't be modulated.
