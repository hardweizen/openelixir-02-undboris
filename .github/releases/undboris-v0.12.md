Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.12

- **Performance effects:** press PERF and hold one of the step buttons 9-16. Nothing in the kit or the pattern changes.
  - 9-12 `Loop 4`, `Loop 8`, `Loop 16`, `Loop 32`: repeat a 1/4, 1/8, 1/16 or 1/32 in time. The pattern goes on underneath.
  - 13 `Low-pass` and 14 `High-pass`: filter sweeps over two bars.
  - 15 `Dub`: all voices into the delay and the reverb; without their bass, the echoes grow into a wall of noise.
  - 16 `Short`: cuts all sounds to about 60 ms.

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
- **Track settings:** probability and random velocity for all steps of a track, and a reset of all its steps.
- **DJ filter by MIDI:** CC 1, resonance NRPN 139.
- **Less CPU load** for the Modal engine.

From OpenElixir-02 come, among others, freely assignable engines, access to kits and patterns of all projects, step arp,
song mode and many bug fixes. Kits, patterns and projects of the stock firmware load as before.

All settings are described in the [README](https://github.com/hardweizen/openelixir-02-undboris#readme).

## Installing

1. Download `LXR_undboris_V0.12.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `1.5 undboris0.12`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
