Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.17

- **USB audio `2ch` or `6ch`:** `usb` in the config menu now has three settings. `6ch` is what `on` was: every voice on its own channel. New is
  `2ch`: the finished Main Out (stereo output 1) in stereo, for recording. With both, channels 1+2 and 3+4 from the computer work as
  before. `off` is MIDI only. A saved `on` becomes `6ch`. For the computer `2ch` is a new device: choose it in your DAW.
- **Step arp removed:** `chd` (chord) and `dir` (direction) are gone from the step menu, their two places are free. Steps with an arp
  in older patterns play as plain flams on the step's note. Once such a pattern is saved again, its arp is gone for good.

Everything else is the same as in 0.16.

## What it adds to OpenElixir-02

- **USB audio:** each voice on its own channel to the computer or the Main Out in stereo, two stereo returns for a synth and effects, plus MIDI.
- **FX sends:** two per voice, one to the effect and one to the reverb.
- **Synced delay** for the effect bus.
- **Performance effects** on step buttons 9-16.
- **Reverb** behind the effect, with a tail of up to about 15 s.
- **Master compressor with ducking:** voice 1 (the kick) ducks all other voices, the FX bus and USB audio.
- **Three band EQ** behind the compressor.
- **New voice engines:** String and Particle (from Mutable Instruments Plaits by way of
  [SHARD-02](https://github.com/olloylv/shard-lxr02)), Sine and FM (from MONO2K) and VA
  (from Plaits), for any voice.
- **MIDI tracks** for VSTs and external synths, with their audio back in by USB.
- **Scales:** one root note and scale for the kit, switched on per voice, so random knob turns stay in key.
- **Track settings:** probability, random velocity, humanizer and random notes for all steps of a track, and a reset of all its steps.
- **DJ filter by MIDI:** CC 1, resonance NRPN 139.
- **Less CPU load** for the Modal engine.

From OpenElixir-02 come, among others, freely assignable engines, access to kits and patterns of all projects,
song mode and many bug fixes. Kits, patterns and projects of the stock firmware load as before.

All settings are described in the [README](https://github.com/hardweizen/OLXR2-boris#readme).

## Installing

1. Download `LXR_OLXR2-boris_V0.17.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `OLXR2+boris 0.17` and
   `OpenElixir 1.5`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
