#!/bin/sh
# Exercise the production IPC handlers without SDL, game images or a radio.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
awk '/^\+\+\+ b\/src\/services\/nwm.c$/ { on=1; next }
     /^--- / { on=0 }
     on && /^[+ ]/ { print substr($0,2) }' "$here/rgds-wireless.patch" > nwm.c
mkdir kernel
touch nwm.h 3ds.h kernel/karena.h
if [ "$(uname)" = Darwin ]; then
    ssl=${OPENSSL_PREFIX:-$(brew --prefix openssl@3)}
    export CPATH="$ssl/include${CPATH:+:$CPATH}" LIBRARY_PATH="$ssl/lib${LIBRARY_PATH:+:$LIBRARY_PATH}"
fi
${CC:-clang} -std=gnu2x -Wall -Wextra -Wno-unused-parameter -O1 -I. \
    ${CFLAGS:-} "$here/test_wireless.c" -lcrypto -o check
./check
