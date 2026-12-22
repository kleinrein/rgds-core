#!/bin/sh
# Compare the ARM64 patch with the unmodified fork on the same input.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "${1:?provide a clean Tanuki3DS-rgds checkout}/src" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir -p src/video
cp "$src/video/etc1.c" src/video/
patch -p1 < "$here/rgds-etc1a4.patch"
cc=${CC:-clang}
set -- -std=gnu2x -O3 -I"$src" -I"$src/video" ${CFLAGS:-}
"$cc" "$@" -Detc1a4_decompress_texture=reference \
    -Detc1_decompress_block=ref_block -Detc1_decompress_texture=ref_texture \
    -Detc1table=ref_table -Dflip_vertical=ref_flip \
    -Detc1_block_flip_y=ref_flip_y -Detc1_block_is_plain=ref_plain \
    -Detc1_to_gpu=ref_gpu -c "$src/video/etc1.c" -o ref.o
"$cc" "$@" src/video/etc1.c "$here/test_etc1a4.c" ref.o -o check
./check
