#!/bin/sh
# test_film.sh TREE: TREE is the patched source after build-tanuki.sh compiled it (needs its objects)
set -e
T=${1:?source tree}; H=$(cd "$(dirname "$0")" && pwd); W=$(mktemp -d); trap 'rm -r "$W"' EXIT
B=$T/build/release; S=${SDL3:-$HOME/3ds-spike/sdl3}
objcopy --redefine-sym main=tanuki_main "$(find "$B" -name main.c.o)" "$W/main.o"
clang-19 -std=gnu23 -O2 -g -fno-pie -no-pie -D_GNU_SOURCE -DFASTMEM -DJIT_FASTMEM -DNOCAPSTONE -isystem "$S/include" -I"$T/src" \
  "$H/test_film.c" "$W/main.o" $(find "$B" -name '*.o' ! -name main.c.o) -L"$S/lib" -L/usr/lib/aarch64-linux-gnu -lSDL3 -lcrypto -lfdk-aac -l:libzstd.a -l:libstdc++.a -lm -o "$W/test"
cd "$W"; export LD_LIBRARY_PATH=$S/lib
./test > on.txt & RGDS_INTERPRET=1 RGDS_NO_SPIN=1 RGDS_NO_DEADFLAGS=1 ./test > ref.txt & RGDS_NO_SPIN=1 RGDS_NO_FLAGS=1 RGDS_NO_DEADFLAGS=1 ./test > off.txt; wait
grep ^program on.txt | cmp - ref.txt && echo "the interpreter agrees on all $(wc -l < ref.txt) programs"
grep -v "^loop\|^program" on.txt; cmp on.txt off.txt && echo "same with and without the shortcuts: $(grep -c ^loop on.txt) wait loops, $(grep -c ^program on.txt) random programs ($(grep ^program on.txt | cut -d: -f2 | sort -u | wc -l) different ends)"
