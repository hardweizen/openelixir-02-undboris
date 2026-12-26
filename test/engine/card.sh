#!/bin/bash
# Host test of the SD card as a USB drive: the real usb_card.c, usb_descriptors.c and TinyUSB with a simulated USB
# peripheral, computer and card.
#
#   test/engine/card.sh
#
# Exit status 0 = ok. Work files go to build/engine-test/card.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
OUT="$ROOT/build/engine-test/card"
TUSB="$ROOT/Middlewares/Third_Party/TinyUSB/src"
mkdir -p "$OUT"
gcc -O1 -g -fsanitize=address,undefined -fno-sanitize=alignment -w -DSTM32F765xx -DUSE_HAL_DRIVER -DFIRMWARE_NAME=\"OE\" -include "$HERE/shim/host_cmsis.h" \
	-I"$HERE/shim" -I"$ROOT/Core/Inc" -I"$ROOT/Drivers/CMSIS/Include" -I"$ROOT/Drivers/CMSIS/Device/ST/STM32F7xx/Include" -I"$ROOT/Drivers/STM32F7xx_HAL_Driver/Inc" \
	-I"$ROOT/FATFS/App" -I"$ROOT/FATFS/Target" -I"$ROOT/Middlewares/Third_Party/FatFs/src" -I"$TUSB" \
	"$HERE/card/main.c" "$ROOT/Core/Src/Soundengine/USB/usb_card.c" "$ROOT/Core/Src/Soundengine/USB/usb_descriptors.c" \
	"$TUSB/tusb.c" "$TUSB/common/tusb_fifo.c" "$TUSB/device/usbd.c" "$TUSB/class/audio/audio_device.c" "$TUSB/class/midi/midi_device.c" \
	-o "$OUT/cardtest"
"$OUT/cardtest"
