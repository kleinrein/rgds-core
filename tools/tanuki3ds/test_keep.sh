#!/bin/sh
# The save point that takes its place before the card has it all, from the engine's own file in the patch.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
awk '/^diff --git / { on = index($0, " b/src/rgds_keep.h") } on && /^\+/ && !/^\+\+\+ / { print substr($0, 2) }' \
    "$here/rgds-keep.patch" > rgds_keep.h
if [ "$(uname)" = Darwin ]; then
    zstd=${ZSTD_PREFIX:-$(brew --prefix zstd)}
    export CPATH="$zstd/include${CPATH:+:$CPATH}" LIBRARY_PATH="$zstd/lib${LIBRARY_PATH:+:$LIBRARY_PATH}"
fi
${CC:-clang} -std=gnu2x -D_GNU_SOURCE -Wall -Wextra -O1 -g ${CFLAGS:-} -I. "$here/test_keep.c" -lzstd -o check
./check
