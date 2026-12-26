<!-- title: wavetables and folders for streams -->
Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.23

- **Your own wavetables:** the new engine `wavetable` (SHIFT + KIT) plays them from the LXR's memory, on any number of voices. Put up to five WAV files into the folder `wavetable` on the card and load them
  once with SHIFT + CONFIG, third screen `Load waves?`. `pos` moves smoothly through the wavetable, by knob, per step, by velocity or LFO. Ready-made wavetables (2048 samples per cycle) work, and so does
  any other sound.
- **Sub octave for `wavetable`:** `sub` sets its level, `swv` its wave: a dirty triangle (`tri`), a soft square (`sqr`) or the wavetable itself (`wav`).
- **Start and length for `stream`:** `sta` is where in the file a hit starts, `len` how many steps it plays. With `lop` = `on`, an LFO on `sta` moves through a long file piece by piece.
- **Folders for `stream`:** a click on `smp` opens a list of the files on the card, with folders. `back...` leads out of a folder, a click on a file loads it. Each kit remembers the folder.
  Files that are already in `streams` keep their numbers.
- **Engine menu:** choosing an engine opens the OSC page of the voice right away.

The versions 0.21 and 0.22 were test versions without a release. Everything else is the same as in 0.20.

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
- **Samples** of any length straight from the SD card, on one voice.
- **Your own wavetables** from the LXR's memory, on any voice.
- **MIDI tracks** for VSTs and external synths, with their audio back in by USB.
- **Scales:** one root note and scale for the kit, switched on per voice, so random knob turns stay in key.
- **Track speed:** each track at its own speed, from a quarter to four times, with triplets.
- **Track settings:** probability, random velocity, humanizer and random notes for all steps of a track, and a reset of all its steps.
- **Mikado:** random rhythms and notes for a track, in the kit's scale.
- **DJ filter by MIDI:** CC 1, resonance NRPN 139.
- **Less CPU load** for the Modal engine.

From OpenElixir-02 come, among others, freely assignable engines, access to kits and patterns of all projects,
song mode and many bug fixes. Kits, patterns and projects of the stock firmware load as before.

All settings are described in the [README](https://github.com/hardweizen/OLXR2-boris#readme).

## Installing

1. Download `LXR_OLXR2-boris_V0.23.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `OLXR2+boris 0.23` and
   `OpenElixir 1.5`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
