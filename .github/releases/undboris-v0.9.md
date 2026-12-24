Custom firmware for the Erica Synths LXR-02 drum machine, based on
[OpenElixir-02](https://github.com/tunefish777/openelixir-02) 1.5. Not official Erica Synths firmware;
you install it at your own risk.

## New in 0.9

- **MIDI tracks:** the new engine `midi` turns a voice into a sequencer track for a VST or an external synth. It sends its notes with
  scale, transposition and gate time, and its knobs as MIDI CCs, on the voice's MIDI channel.
- **USB audio as input of a MIDI track:** the sound of the VST comes back into the track, with volume, pan, sample rate, drive, output, both
  FX sends and ducking.
- **USB audio with 4 channels in and out:** 1+2 send the finished mix to the computer and bring its audio back, 3+4 are an effect
  loop: with the new effect `usb`, the voices' FX sends go through the plug-ins of the computer. The settings `u12` and `u34` in the
  config menu show where the channels go. The computer sees a new audio device: select it again in your DAW.
- **Output `off`:** a voice is heard only through its sends. It replaces the outputs `U1`, `U2` and `U12`; kits with them
  play on output 1.
- Fixed: muting a track now ends its sustained MIDI note; before, this depended on the MIDI channel.

## What it adds to OpenElixir-02

- **USB audio (experimental):** 4 channels in both directions plus MIDI: the mix for recording, audio of the computer, and an
  effect loop.
- **FX sends:** two per voice, one to the effect and one to the reverb.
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

1. Download `LXR_undboris_V0.9.img` below.
2. Copy it to the top folder of the SD card and delete any other `LXR*.img` files there.
3. Switch the LXR-02 off, insert the card, hold the encoder button and switch it on. Keep holding until
   "LXR Updater" appears.
4. Wait for "Update OK!". The start-up screen then shows `1.5 undboris 0.9`.

To go back, install the official firmware from Erica Synths the same way. The `.hex` and `.elf` files are only for
debugging.
