Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.5

- **Two new voice engines**, from [MONO2K](https://github.com/InigoHernandez/mono2k): **Sine** (wavefolder, sub, harmonic, noise,
  pitch sweep, click) for basses, toms and kicks, and **FM** (a sine with two modulators) for bells, metal and hard basses.
- The bass drum TRX-BD is gone. Kits with it load with a similar kick of the Sine engine.

## What it adds to OpenElixir-02

- **USB audio (experimental):** stereo audio in both directions plus MIDI. Voices and the FX bus can be sent to the
  computer, and its audio comes back into the mix.
- **Reverb** behind the FX bus, with its own send level and a tail of up to about 15 s.
- **Master compressor with ducking:** voice 1 (the kick) ducks all other voices, the FX bus and USB audio, with
  dry/wet for parallel compression.
- **New voice engines:** String and Particle (from Mutable Instruments Plaits by way of
  [SHARD-02](https://github.com/olloylv/shard-lxr02)), Sine and FM (from MONO2K), for any voice.
- **Scales:** one root note and scale for the kit, switched on per voice, so random knob turns stay in key.
- **DJ filter by MIDI:** CC 1, resonance NRPN 139.
- **Less CPU load** for the Modal engine.

From OpenElixir-02 come, among others, freely assignable engines, access to kits and patterns of all projects, step arp,
song mode and many bug fixes. Kits, patterns and projects of the stock firmware load as before.

All settings are described in the [README](https://github.com/hardweizen/openelixir-02-undboris#readme).
Sine, FM, String, Particle and the DJ filter by MIDI are tested on a computer, not yet on the device.

## Installing

1. Download `LXR_undboris_V0.5.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `1.5 undboris 0.5`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
