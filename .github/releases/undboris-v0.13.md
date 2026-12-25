Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.13

Track settings on the last screen of the step menu (SHIFT + VOICE, press again), saved with the pattern:

- **Humanizer `hum`:** hits drift slightly early or late, at most 20 ms, like a player instead of at random.
- **Game of Life `not` 1-50:** Conway's rules switch steps on and off and change their notes, a generation with every pass of the
  track. The higher the value, the more steps take part.
- **Random notes `not` 51-100:** steps play other notes of the kit's scale, up to two octaves away.
- `rnd` (random velocity) is now called `vel`.

On the first screen of the step menu:

- **Conditions `cnd`:** a step plays only in some passes of its track, from `1:2` (every other) to `4:4` (every fourth).

## What it adds to OpenElixir-02

- **USB audio:** each voice on its own channel to the computer, two stereo returns for a synth and effects, plus MIDI.
- **FX sends:** two per voice, one to the effect and one to the reverb.
- **Synced delay** for the effect bus.
- **Performance effects** on step buttons 9-16.
- **Reverb** behind the effect, with a tail of up to about 15 s.
- **Master compressor with ducking:** voice 1 (the kick) ducks all other voices, the FX bus and USB audio, with
  dry/wet for parallel compression.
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

All settings are described in the [README](https://github.com/hardweizen/openelixir-02-undboris#readme).

## Installing

1. Download `LXR_undboris_V0.13.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `1.5 undboris0.13`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
