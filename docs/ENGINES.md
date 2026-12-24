# Voice engines

Each of the 6 voice slots can run any of the 11 engines: drum, snare, cymbal, hi-hat, modal, string,
particle, sine, fm, VA or Claudia (not slot 1, and once per kit). Track 7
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
36-41 (particle, 36 + slot), 48-53 (sine, 48 + slot), 54-59 (fm, 54 + slot), 60-65 (VA, 60 + slot) and 67-71 (Claudia, 66 + slot). 42-47 were the removed
engine trx-bd and do nothing. Only a received NRPN changes the
engine; it is not a kit parameter.

When a slot changes its engine, all its sound parameters (including volume, pan and LFO)
start from the new engine's defaults (the init kit), only its output stays. Its own LFO and velocity targets are turned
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

## String and particle

Two engines from [SHARD-02](https://github.com/olloylv/shard-lxr02); string and particle come from
Plaits by Mutable Instruments. As with modal, they replace the oscillator, and the rest of the voice
(filter, amp envelope, drive, transient, LFO, velocity, pan, output) works as usual. They start with an open
filter; string also with an open amp envelope, as it decays by itself.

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

SHARD-02's kits can't be exchanged with OpenElixir-02's: its engines have other numbers.

## Sine and fm

Two engines from [MONO2K](https://github.com/InigoHernandez/mono2k) by Iñigo Hernández, who modelled them on the
Monomachine's GND-SIN and FM+STAT (its own code, not affiliated with Elektron). They replace the oscillator like the engines above, and the amp envelope
decides how long they sound. Every hit starts the waves anew. The settings behave as in MONO2K; coarse and fine
take the place of its TUNE.

**Sine**: a sine for basses, toms and kicks. It starts as a kick; with sweep and click at 0 it is a plain sine.

| Role | Name | Setting |
|---|---|---|
| 1 | `swd` sweep decay | 0.3 ms - 6.6 s until the sweep is over |
| 3 | `clk` click | level of a short noise burst at the start |
| 2 | `swp` sweep | start pitch, up to 48 semitones higher |
| 4 | `fld` fold | wavefolder: more and more overtones |
| 5 | `sub` sub | sine an octave down |
| 0 | `hrm` harmonic | 2nd harmonic |
| 6 | `noi` noise | level of the noise |

**FM**: a sine carrier with two sine modulators side by side. The carrier always plays the note.

| Role | Name | Setting |
|---|---|---|
| 1 | `de1` depth 1 | up to 64 the depth of modulator 1; above, full depth that decays from the hit, the higher the faster |
| 3 | `fb1` feedback 1 | modulator 1 modulates itself: brighter, at the top noisy |
| 2 | `ton` tone | low-pass for both modulators: the lower, the softer |
| 4 | `ra1` ratio 1 | pitch of modulator 1 relative to the note, 24 steps from 1/64 to 4 |
| 5 | `fi1` fine 1 | detunes modulator 1 (64 = in tune) for beating and bell sounds |
| 0 | `ra2` ratio 2 | pitch of modulator 2 |
| 6 | `de2` depth 2 | depth of modulator 2 |

Kits with trx-bd, an engine of undboris 0.3 and 0.4, load with the sine engine: sweep and click are taken over (the
sweep up to 48 semitones), its decay becomes that of the amp envelope; drive and hold are left out. Step
automation and modulation of its settings then change other settings.

## VA

A virtual analog synth, made for basses. The sound source is the oscillator and sub of the virtual analog models of
[Mutable Instruments Plaits](https://github.com/pichenettes/eurorack); the second oscillator, filter envelope and
glide are added here, and the voice's own filter takes the place of Plaits'. It starts as a saw with sub and the filter
type `LP2`; every other filter type works as well.

| Role | Name | Setting |
|---|---|---|
| 1 | `fdc` filter decay | 10 ms - 5 s until the filter envelope is over |
| 3 | `gld` glide | time to slide to a new note, 10 ms - 2 s, 0 = off |
| 2 | `fam` filter amount | how far each hit opens the filter above its cutoff, up to 7 octaves, 0 = off |
| 4 | `shp` shape | 0 triangle, 64 saw, 127 pulse, and everything in between |
| 5 | `pw` pulse width | 50 % (square) - 97 % (narrow); skews the triangle, no effect on the pure saw |
| 0 | `det` detune | second oscillator, up to 100 cents apart, 0 = only one oscillator |
| 6 | `sub` sub | square an octave below |

The oscillators run on when a sounding voice is hit again; from silence they start in the same phase, so every hit
sounds the same. An acid line: `shp` 64 or 127, short `fdc`, high `fam` and resonance, a little `gld` and drive. A
reese: `det` around 60, `fam` 0, long decay, an LFO on the cutoff.

## Claudia

A granular processor in the spirit of Mutable Instruments Clouds, with code of its own. It has no sound itself: it records the
last 0.74 s of another track (half the sample rate, 8 bit mu-law, mono) and plays them back in short grains.

| Role | Name | Setting |
|---|---|---|
| 1 | `pos` position | where in the recording the grains start, 0 = now, 127 = the oldest sound |
| 3 | `siz` size | length of a grain, 10 - 350 ms |
| 2 | `den` density | middle: one grain at a time with gaps. To the left more and more at even distances, to the right at random distances and places; up to 8 overlap |
| 4 | `inp` input | the track it listens to |
| 5 | `d/w` dry/wet | 0 = only the input track, 64 (default) = both at full level, 127 = only Claudia. The input track gets quieter on its output and in its sends |
| 0 | `tex` texture | edges of the grains, 0 = hard, 127 = soft |
| – | `fbk` feedback | how much of the grains is recorded again: repeats, dense clouds, at the top endless. 0 = off. No effect while frozen |
| 6 | `frz` freeze | the recording stands still and the grains go on playing it |

- **Input:** the tracks are calculated from left to right, so Claudia can only choose tracks to its left. Voice 1 has none and
  can't run it. It starts with its left neighbour. It hears the track with its volume, filter and drive, but without
  pan and sends. Voice 1 keeps ducking the others when `d/w` turns it down.
- **Pitch:** coarse, fine and the notes of the steps transpose the grains, up to 2 octaves up or down; coarse 0 and note C3 (60) is the
  original pitch. With `fbk` every repeat is transposed again, so the sound climbs or
  falls step by step. Long grains get shorter when they are transposed far up.
- **Feedback** is the 8th setting and uses the place of the pulse width: NRPN 100-105 for slot 1-6. It is saved, automated and
  modulated like the others.
- **Steps:** with the longest decay (the default) Claudia sounds all the time, and a step starts a grain and sets pitch and velocity. With a
  shorter decay its amp envelope opens only on steps. On slot 6 the decay of track 6 counts. Muting the track silences it in both cases.
- **The rest of the voice** (filter, drive, sample rate, output, both sends, LFO) works on the grains as in every engine.
  With `out` off and the reverb send up it is heard only in the reverb.
- **One per kit:** there is memory for one recording. The engine menu and NRPN don't offer a second one. If one comes
  in with a voice from another kit, only the leftmost sounds.
- With `frz` on and the longest decay it also plays on when the sequencer has stopped.

Older OpenElixir-02 versions and the stock firmware load a slot with an engine they don't know with
the slot's stock engine.

## Scales

The kit has one root note and scale (PERF, third screen: `roo`, `scl`; default C, minor pentatonic), and each voice
slot a switch (`qnt`, OSC page; default off). For a slot that is on, coarse tuning + played note - 60 is moved to the
nearest note of the scale (the lower one if two are as near) and the fine tuning is ignored. FM modulators move
along, so the FM sound stays the same. The knobs keep their values: with `qnt` off everything is as before.
Snap, pitch envelope and pitch modulation by LFO or velocity are not limited, and notes sent by MIDI
are the notes of the steps, not those of the scale. Drums, modal, string, sine, fm and VA have a clear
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
are converted when they load), followed by the scale and the FX sends of the voices. Kits without them load with both off, all voices free and the
sends at 0; OpenElixir-02 1.5 ignores them. They are not morphed. A single voice loaded from a kit brings its sends.

The effect has no dry/wet since there are sends. In a kit without sends, a voice on the FX bus with dry/wet `w`
is converted when it loads (nothing changes if the effect is off):

| `w` | Output | Volume | Sends |
|---|---|---|---|
| up to 67 % | that of the FX bus | times the larger one of `w` and `1 - w` | effect: same ratio of effect to dry as before; reverb: `fxs` of the FX page |
| above 67 % | stays `FX` (can't be chosen any more, only left) | times `w` | none, the dry part is lost |

Up to 50 % the ratio is exact. Between 50 and 67 % the effect is a little quieter than before, because a send can't be louder
than the voice. Drive and compressor depend on the level, so they sound cleaner than before.

Morph keeps the engines of the source kit; the engine specific settings of a slot whose engine
differs in the morph kit are not morphed.

## MIDI CCs

| Control | Number |
|---|---|
| DJ filter | CC 1 (mod wheel) or NRPN 138 |
| DJ filter resonance | NRPN 139 |
| Send to the effect, slot 1-6 | NRPN 163-168 (`CC 99 = 1, CC 98 = 35-40`) |
| Send to the reverb, slot 1-6 | NRPN 169-174 (`CC 99 = 1, CC 98 = 41-46`) |

DJ filter: 0 low-pass closed, 63 off, 127 high-pass closed. The channel is any of the voices' or the
global one. CC 1 was the only CC without a function. Some DAWs send CC 1 = 0 when they
stop or reset controllers: that closes the filter; don't route the mod wheel to the LXR then, or turn `dj` back to the
middle. NRPN 138 is `CC 99 = 1, CC 98 = 10, CC 6 = value`, NRPN 139 is `CC 99 = 1, CC 98 = 11, CC 6 = value`. They
aren't recorded as step automation.

The NRPN of the effect's dry/wet has no function any more. All other CC and NRPN numbers are unchanged from the stock firmware. Parameters every engine has (pitch,
filter, envelope, volume, pan, LFO, transient, ...) keep their meaning. Slot 6 decay A is CC 61,
decay B CC 62, for any engine.

Each slot has 7 engine specific controls. Analogous controls of the engines share a role, so a
controller mapping stays meaningful when the engine changes:

| Role | Drum | Snare | Cymbal | Hi-hat | Modal | String | Particle | Sine | FM | VA | Claudia |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 0 | mod osc wave | – | mod osc 1 wave | mod osc 1 wave | exciter | – | – | harmonic | ratio 2 | detune | texture |
| 1 | pitch EG decay | pitch EG decay | mod osc 2 wave | mod osc 2 wave | damping | damping | diffusion/resonance | sweep decay | depth 1 | filter decay | position |
| 2 | pitch EG amount | pitch EG amount | mod osc 2 freq | mod osc 2 freq | structure | structure | spread | sweep | tone | filter amount | density |
| 3 | pitch EG slope | pitch EG slope | mod osc 2 gain | mod osc 2 gain | brightness | brightness | density | click | feedback 1 | glide | size |
| 4 | FM amount | tone/noise mix | mod osc 1 gain | mod osc 1 gain | position | exciter | – | fold | ratio 1 | shape | input |
| 5 | FM freq | noise freq | mod osc 1 freq | mod osc 1 freq | hardness | – | – | sub | fine 1 | pulse width | dry/wet |
| 6 | mix/FM mode | repeat | repeat | – | partials | – | – | noise | depth 2 | sub | freeze |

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

NRPN 95 and 96 (formerly unused) are only needed when slot 4 runs a drum, cymbal, hi-hat, modal,
sine, fm, VA or Claudia engine (role 0) or slot 6 runs a drum, snare, cymbal, modal, sine, fm, VA or Claudia engine (role 6); they can't be modulated.
