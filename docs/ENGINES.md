# Voice engines

Each of the 6 voice slots can run any of the 13 engines: drum, snare, cymbal, hi-hat, modal, string,
particle, sine, fm, VA, stream (samples from the SD card), wavetable (your own, from the flash) or midi (no sound, plays an external instrument). Only one slot at a time can run stream. Track 7
is always the second trigger of slot 6, for any engine: track 6 plays with decay A, track 7 with
decay B, and each cuts the other off (like closed and open hi-hat).

## Changing an engine

On the device: select a voice and press SHIFT + KIT (step button 8) to open the engine menu (like the
load/save menu, it stays open and the step buttons don't show the voice's steps). Turn the encoder to
choose the engine and press the encoder button to apply it; the OSC page of the voice opens. The voice buttons select the voice; a
select button (OSC, AEG, ...) opens that page of the voice, any mode button another menu. Voice 6 and 7 share slot 6.

Via MIDI: NRPN 98 (CC 99 = 0, CC 98 = 98, CC 6 = value), value = slot × 4 + engine, with slots
0-5 and engines 0 drum, 1 snare, 2 cymbal, 3 hi-hat. Example for slot 4 → drum: `B0 63 00 B0 62 62
B0 06 0C`. The other engines have the values 24-29 (modal, 24 + slot), 30-35 (string, 30 + slot),
36-41 (particle, 36 + slot), 48-53 (sine, 48 + slot), 54-59 (fm, 54 + slot), 60-65 (VA, 60 + slot), 72-77 (midi, 72 + slot), 78-83 (stream, 78 + slot) and 84-89 (wavetable, 84 + slot). 42-47 were the removed
engine trx-bd, 66-71 are reserved; both do nothing. Only a received NRPN changes the
engine; it is not a kit parameter.

When a slot changes its engine, all its sound parameters (including volume, pan and LFO)
start from the new engine's defaults (the init kit), only its output stays. Its own LFO and velocity targets are turned
off, and modulation and step automation of its engine specific settings are turned off.

The menu pages, value ranges and modulation target names of a slot follow its engine.

## Modal engine

A struck resonator: an exciter drives up to 24 tuned resonators (modes), whose frequency ratios,
decay and levels decide the material, from strings and wooden bars to drum skins and bells. The
resonator replaces the oscillator; filter, amp envelope, drive, transient, LFO, velocity, pan and
output work as with every engine. The pitch comes from coarse, fine and the step note;
the amp envelope works on top of the ringing as a gate (slot 6: decay A/B as usual).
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

## Stream

Plays a WAV or AIFF file from the folder `streams` of the SD card in place of the oscillator. The rest of the voice works as usual, in stereo for a stereo file.
It starts with the filter off, no drive and an amp envelope that doesn't fall (`dec` 127), so a file plays to its end.

| Role | Name | Setting |
|---|---|---|
| 1 | `smp` sample | number of the file in its folder, 0-127; a click opens the list |
| 6 | - | the folder, set by the list |
| 3 | `trg` trigger | `new`: every step starts it. `run`: steps are ignored while it plays |
| 2 | `lop` loop | `off`, `on`: the part again and again |
| 4 | `sta` start | 0-127 of the file; a click shows the time |
| 5 | `len` length | `all`: to the end of the file, or 1 to 64 steps (16th notes) at the current tempo |

**Files.** WAV, AIFF or uncompressed AIFF-C with PCM data, 16 or 24 bit, mono or stereo, 4 to 96 kHz (44.1 kHz with 16 bit costs the least). Not: 8 bit, 32 bit, float, compressed files. Any
length up to the 4 GB of a file. The card's short names count (8.3): a name with three digits up to 127 in front has this number, if two have the same, the first one. All
others get the free numbers in alphabetical order, so a new file can move them: use digits for files that kits rely on. Up to 128 files per folder.
The list is read at power-on and when a card is inserted.

