# Open-Elexir-02-undboris
The firmware branch usb-audio-stereo adds usb 1+2, usb 1 and usb 2 as an option in the output routing (you have to click the encoder to see the full name; otherwise it only shows USB 3 times). Also the LXR is receiving stereo audio via usb. So you can create 2 FX loops via usb. nice. Still a little buggy. Will work on that. 
Thank you to everyone who made this possible for an idiot like me. 
Pre-Release available as binary. 


# OpenElixir-02

[![Build](https://github.com/tunefish777/openelixir-02/actions/workflows/build.yml/badge.svg)](https://github.com/tunefish777/openelixir-02/actions/workflows/build.yml)

Custom firmware for the Erica Synths LXR-02 drum machine. It is based on the open-source
[LXR V2 firmware](https://github.com/erica-synths/lxr-desktop-app) by Erica Synths.

> OpenElixir-02 is not official Erica Synths firmware and is not affiliated with or approved by
> Erica Synths. You install it at your own risk.

## Goals

- **Sound and timing come first.** Nothing has a higher priority than uninterrupted audio and a
  steady sequencer: menus, the display, the SD card and MIDI all wait for them.
- **More functionality, fully backwards compatible.** OpenElixir-02 extends what is already there.
  Kits, patterns and projects from the stock firmware load and play as before, the MIDI
  implementation is unchanged, and the update works with the stock bootloader.
- **The stock sound stays available.** The core sound is the sound of the official (upstream)
  firmware by Erica Synths. Every change to it comes with a switch in the config menu, so the stock
  sound is always one setting away.

## Features

### Flexible kit and pattern management
- Load full kits, single voices (hold LOAD + step button 1-7) and patterns from any project, and save
  kits and patterns into any project ("Change Project" at the top of the kit and pattern lists).
- The pattern load and save pages list all 64 slots with their names on the encoder. Lit step buttons
  show the slots with steps; the playing pattern blinks slowly, the next one fast.
- Patterns have names, and saving over a used slot asks for confirmation.

### Freely assignable voice engines
Each of the 6 voice slots can run any engine: drum, snare, cymbal, hi-hat, **Modal**,
**String**, **Particle** or **TRX-BD** (select a
voice, then SHIFT + KIT, or NRPN 98). The engines are saved in the kit; stock kits load with the stock
engines. Modal is a struck resonator with up to 24 tuned modes: a mallet, a noise burst or a bow
excites a string, bar, drum skin or bell, shaped by damping, brightness, strike position and hardness.

String (plucked string) and Particle (random resonant grains) come from Mutable Instruments Plaits, TRX-BD
(bass drum with sweep, click and drive) from [SHARD-02](https://github.com/olloylv/shard-lxr02).

Details for kits, patterns and engines: [docs/ENGINES.md](docs/ENGINES.md).

### Expanded sequencer
- **Step arp:** the flam substeps of a step can play a chord (Maj, Min, Dim, Aug and their sevenths) up
  or down, set per step with `chd` and `dir` next to flam and shift.
- **Song mode:** the song page shows the pattern names, the cursor and the playing slot, and
  `REP x01` to `REP x32` repeat the previous pattern before the song continues.
- **Euclid generator** (SHIFT + PERF) up to 64 steps: it starts at the voice's track length and can
  fill all four bars.

### New performance features
- **DJ filter** on the final mix, on the performance page and by MIDI (CC 1, resonance NRPN 139): `dj` left of the center is a low-pass, right
  of it a high-pass, `res` sets the resonance.
- **LFOs on the whole unit:** an LFO can modulate the global sample rate or the DJ filter (target voice
  `Prf`).

- **Reverb** behind the effect of the FX bus (e.g. the delay), with its own send level and a tail of up
  to about 15 s. Press SHIFT + FX again for the next screen (or turn the encoder past the last effect
  parameter):

  | Setting | What it does |
  |---|---|
  | `rev` | send level of the effect's output into the reverb, 0 = off |
  | `dec` | decay time |
  | `dmp` | damping: how much darker the tail gets |

- **Master compressor with ducking**, on the screens behind the reverb.
  It always listens to voice 1, whatever output that uses, and ducks all other voices on outputs 1 and
  2, the FX bus and incoming USB audio. Voice 1 always keeps its level: if it plays through the FX bus,
  the others are ducked in front of the effect (its tail is not). Audio on the USB outputs is not ducked.

  | Setting | What it does |
  |---|---|
  | `duc` | ducking level: the largest gain reduction, 0 = off to 48 dB, fine steps at the bottom |
  | `rel`, `atk` | release (1 ms - 2 s, fine steps up to 20 ms) and attack time |
  | `d/w` | dry/wet for parallel compression: 100 % = only the compressed signal |
  | `thr` | threshold for the level of voice 1 |
  | `amt` | ratio, up to inf:1 |

  Both are saved with the kit; older kits load with both off. New (init) kits have a delay with 22 % `d/w`
  and reverb send 50 on the FX bus: route a voice to `FX` to hear it.

### Improved workflow
- **Faster knobs:** hold SHIFT while turning a knob for bigger steps.
- **Note names** follow the MIDI convention (note 0 is C-1, 60 is C4).
- **Readable values:** clicking the encoder on a parameter shows list values spelled out (Sine,
  Lowpass, Acoustic kick, ...) and numbers also in their unit, e.g. `64 (1473 ms)`, `0 (262Hz C4)`,
  `-33 (LP 894 Hz)`.
- **Uninterrupted playback:** knobs, menus, loading and saving don't interrupt the audio or the
  sequencer.

### Misc.
- **Limiter:** voices and FX are summed in 32 bit and limited per output, so loud kits no longer
  hard-clip. Config menu "lim" switches it off for exactly the stock mix.
- **Wavetables:** config menu "wtf" gives each octave below 440 Hz its own band-limited table (the
  stock firmware plays them all from one); off keeps the stock choice. The interpolation no longer reads
  into the next table, as in the official firmware 1.8.
- **Bug fixes:** many stock firmware bugs fixed (MIDI, sequencer, SD card, memory corruption; most found
  in the firmware review by jhw in
  [erica-synths/lxr-desktop-app#3](https://github.com/erica-synths/lxr-desktop-app/issues/3)), a project
  save that can't lose the saved project, the fixes of the official firmware 1.8, and about 10 % less
  CPU load. Stock issues kept on purpose:
  [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).

The changes of each version are in the [release notes](https://github.com/tunefish777/openelixir-02/releases).

## USB audio (experimental, branch `usb-audio-stereo`)

Config menu "usb" (global settings, off by default). Off: USB-MIDI as before. On: the LXR reconnects as a stereo USB audio (UAC2, 44.1 kHz, 16 bit) + MIDI device.

- LXR to host: only the voices whose audio output is set to "U1" (USB channel 1), "U2" (USB channel 2) or "U12" (stereo, with pan). The FX bus output offers the same three. Those voices are not on the LXR's outputs. With "usb" off they play on output 1 (L1, R1 or St1). (With pattern change mode on auto, a pattern change loads that pattern's kit with its outputs: save the kit to keep them.) (The stock firmware does not know this setting: kits using it are silent on those voices there.)
- Host to LXR: added to output 1 behind the mixer at unity gain, without limiter or volume control (the sum clips at full scale). The master compressor ducks it. It is never sent back to the host.
- The effect on the host comes back on output 1. A voice routed to USB has no dry signal on the LXR.

The USB stack of this mode is [TinyUSB](Middlewares/Third_Party/TinyUSB/README.md). Not yet tested on hardware.

## Building and installing

```sh
cmake --preset release      # add -DARM_TOOLCHAIN_DIR=<toolchain>/bin if arm-none-eabi-gcc isn't on PATH
cmake --build --preset release
```

This creates `build/release/LXR_OpenElixir-02_V<version>.img`. Copy it to the SD card and install it
with the LXR-02's built-in updater (hold the encoder while switching on). The `LXR` prefix in the file
name is required by the updater.

Every push is also built on GitHub Actions: the firmware files are attached to each run in the
[Actions tab](https://github.com/tunefish777/openelixir-02/actions/workflows/build.yml), and the run
summary shows the memory usage compared with the stock firmware.

Requirements, build options, the memory map, troubleshooting and development details are in the
original firmware's README: **[README_LXR.md](README_LXR.md)**.

## Licence

GPL-3.0-only, with the additional terms in [NOTICE.md](NOTICE.md); see [LICENSE](LICENSE). "Erica
Synths", "LXR" and "LXR-02" are trademarks of Erica Synths, and the LXR hardware is their property.
