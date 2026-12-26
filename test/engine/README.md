# Engine render test (host)

Compiles the audio engine (`Core/Src/Soundengine/...`) for the PC and renders 32 kits
(the init kit and 31 random kits within the UI's value ranges) with dense random triggers
on all 7 tracks and parameter changes while voices sound. Every sample of both DACs is
written to a file, so two source trees can be compared bit for bit. Used to prove that
engine refactorings don't change the sound.

```sh
test/engine/compare.sh            # working tree vs. HEAD
test/engine/compare.sh v0.1       # working tree vs. a tag/commit
```

`render --no-limiter <file>` renders with the stock mix (config "lim" off); compared with a tree
from before the 32-bit mix bus (bf9efc7 plus the ping-pong delay fix) it is bit-identical.
`render --octave-tables <file>` renders with wavetable rows by octave (config "wtf" on). Both options
can be combined.

`render --engines` (built by `build.sh`, e.g. `build/engine-test/out-work/render --engines`)
checks engine switching instead: every slot gets every engine (switched like a received
NRPN 98, including the UI side in `Preset/KitEngines.c`). Each track must sound, no voice
state may become NaN, track 7 must use decay B, track 6 must cut track 7, and each of the
slot's 7 engine specific parameters must change the sound of the engine it runs (except
the roles that engine doesn't have). The voice level checks render a copy of the voice,
so they don't depend on the mixer, FX or the other voices. It also checks the string, particle,
sine, fm and VA voices (no click at a new hit, rest when silent, shared diffuser, extreme settings, VA's spectrum, glide
and filter envelope), kits with the
removed engine trx-bd, MIDI tracks (notes, gate time, CCs and the USB input in every slot), the kit's scale
(every scale and root, every engine) and the DJ filter's CC and NRPNs.

`render --master-fx` checks the reverb (decay time, stability, tail after send 0), the master
compressor (gain reduction, voice 1 and the gain for the USB input), the FX sends of every voice (level, both effects apart,
ducking behind them, NRPNs, conversion of older kits), USB audio (the channels of the voices, the main output with 2 channels, the two returns, their reverb send,
with a stub in place of the USB stack) and their bytes in the kit block.

`render --perf-fx` checks the performance effects: the filter sweeps, "short" with every engine and the MIDI notes, and "dub" over every
effect of a kit (level, bass, clicks, settings of the kit unchanged).

`--fx-wet` before the output file sets the effect's old dry/wet to 100 %: to compare with trees before the sends (0.7).

How it works:
- The engine is driven only through entry points that stay stable across refactorings:
  `soundengine_init()`, `frontParser_parseUartData()` (the UI's byte stream: parameters,
  LFO and velocity targets), `voiceControl_noteOn()` and `mixer_calcNextSampleBlock()`.
- Strict IEEE floating point (no `-ffast-math`), so code that keeps the arithmetic gives
  identical bits. On the target, `-ffast-math` may round differently; listen there.
- `shim/host_cmsis.h` replaces the ARM intrinsics (`__QADD16`, `__SSAT`, ...) with C
  versions; peripheral register ranges are mapped as plain memory (`mmap`).
- `stubs.c`: no-op stand-ins for the sequencer, UI, UART, USB and codec. If the link fails
  with new undefined references outside the engine, add stubs there.
- Value ranges are extracted from `menu.c` at build time (`gen_ranges.py`).
- The harness keeps `activeParameters` (the UI's copy of the kit) up to date, because the
  engine reads it back when it resets modulation targets.
- After every kit the constant tables in DTCM (transient samples, sine table) must be
  unchanged; otherwise `render` stops with exit status 3. An out-of-bounds write into them
  changes the sound depending on the memory layout. (This found the ping-pong delay bug.)
- `mutate.sh`: checks that a tiny change in each voice engine is detected.
- `stats.py`: level statistics per kit of a render file.

Linux only (uses `mmap` with fixed addresses). Needs gcc and Python 3.

## Samples from the card

`test/engine/stream.sh` checks the engine stream with the real FatFs, disk driver and `SampleStream.c` on a card image in memory, which answers
after a simulated time. Every frame of mono, stereo, 16 and 24 bit files, short, fragmented and looped ones is compared with the file; then come
pauses and failures of the card, saving meanwhile, stopping, `run` and `new`, random hits, tuning up to two octaves and a card that is pulled out.

Parts of a file (start and length) are checked frame by frame, also while the start moves in a loop. The folders and their list in the menu (`streamBrowser.c`) are gone through as well.

AIFF files in all variants are compared in the same way.

It then loads files into a simulated flash with `SampleMemory.c` for the engine wavetable (`stream/wavetable.c`) and checks every frame, the aliasing and moving windows, ready-made wavetables, how it
stops, and a card or flash that fails while loading.

## The card as a USB drive

`test/engine/card.sh` runs the mass storage driver (`usb_card.c`) with TinyUSB against a simulated USB peripheral, computer and card: enumeration, what a computer asks first, random reads and
writes compared with the card, bad sectors, unknown and broken commands, resets, ejecting and a card that is pulled out. It doesn't show how fast real hardware is, or the peculiarities of a system.

## Modal engine prototype

`test/engine/modal.sh [dir]` builds the resonator of the Modal engine
(`Core/Src/Soundengine/DSPAudio/ModalResonator.c`) with `modal/modal_render.c` and renders parameter
sweeps as WAV files (default `build/modal-test`): structure, damping, brightness, position, hardness,
noise burst, sustained exciter, partials and a pitch run. It prints the struct size, the level of
each hit before the soft limit and the number of modes computed.