**Folders.** Up to 32 folders below `streams`, up to 6 deep, each with its own numbers for the files. A click on `smp` opens the list: `back...` (not in the first folder), the folders in alphabetical order (`>NAME`), the files with their
numbers. A click on a folder opens it, a click on a file loads it and closes the list; until then nothing changes. The kit stores a number from 1 to 127 for the folder
that is made from its name and place (0 is `streams` itself), so other folders can be added without a change. Only if two get the same number, the later one on the card takes the next free. The folder
can't be changed by steps.

**One stream.** Only one slot of a kit can have the engine; the engine menu leaves it out for the others. NRPN 98 can still give it to a second slot, then the first one falls silent.

**Hits.** A hit sounds at once, however often. Another file has to be loaded first: when `smp` changes by
step automation, the hit is some milliseconds late. If you turn the knob it is loaded right away.

**`run`** lets a sample go on that is longer than the pattern. A step that would come in its last 0.1 s starts it again, so that a loop cut to the length of the
pattern doesn't miss every second round. A step with another `smp` always starts the new file.

**Start and length.** `sta` is read at every hit, and in a loop also for every repeat. So an LFO, velocity or steps can move through a long file. If the length doesn't fit behind the start,
the start moves back towards the beginning. The length is measured when the part starts, with the tempo and pitch of that moment: it lasts as many steps at any pitch. A loop runs on its own clock, a hit puts it back in
time. A part that starts or ends within the file is faded in over 1 ms and out over 3 ms. Parts below 40 ms are repeated from memory before the start moves on.

**Delay after a move.** The first 2.5 KB of the current start stay in memory. When `sta` moves, the next hit waits for the card, 2-4 ms with a fast one; hits after it at the same place sound at once. In a
loop the next part is already loaded, so it follows `sta` up to 0.1 s later.

**Stopping.** A step with velocity 0, mute and stop fade it out within 6 ms. Note offs by MIDI don't stop it.

**Pitch.** Coarse + step note = 60 (C4) is the original speed, everything else is faster or slower like a tape, at most two octaves up. `qnt`, snap and pitch modulation work.

**Card.** The buffer holds 92 ms of a mono or 46 ms of a stereo file (44.1 kHz, 16 bit); an octave up, half of it. If the card takes longer, there is a gap and the sample goes on
where it was. Loading and saving take turns with the stream. The autosave waits until the sample is over. A file in more than 32 pieces can't be played
(`fragments`): copy it onto the card again.

## Wavetable

Plays a file from the flash of the LXR as a wavetable. Every slot can have the engine. It starts with the filter off and `dec` 127, and with the usual drive.

| Role | Name | Setting |
|---|---|---|
| 1 | `wav` file | 1-5 (0-4 in the kit), the knob and the LFO only reach the loaded ones; a click shows its name |
| 2 | `sub` | level of the sub octave, 0 = off |
| 3 | `pos` position | 0-127 from the first to the last cycle |
| 4 | `swv` sub wave | `tri`, `sqr` or `wav` |
| 5 | `len` window | 256, 512, 1024 or 2048 samples are one cycle. Without a function for ready-made wavetables |

**Loading.** At power-on the LXR compares the first five files of the folder (name, size, date) with those it has loaded, and loads them if something is different. Without a card or without files it
keeps the old ones. The config menu (SHIFT + CONFIG until `Load waves?` appears) shows what is loaded, for example `3/5 files 45%`; a click replaces it by the files in the folder `wavetable` of the card (the
first folder whose name starts with `waveta`). Only the first five are taken: files with a number in front keep the order of their numbers, the others fill the gaps alphabetically, as with stream. They
become 1 to 5. 16, 24 and 32 bit, float and up to 192 kHz are possible, stereo is mixed to mono, all is stored as 16 bit. Numbers are given to
the loaded files only. One that doesn't fit any more is not loaded (`no space`), a smaller one behind it
can still fit. The files that failed are shown with the reason, and how many there were beyond five. The sequencer stops, and while the flash is erased the whole LXR stands still for some seconds. Kits
only store the number.

