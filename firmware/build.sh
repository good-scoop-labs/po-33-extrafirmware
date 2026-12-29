#!/bin/sh
# Builds sampler.bin. Needs Python (pip install ziglang==0.17.1). The chip's register headers are in ../vendor
set -e
cd "$(dirname "$0")"
: "${VENDOR:=../vendor}"
zig="python3 -m ziglang"
$zig cc -target thumb-freestanding-eabi -mcpu=cortex_m3 -O2 -g -std=gnu11 -ffreestanding -fno-builtin \
  -fno-sanitize=undefined -fno-stack-protector -Wall -Wextra -Wno-builtin-macro-redefined -Wno-date-time \
  -isystem "$VENDOR/cmsis" -isystem "$VENDOR/silabs" -I. \
  -nostdlib -Wl,-T,link.ld -Wl,-e,reset_handler -Wl,--build-id=none -o sampler.elf main.c hw.c store.c voice.c sequencer.c show.c recorder.c sync.c backup.c tempo.c lcd.c glass.c sleep.c desk.c parcel.c
$zig objcopy -O binary sampler.elf sampler.bin
ls -l sampler.bin
