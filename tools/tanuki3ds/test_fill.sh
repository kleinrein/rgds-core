#!/bin/sh
# Holes in the taller 3D view, from the engine's own file in the patch.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
for name in rgds_fill.h; do
    awk -v name="$name" '/^diff --git / { on = index($0, " b/src/" name) } on && /^\+/ && !/^\+\+\+ / { print substr($0, 2) }' \
        "$here/rgds-fill.patch" > "$name"
done
${CC:-clang} -std=gnu2x -Wall -Wextra -O1 -g ${CFLAGS:-} -I. "$here/test_fill.c" -lm -o check
./check
