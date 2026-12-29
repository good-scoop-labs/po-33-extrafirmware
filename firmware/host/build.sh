#!/bin/sh
# Builds host.so for test_backup.py, in a folder of its own so that hw.h here is the one that's found
set -e
here="$(cd "$(dirname "$0")" && pwd)"; to="${1:-/tmp/po33host}"; mkdir -p "$to/host" "$to/screen"
cp "$here"/../*.h "$here"/../store.c "$here"/../backup.c "$to"; cp "$here/hw.h" "$to/hw.h"; cp "$here/host.c" "$here/hw.h" "$to/host"
gcc -O2 -g -std=gnu11 -fno-builtin -Wall -Wextra -Wno-unused-function -shared -fPIC -o "$to/host.so" "$to/store.c" "$to/backup.c" "$to/host/host.c"
echo "$to/host.so"
