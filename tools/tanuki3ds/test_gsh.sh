#!/bin/sh
# Compare compiled geometry shaders with the interpreter. Needs an ARM64 host.
# test_gsh.sh PATCHED_CHECKOUT [PROGRAMS]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "${1:?provide a Tanuki3DS-rgds checkout with rgds-gsh.patch}/src" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
# shellcheck disable=SC2086
${CC:-clang} -std=gnu2x -O3 -D_GNU_SOURCE -I"$src" ${CFLAGS:-} "$here/test_gsh.c" \
    "$src/video/shader.c" "$src/video/shaderjit/gshjit.c" \
    "$src/ras/ras.c" "$src/ras/ras_a64.c" -lm -o "$work/check"
"$work/check" ${2:-} | grep -v 'is interpreted'
