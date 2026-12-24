Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.6

- **Probability of a whole track:** `prb` on the last screen of the step menu thins out all steps at once and leaves
  their own values untouched.
- **Random velocity:** `rnd` next to it plays every hit up to that much softer than the velocity of its step.
- **Reset all steps** of a track (SHIFT + COPY, `clear [steps]?`): note C4, velocity 127, probability 100 %, no shift, no
  automation. The rhythm stays.
- **Outputs:** a voice keeps its output when its engine changes, and `FX` comes right after `St1` in the list.

## What it adds to OpenElixir-02

- **USB audio (experimental):** stereo audio in both directions plus MIDI. Voices and the FX bus can be sent to the
  computer, and its audio comes back into the mix.
- **Reverb** behind the FX bus, with its own send level and a tail of up to about 15 s.
- **Master compressor with ducking:** voice 1 (the kick) ducks all other voices, the FX bus and USB audio, with
  dry/wet for parallel compression.
- **New voice engines:** String and Particle (from Mutable Instruments Plaits by way of
  [SHARD-02](https://github.com/olloylv/shard-lxr02)), Sine and FM (from MONO2K), for any voice.
- **Scales:** one root note and scale for the kit, switched on per voice, so random knob turns stay in key.
- **Track settings:** probability and random velocity for all steps of a track, and a reset of all its steps.
- **DJ filter by MIDI:** CC 1, resonance NRPN 139.
- **Less CPU load** for the Modal engine.

From OpenElixir-02 come, among others, freely assignable engines, access to kits and patterns of all projects, step arp,
song mode and many bug fixes. Kits, patterns and projects of the stock firmware load as before.

All settings are described in the [README](https://github.com/hardweizen/openelixir-02-undboris#readme).
The two output changes of 0.6 are tested on a computer, not yet on the device.

## Installing

1. Download `LXR_undboris_V0.6.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `1.5 undboris 0.6`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
