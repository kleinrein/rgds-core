#!/bin/sh
# Test the producer without a GPU or a running worker, using a clean fork.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "${1:?provide an unpatched Tanuki3DS-rgds checkout}/src" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir -p src/video src/services
cp "$src/video/gpu.c" "$src/video/gpu.h" src/video/
cp "$src/services/gsp.c" src/services/
patch -p1 < "$here/rgds-mono.patch"

# Compile the actual message types and producer against a stationary ring.
sed -n '/^#define GW_MSGS /,/^} GWMsg;/p' src/video/gpu.c > messages.h
sed -n '/^\/\/ The handheld shows/,/^bool gpu_worker_is_this_thread/{
    /^bool gpu_worker_is_this_thread/!p
}' src/video/gpu.c > producer.h
sed '/^#include "common.h"/d' "$src/video/gpuregs.h" > registers.h
sed -n '/^#define CONVERTFLOAT/,/^}/p' src/video/gpu.h >> registers.h
sed -n '/^static bool stacked_right(/,/^}/p' src/video/gpu.c >> registers.h
sed -n '/^static inline void gw_front_write(/,/^}/p' src/video/gpu.c > front.h
${CC:-clang} -std=gnu2x -O2 ${CFLAGS:-} -I. "$here/test_mono.c" -o check
./check
