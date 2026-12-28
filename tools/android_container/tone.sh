#!/bin/sh
# tone.sh OUT: tone.c for the container, on the Mac with zig
set -e
cd "$(dirname "$0")"
T=$(mktemp -d)
trap 'rm -r "$T"' EXIT
CC="zig cc -target aarch64-linux-musl -nostdlib -Os"
for f in printf atoi __libc_init clock_gettime; do echo "void $f(void) {}"; done > "$T/c.c"
echo 'void dlopen(void) {} void dlsym(void) {}' > "$T/dl.c"
$CC -w -fno-builtin -shared -Wl,-soname,libc.so "$T/c.c" -o "$T/libc.so"
$CC -shared -Wl,-soname,libdl.so "$T/dl.c" -o "$T/libdl.so"
$CC -fPIE -pie -Wl,-z,norelro -Wl,-z,stack-size=0 -fno-builtin -fno-stack-protector -fno-sanitize=all -Wl,--dynamic-linker=/system/bin/linker64 \
    tone.c "$T/libc.so" "$T/libdl.so" -o "$1"
