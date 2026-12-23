#!/bin/sh
# The cheat reader, code machine and files, without the engine or a game. test_cheats.sh [cheats.db]
# also reads every title of a database and runs every code of it in the fixture's memory.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
db=${1:+$(cd "$(dirname "$1")" && pwd)/$(basename "$1")}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir -p arm/jit kernel
touch common.h emulator.h rgds_ext.h arm/jit/jit.h kernel/content.h kernel/svc_types.h
for f in rgds_cheats.c rgds_cheats.h; do
    awk -v f="+++ b/src/$f" '$0 == f { on=1; next } /^diff / { on=0 } on && /^\+/ { print substr($0,2) }' \
        "$here/rgds-cheats.patch" > "$f"
done
if [ "$(uname)" = Darwin ]; then
    zstd=${ZSTD_PREFIX:-$(brew --prefix zstd)}
    export CPATH="$zstd/include${CPATH:+:$CPATH}" LIBRARY_PATH="$zstd/lib${LIBRARY_PATH:+:$LIBRARY_PATH}"
fi
${CC:-clang} -std=gnu2x -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
    -Wno-missing-field-initializers -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I. ${CFLAGS:-} "$here/test_cheats.c" -lzstd -o check
ASAN_OPTIONS=detect_leaks=0 ./check "$work" $db
