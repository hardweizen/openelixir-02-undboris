Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.17

- **Claudia, a granular effect:** the new effect `cla` (SHIFT + FX) records the last 1.5 s of what the voices send to it and plays them
  back as a cloud of overlapping grains. It is based on the granular mode of Mutable Instruments Clouds, with its feedback: turned up
  far enough, the cloud holds itself.
    - 2nd screen: `pos` position, `siz` grain size, `den` density (center = silent), `fbk` feedback.
    - 3rd screen: `pit` pitch, `tex` texture, `spr` stereo spread, `frz` freeze.
    - It uses the memory of the delay, so only one of the two can run.
- **Freeze button:** hold step button 8 on the PERF page to freeze Claudia.

Kits and projects of earlier versions sound the same.

## What it adds to OpenElixir-02

- **USB audio:** each voice on its own channel to the computer, two stereo returns for a synth and effects, plus MIDI.
- **FX sends:** two per voice, one to the effect and one to the reverb.
- **Synced delay** for the effect bus.
- **Claudia:** a granular effect after Mutable Instruments Clouds.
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

From OpenElixir-02 come, among others, freely assignable engines, access to kits and patterns of all projects, step arp,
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