**Ready-made wavetables.** A file whose length is a multiple of 2048 samples is taken as cycles of 2048 samples, as in Serum and other synths. They are stored with 512 points each, more is never
played. The cycles are mixed as they are, without a change of phase.

**Other files.** The file is divided into windows of `len` samples side by side, each is one cycle of the played note. An eighth of the window is blended with what follows it, so that the cycle closes.
A file shorter than the window is taken as a whole: a single cycle file of any length up to 2048 samples is in tune.

**Position.** Between two cycles it plays a mix of both; those of other files are turned in phase so that they fit each other. A jump glides in about 25 ms.

**Sub octave.** One octave below the note and in phase with it, before the filter and the drive. `tri` is a slightly lopsided, softly clipped triangle, `sqr` the same triangle clipped into a soft square,
`wav` the wavetable at half the speed, so it follows `pos`. While `sub` rises, the sum is turned down (at 127 to half), so it doesn't clip. Another wave starts with the next cycle of the sub octave.

**Pitch.** It follows the notes, whatever the file. High notes use fewer points (they are averaged), which keeps aliasing low. The DC offset of each cycle is removed.

**Memory.** The upper 512 KB of the flash (0x08080000, sectors 6 and 7): 260,600 samples, or 508 cycles of ready-made wavetables. The linker script keeps the firmware out of them. Whether the updater
erases them isn't known; the files are then loaded again the same way.

**Stopping.** The amp envelope, a step with velocity 0, mute and sequencer stop, within 6 ms.

**CPU.** Counted instructions per block of 313,000 cycles with the filter off: 7,000 at rest, 10,000 while the position moves, up to 29,000 in single blocks then. The sub octave adds 2,900 (`tri`, `sqr`) or
5,200 (`wav`). The filter adds 4,200.

## Midi

No sound engine: the track plays a VST or an external synth. Notes and CCs go out by USB and the MIDI jack on the channel of
the voice (`ch`, MIX page, second screen; track 7 has its own channel, the CCs of slot 6 use that of voice 6). All voices start on the same channel, and
the drum tracks send their notes as well: choose one for this track that no other uses.

**Notes.** Step note + coarse tuning (60 = as programmed), moved into the scale if `qnt` is on, by octaves if it would be
outside 0-127. The note override (`nte`) has no effect. `gat` is the length in steps of the track (at `x1` 16ths) at the current tempo: 1/8 to 64, default 0.5,
at the top `hold` until the next note. Track 7 has its own. A new note always ends the one before; so do mute, stop and
another engine.

**CCs.** 0-127, default 64, except attack 0, cutoff 127, resonance 0 and mod wheel 0.

| Page | Knob 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| AEG | `atk` CC 73 | `dec` CC 75 | `sus` CC 79 | `rel` CC 72 |
| MOD | `c16` CC 16 | `c17` CC 17 | `c18` CC 18 | `c19` CC 19 |
| FM | `c20` CC 20 | `c21` CC 21 | `c22` CC 22 | `c23` CC 23 |
| CLICK | `c24` CC 24 | `c25` CC 25 | | |
| FILTER | `cut` CC 74 | `res` CC 71 | `mod` CC 1 | |

A value is sent when it differs from the last one, whatever changed it: knob, step automation, LFO, velocity, morph or a kit. Choosing the
engine sends nothing, so the instrument keeps its sound until you turn a knob. At most one CC goes out every 4.4 ms, over all
tracks, always the latest value; up to four more right before a note, so automation and velocity are there in time.
The MIDI filter for sent notes and CCs applies. If the computer sends the CCs back to the LXR, they change its own settings
(e.g. CC 1 the DJ filter): turn off MIDI thru to the LXR.

