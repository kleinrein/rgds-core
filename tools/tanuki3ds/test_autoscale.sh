#!/bin/sh
# Automatic 3D resolution in scripted sessions, from the engine's own file in the patch.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
for name in rgds_autoscale.c rgds_autoscale.h; do
    awk -v name="$name" '/^diff --git / { on = index($0, " b/src/" name) } on && /^\+/ && !/^\+\+\+ / { print substr($0, 2) }' \
        "$here/rgds-autoscale.patch" > "$name"
done
cat > common.h <<'END'
#include <stdint.h>
typedef uint64_t u64;
#define countof(a) (int) (sizeof a / sizeof *a)
END
${CC:-clang} -std=gnu2x -Wall -Wextra -O1 -g ${CFLAGS:-} -I. "$here/test_autoscale.c" rgds_autoscale.c -lm -o check
./check
