#!/bin/sh
# Builds the probe with the NDK on this computer, then builds the loader and runs the apps in the arm64 Linux VM:
#   tools/android_loader/test.sh [APK...]
# The VM must already be running; this never starts it. Results go to build/android-loader.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out=$root/build/android-loader
ndk=${ANDROID_NDK:-$(ls -d "$HOME"/Library/Android/sdk/ndk/28.* | tail -1)}
tools=$(ls -d "$ndk"/toolchains/llvm/prebuilt/*/ | head -1)
include=$tools/sysroot/usr/include
export LIMA_HOME="$root/.cache/linux-builder/state"
vm() { "$root/.cache/linux-builder/lima/bin/limactl" shell --workdir "$out" "${VM:-rgds-image}" "$@"; }

mkdir -p "$out/include/SLES"
cp "$include/jni.h" "$out/include/"
cp "$include"/SLES/*.h "$out/include/SLES/"
for kind in plain packed; do # packed: Android's own relocation formats, which newer games use
    flags=
    [ $kind = plain ] || flags="-Wl,--pack-dyn-relocs=android+relr,--use-android-relr-tags"
    work=$out/probe-$kind
    mkdir -p "$work/lib/arm64-v8a" "$work/assets"
    "$tools/bin/aarch64-linux-android24-clang++" -std=c++17 -O2 -Wall -fPIC -shared -fstack-protector-all $flags \
        "$here/probe.cpp" -o "$work/lib/arm64-v8a/libprobe.so" -landroid -llog
    cp "$tools/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$work/lib/arm64-v8a/"
    printf hello > "$work/assets/hello.txt"
    (cd "$work" && rm -f ../probe-$kind.apk && zip -qr ../probe-$kind.apk lib assets)
done
vm sh "$here/build.sh" "$out" "$out/include"
run_probe() {
    vm env SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 30 ./android-loader "probe-$1.apk" \
        > "$out/probe-$1.log" 2>&1 || { cat "$out/probe-$1.log"; return 1; }
    echo "probe ($1): $(grep -c 'ok  ' "$out/probe-$1.log") checks passed"
}
run_app() {
    name=$(basename "$1" .apk)
    cp "$1" "$out/$name.apk"
    mkdir -p "$out/data-$name"
    vm env SDL_AUDIODRIVER=disk SDL_DISKAUDIOFILE="$name.pcm" timeout 60 xvfb-run -a -s '-screen 0 2048x768x24' \
        ./android-loader "$name.apk" --data "data-$name" --frames "${FRAMES:-600}" \
        --shot "${SHOT:-500}:$name.bmp" ${ARGS:-} > "$out/$name.log" 2>&1 || { tail -20 "$out/$name.log"; return 1; }
    echo "$name: $(grep -E 'frames in|sound:|memory:' "$out/$name.log" | tr '\n' ';')"
}
# all at once: none depends on another
run_probe plain & jobs=$!
run_probe packed & jobs="$jobs $!"
for apk; do
    run_app "$apk" & jobs="$jobs $!"
done
failed=0
for job in $jobs; do
    wait "$job" || failed=1
done
exit $failed
