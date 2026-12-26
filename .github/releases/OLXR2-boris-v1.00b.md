<!-- title: SD card by USB, wavetables load at power-on -->
Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

**This is a beta release.** It is not recommended to be used in an actual live show, though the author personally doesn't care and does it anyway.
If you notice any strange or faulty behaviour please get in touch so we can fix it.

## New in 1.00b

- **SD card on the computer:** press SHIFT + CONFIG until `SD card to USB?` appears and click the encoder: the card is a drive on the computer, for samples, wavetables, backups and firmware updates.
  All sound stops meanwhile. Eject the drive on the computer to go on.
- **AIFF files** (`.aif`, `.aiff`) work like WAV files, as samples and as wavetables.
- **Wavetables load by themselves:** when you switch the LXR on, it loads the files of the folder `wavetable`, but only if they are new or changed. Loading by hand still works.
- **`wav` only offers the loaded wavetables.**
- **The OSC page of the wavetable** has a new order: `pos` `sub` `swv` `wav`, then `len` `coa` `fin` `qnt`.
- **Changing the engine of a voice** holds up the sound and the sequencer much shorter than before.

Everything else is the same as in 0.23. After this update the wavetables are loaded once more.

## What it adds to OpenElixir-02

- **USB audio:** each voice on its own channel to the computer or the Main Out in stereo, two stereo returns for a synth and effects, plus MIDI.
- **FX sends:** two per voice, one to the effect and one to the reverb.
- **The SD card as a USB drive,** without taking it out.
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

1. Download `LXR_OLXR2-boris_V1.00b.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `OLXR2+boris` and
   `1.00b (OE 1.5)`; OE is OpenElixir.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
