#!/bin/sh
# Builds the loader for arm64 Linux, natively or with a cross compiler:
#   tools/android_loader/build.sh OUT NDK_INCLUDES
#   CC=.../aarch64-buildroot-linux-gnu-gcc SDL2_CFLAGS=... tools/android_loader/build.sh OUT NDK_INCLUDES
# NDK_INCLUDES holds jni.h and SLES/ from the Android NDK (test.sh copies them out).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=$1
includes=$2
mkdir -p "$out"
# The NDK's sound headers mark functions with attributes only clang knows
flags="-std=gnu11 -D_GNU_SOURCE -DSL_API= -DSL_API_DEPRECATED(level)= -O2 -g -Wall -Wextra
    -Wno-missing-field-initializers -fPIE -ftls-model=local-exec -idirafter $includes
    ${SDL2_CFLAGS:-$(sdl2-config --cflags)}"
objects=
jobs=
for file in "$here"/*.c; do
    object=$out/$(basename "$file" .c).o
    objects="$objects $object"
    ${CC:-gcc} $flags -c "$file" -o "$object" & jobs="$jobs $!"
done
for job in $jobs; do
    wait "$job"
done
# bionic_slots must be the program's only TLS variable, first after glibc's own 16 bytes
${CC:-gcc} -pie -rdynamic $objects -o "$out/android-loader" -Wl,--no-as-needed -lSDL2 -lGLESv2 -lz -lm -ldl -lpthread
