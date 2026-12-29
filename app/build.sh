#!/bin/sh
# Builds screen_app.html, one file that needs nothing else. The firmware's in it too, so build that first. Needs Python (pip install ziglang).
set -e
cd "$(dirname "$0")"
python3 -m ziglang cc -target wasm32-freestanding -O2 -std=gnu11 -ffreestanding -fno-builtin -fno-sanitize=undefined -Wall -Wextra \
  -nostdlib -Wl,--no-entry -Wl,--strip-all -o view.wasm wasm.c ../screen/view.c ../screen/draw.c
python3 -c "
import base64
image = open('../firmware/sampler.bin', 'rb').read(); version = image[0x120:0x148].split(b'\0')[0].decode(); of = lambda b: base64.b64encode(b).decode()
open('screen_app.html', 'w').write(open('page.html').read().replace('@CHIP@', open('chip.js').read()).replace('@MANAGE@', open('manage.js').read()).replace('@EDITS@', open('edits.js').read()).replace('@PARCEL@', open('parcel.js').read()).replace('@VERSION@', version).replace('@WASM@', of(open('view.wasm', 'rb').read())).replace('@IMAGE@', of(image)))"
rm view.wasm
ls -l screen_app.html
