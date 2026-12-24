Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.10

- **SHIFT + RELOAD switches the DJ filter off,** together with going back to the saved pattern and kit. The filter is still not
  saved and stays where it is when the pattern changes.
- **Steady pattern changes:** a pattern that loads its own kit could cut its first step short and run a 16th early at high tempo.
- **Drum engine:** no more click when a note starts while the one before still sounds, e.g. as a bass with a long decay.
- **MIDI under load:** dense USB MIDI from a DAW no longer gets lost or delayed, also while a kit is loaded or saved. When an output
  can't keep up, CCs are left out first, and the clock goes ahead of everything else at the MIDI jack.
- **MIDI clock:** Continue goes on where Stop came, or at the DAW's song position. A pattern change that loads a kit no longer plays
  a step early. Song Select is no longer mistaken for a program change.
- **SD card:** pulling the card out while it is in use no longer blocks the controls for good.
- **After a crash** the outputs are muted (they buzzed) and the display shows `Crash! Restart` with a code.

## What it adds to OpenElixir-02

- **USB audio:** each voice on its own channel to the computer, two stereo returns for a synth and effects, plus MIDI.
- **FX sends:** two per voice, one to the effect and one to the reverb.
- **Reverb** behind the effect, with a tail of up to about 15 s.
- **Master compressor with ducking:** voice 1 (the kick) ducks all other voices, the FX bus and USB audio, with
  dry/wet for parallel compression.
- **New voice engines:** String and Particle (from Mutable Instruments Plaits by way of
  [SHARD-02](https://github.com/olloylv/shard-lxr02)), Sine and FM (from MONO2K) and VA
  (from Plaits), for any voice.
- **MIDI tracks** for VSTs and external synths, with their audio back in by USB.
- **Scales:** one root note and scale for the kit, switched on per voice, so random knob turns stay in key.
- **Track settings:** probability and random velocity for all steps of a track, and a reset of all its steps.
- **DJ filter by MIDI:** CC 1, resonance NRPN 139.
- **Less CPU load** for the Modal engine.

From OpenElixir-02 come, among others, freely assignable engines, access to kits and patterns of all projects, step arp,
song mode and many bug fixes. Kits, patterns and projects of the stock firmware load as before.

All settings are described in the [README](https://github.com/hardweizen/openelixir-02-undboris#readme).

## Installing

1. Download `LXR_undboris_V0.10.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `1.5 undboris0.10`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
