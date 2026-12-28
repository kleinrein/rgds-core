#!/bin/sh
# hal.sh: src/android/hal.c into runtime/android_files/audio.primary.redroid.so. On the Mac, with zig: Android's sound
# service is 32-bit and Buildroot's compiler is not, so the built file is kept beside the scripts.
set -e
cd "$(dirname "$0")/../.."
T=$(mktemp -d)
trap 'rm -r "$T"' EXIT
CC="zig cc -target arm-linux-musleabi -mcpu=cortex_a7 -nostdlib -shared -Os"
# Stand-ins that only name what Android's own libraries have
for f in socket connect close usleep setsockopt clock_gettime send recv pthread_mutex_lock pthread_mutex_unlock; do
    echo "void $f(void) {}"
done > "$T/c.c"
echo 'void dlopen(void) {} void dlsym(void) {}' > "$T/dl.c"
$CC -Wl,-soname,libc.so "$T/c.c" -o "$T/libc.so"
$CC -Wl,-soname,libdl.so "$T/dl.c" -o "$T/libdl.so"
$CC -fPIC -fvisibility=hidden -Wall -Wextra -fno-stack-protector -fno-unwind-tables \
    -fno-asynchronous-unwind-tables -fno-exceptions -fno-sanitize=all -Wno-incompatible-library-redeclaration \
    -Wl,-soname,audio.primary.redroid.so -s src/android/hal.c "$T/libc.so" "$T/libdl.so" \
    -o runtime/android_files/audio.primary.redroid.so
ls -l runtime/android_files/audio.primary.redroid.so
