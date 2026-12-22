#!/bin/sh
# Check the shader constant rewrite without a GPU: test_fsconst.sh PATCHED_CHECKOUT
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "${1:?provide a Tanuki3DS-rgds checkout with rgds-fsconst.patch}/src" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
# shellcheck disable=SC2086
${CC:-clang} -std=gnu2x -O1 -fsanitize=address,undefined -D_GNU_SOURCE -Wno-deprecated-declarations -I"$src" ${CFLAGS:-} \
    "$here/test_fsconst.c" "$src/video/shadergen_fs.c" -lm -o "$work/check"
"$work/check"
