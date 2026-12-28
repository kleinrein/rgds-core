#!/bin/sh
# Which registers a VFP short vector works on, from the engine's own code in the patch.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
# the hunk with its unchanged lines, up to the function that does a single operation
awk '/^diff --git / { on = index($0, " b/src/arm/vfp.c") } /^@@/ { body = on; next }
    body && /^.static void exec_vfp_scalar.*{$/ { exit }
    body && /^[+ ]/ && !/#include/ { print substr($0, 2) }' "$here/rgds-vectors.patch" > vectors.inc
${CC:-clang} -std=gnu2x -Wall -Wextra -O1 -g ${CFLAGS:-} -I. "$here/test_vectors.c" -o check
./check
