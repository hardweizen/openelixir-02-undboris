Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.7

- **New voice engine VA**, a virtual analog synth for basses: two oscillators from triangle over saw to pulse, sub, filter
  envelope and glide. Its oscillator comes from the virtual analog models of Mutable Instruments Plaits. It needs less CPU
  than the Modal engine.
- A [cheat sheet](https://github.com/hardweizen/openelixir-02-undboris/blob/main/cheatsheet.md) with all functions, menus
  and button combinations.

## What it adds to OpenElixir-02

- **USB audio (experimental):** stereo audio in both directions plus MIDI. Voices and the FX bus can be sent to the
  computer, and its audio comes back into the mix.
- **Reverb** behind the FX bus, with its own send level and a tail of up to about 15 s.
- **Master compressor with ducking:** voice 1 (the kick) ducks all other voices, the FX bus and USB audio, with
  dry/wet for parallel compression.
- **New voice engines:** String and Particle (from Mutable Instruments Plaits by way of
  [SHARD-02](https://github.com/olloylv/shard-lxr02)), Sine and FM (from MONO2K) and VA
  (from Plaits), for any voice.
- **Scales:** one root note and scale for the kit, switched on per voice, so random knob turns stay in key.
- **Track settings:** probability and random velocity for all steps of a track, and a reset of all its steps.
- **DJ filter by MIDI:** CC 1, resonance NRPN 139.
- **Less CPU load** for the Modal engine.

From OpenElixir-02 come, among others, freely assignable engines, access to kits and patterns of all projects, step arp,
song mode and many bug fixes. Kits, patterns and projects of the stock firmware load as before.

All settings are described in the [README](https://github.com/hardweizen/openelixir-02-undboris#readme).
The VA engine is tested on a computer, not yet on the device.

## Installing

1. Download `LXR_undboris_V0.7.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `1.5 undboris 0.7`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
