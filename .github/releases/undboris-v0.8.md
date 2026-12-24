Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.8

- **FX sends:** every voice has a send to the effect (`fx`) and one straight to the reverb (`rev`) on the 3rd screen of its MIX page. They replace
  the effect's dry/wet; `FX` is no longer in the list of a voice's outputs. The master compressor stays
  last, so voice 1 ducks effect and reverb too.
- The four settings of an effect are on one screen, and the reverb's `rev` on the FX page is now called `fxs`.
- Fixed: SHIFT + VOICE now also reaches the last screen of the step menu (`prb`, `rnd`).
- Older kits are converted when they load. With a `d/w` above 50 %, or with drive and compressor, voices on `FX` can
  sound different.

## What it adds to OpenElixir-02

- **USB audio (experimental):** stereo audio in both directions plus MIDI. Voices and the FX bus can be sent to the
  computer, and its audio comes back into the mix.
- **FX sends:** two per voice, one to the effect and one to the reverb.
- **Reverb** behind the effect, with a tail of up to about 15 s.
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

## Installing

1. Download `LXR_undboris_V0.8.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `1.5 undboris 0.8`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