**Audio input.** `inp` on the OSC page: `off` or `usb`, channels 1+2 of USB audio in stereo.
It needs USB audio (config `usb`, `2ch` or `6ch`). The computer's audio then goes through the
volume, fader, drive, sample rate reduction, pan (balance if stereo), output and sends of the voice and is ducked like it; on voice 1 it is the trigger of the
ducking instead. Channels 1+2 then no longer play directly on an output (config `u12`, which shows the track instead). On a mono output, stereo is mixed. Mute and
the amp envelope don't affect this audio. With `6ch` the USB channel of the track itself
stays silent: this audio is not sent back to the computer. With `2ch` it is part of the recorded Main Out.

Older OpenElixir-02 versions and the stock firmware load a slot with an engine they don't know with
the slot's stock engine.

## Scales

The kit has one root note and scale (PERF, third screen: `roo`, `scl`; default C, minor pentatonic), and each voice
slot a switch (`qnt`, OSC page; default off). For a slot that is on, coarse tuning + played note - 60 is moved to the
nearest note of the scale (the lower one if two are as near) and the fine tuning is ignored. FM modulators move
along, so the FM sound stays the same. The knobs keep their values: with `qnt` off everything is as before.
Snap, pitch envelope and pitch modulation by LFO or velocity are not limited, and notes sent by MIDI
are the notes of the steps, not those of the scale (except from the engine midi). Drums, modal, string, sine, fm and VA have a clear
pitch, a sample is moved as if it were recorded at C4; with noise or a lot of FM the scale is hard to hear.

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

It ends with the settings of the reverb and the master compressor (kits of the first version, and those from before 0.14 with a
ratio or dry/wet of their own, are converted when they load), followed by the scale, the FX sends of the voices and the EQ. Kits without them load with both off, all voices free and the
sends at 0; OpenElixir-02 1.5 ignores them. They are not morphed. A single voice loaded from a kit brings its sends.

The effect has no dry/wet since there are sends. In a kit without sends, a voice on the FX bus with dry/wet `w`
is converted when it loads (nothing changes if the effect is off):

| `w` | Output | Volume | Sends |
|---|---|---|---|
| up to 67 % | that of the FX bus | times the larger one of `w` and `1 - w` | effect: same ratio of effect to dry as before; reverb: `fx` of the reverb screen |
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

| Role | Drum | Snare | Cymbal | Hi-hat | Modal | String | Particle | Sine | FM | VA |
|---|---|---|---|---|---|---|---|---|---|---|
| 0 | mod osc wave | – | mod osc 1 wave | mod osc 1 wave | exciter | – | – | harmonic | ratio 2 | detune |
| 1 | pitch EG decay | pitch EG decay | mod osc 2 wave | mod osc 2 wave | damping | damping | diffusion/resonance | sweep decay | depth 1 | filter decay |
| 2 | pitch EG amount | pitch EG amount | mod osc 2 freq | mod osc 2 freq | structure | structure | spread | sweep | tone | filter amount |
| 3 | pitch EG slope | pitch EG slope | mod osc 2 gain | mod osc 2 gain | brightness | brightness | density | click | feedback 1 | glide |
| 4 | FM amount | tone/noise mix | mod osc 1 gain | mod osc 1 gain | position | exciter | – | fold | ratio 1 | shape |
| 5 | FM freq | noise freq | mod osc 1 freq | mod osc 1 freq | hardness | – | – | sub | fine 1 | pulse width |
| 6 | mix/FM mode | repeat | repeat | – | partials | – | – | noise | depth 2 | sub |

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

With the engine midi the roles 0-6 are CC 79, 72, 16, 17, the audio input, CC 18 and 19. With stream, role 1 is the sample, 2 the loop, 3 the trigger, 4 the start, 5 the
length and 6 the folder. With wavetable, role 1 is the file, 2 the level of the sub octave, 3 the position,
4 the wave of the sub octave and 5 the length of the window.

NRPN 95 and 96 (formerly unused) are only needed when slot 4 runs a drum, cymbal, hi-hat, modal,
sine, fm or VA engine (role 0) or slot 6 runs a drum, snare, cymbal, modal, sine, fm or VA engine (role 6); they can't be modulated.
