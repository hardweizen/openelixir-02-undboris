Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.4

- **Scales:** choose one root note and scale for the kit (press PERF until `roo` and `scl` appear) and switch it on
  per voice (`qnt` on the OSC page). Random knob turns and step notes then stay in key.

## What it adds to OpenElixir-02

- **USB audio (experimental):** stereo audio in both directions plus MIDI. Voices and the FX bus can be sent to the
  computer, and its audio comes back into the mix.
- **Reverb** behind the FX bus, with its own send level and a tail of up to about 15 s.
- **Master compressor with ducking:** voice 1 (the kick) ducks all other voices, the FX bus and USB audio, with
  dry/wet for parallel compression.
- **New voice engines:** String and Particle (from Mutable Instruments Plaits) and the TRX-BD bass drum
  (from [SHARD-02](https://github.com/olloylv/shard-lxr02)), for any voice.
- **DJ filter by MIDI:** CC 1, resonance NRPN 139.
- **Less CPU load** for the Modal engine.

From OpenElixir-02 come, among others, freely assignable engines, access to kits and patterns of all projects, step arp,
song mode and many bug fixes. Kits, patterns and projects of the stock firmware load as before.

All settings are described in the [README](https://github.com/hardweizen/openelixir-02-undboris#readme).
The scales, String, Particle, TRX-BD and the DJ filter by MIDI are tested on a computer, not yet on the device.

## Installing

1. Download `LXR_undboris_V0.4.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `1.5 undboris 0.4`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
