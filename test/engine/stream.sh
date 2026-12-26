#!/bin/bash
# Host test of the engines "stream" and "wavetable": the real SampleStream.c, SampleMemory.c, FatFs and disk driver on
# a card image in memory, with simulated waiting times of the card.
#
#   test/engine/stream.sh
#
# Exit status 0 = ok. Work files go to build/engine-test/stream.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT="$ROOT/build/engine-test/stream"
bash "$HERE/build.sh" "$ROOT" "$OUT"
FF="$ROOT/Middlewares/Third_Party/FatFs/src"
CFLAGS="-O1 -g -fsanitize=undefined -fno-sanitize=alignment -fno-strict-aliasing -fcommon -w -DSTM32F765xx -DUSE_HAL_DRIVER -DFIRMWARE_NAME=\"OE\" -D__fp16=_Float16 -include $HERE/shim/host_cmsis.h"
INC="-I$HERE/shim -I$ROOT/Core/Inc -I$ROOT/Drivers/CMSIS/Include -I$ROOT/Drivers/CMSIS/Device/ST/STM32F7xx/Include -I$ROOT/Drivers/STM32F7xx_HAL_Driver/Inc -I$ROOT/Middlewares/JS/STM32_USB_Device_Library/Core/Inc -I$ROOT/Middlewares/JS/STM32_USB_Device_Library/Class/CDC/Inc -I$ROOT/USB_DEVICE_MIDI/Target -I$ROOT/USB_DEVICE_MIDI/App -I$ROOT/FATFS/App -I$ROOT/FATFS/Target -I$FF"
mkdir -p "$OUT/stream"
for f in "$ROOT/Core/Src/Soundengine/SampleStream.c" "$ROOT/Core/Src/menu/streamBrowser.c" "$ROOT/Core/Src/Soundengine/SampleMemory.c" "$ROOT/Core/Src/Soundengine/WavFile.c" "$ROOT/Core/Src/Soundengine/DSPAudio/WavetableSource.c" "$ROOT/Core/Src/Soundengine/DSPAudio/SampleSource.c" "$FF/ff.c" "$FF/diskio.c" "$FF/ff_gen_drv.c" \
		"$ROOT/FATFS/App/fatfs.c" "$ROOT/FATFS/Target/sd_diskio.c" "$HERE/stream/main.c" "$HERE/stream/wavetable.c"; do
	gcc -c $CFLAGS $INC -include "$HERE/stream/shim.h" "$f" -o "$OUT/stream/$(basename "$f" .c).o"
done
# (the harness' stream without a card gives way to the real one)
objcopy --weaken-symbol=sampleStream --weaken-symbol=sampleStream_ring --weaken-symbol=sampleStream_stats --weaken-symbol=HAL_GetTick --weaken-symbol=sampleMemory_get --weaken-symbol=sampleMemory_numLoaded --weaken-symbol=sampleStream_pass --weaken-symbol=sampleStream_sector \
		"$OUT/obj/harness_stubs.o" "$OUT/stream/stubs.o"
gcc -fsanitize=undefined -o "$OUT/streamtest" "$OUT"/stream/*.o $(ls "$OUT"/obj/*.o | grep -v "harness_main\|harness_stubs\|/SampleSource\|/WavetableSource") -lm
"$OUT/streamtest"
