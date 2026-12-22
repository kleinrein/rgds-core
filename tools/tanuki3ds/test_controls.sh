#!/bin/sh
# Exercise the patched evdev reader with synthetic handheld inputs on a host.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "${1:?provide a clean Tanuki3DS-rgds checkout}/src" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir src
cp "$src/main.c" "$src/rgds_bridge.c" "$src/rgds_bridge.h" src/
patch -p1 < "$here/rgds-controls.patch"
sed -n '/^static bool spike_touch(/,/^}/p' src/main.c > touch.h
${CC:-clang} -std=gnu2x -O2 ${CFLAGS:-} -I. -Isrc "$here/test_controls.c" -lm -o check
./check
