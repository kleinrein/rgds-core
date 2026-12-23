#!/bin/sh
# Every control message of the 3DS engine and its answer, from the bridge code as the patches leave it.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir src
section() {
    awk '/^diff --git / { on = index($0, " b/src/rgds_bridge.c") } on' "$here/$1"
}
# rgds-bridge.patch holds these functions whole, which is enough to apply the later patch to
section rgds-bridge.patch | awk '/^[+ ]/ && !/^\+\+\+ / { print substr($0, 2) }' > src/rgds_bridge.c
section rgds-autoscale.patch > later.patch
patch -s -p1 < later.patch
awk '/^static struct \{/ { on = 1 } on; /^\} g;/ { exit }' src/rgds_bridge.c > state.h
awk '/^static bool in_session/ { on = 1 } /^static void write_capture/ { exit } on' src/rgds_bridge.c > bridge.h
${CC:-clang} -std=gnu2x -Wall -Wno-format-truncation -Wno-unknown-warning-option -O1 -g ${CFLAGS:-} -I. \
    "$here/test_bridge.c" -lpthread -o check
./check
