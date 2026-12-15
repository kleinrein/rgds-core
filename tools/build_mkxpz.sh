#!/usr/bin/env bash
# Build the experimental Libretro core on Linux against the RG DS OS Buildroot SDK.
set -euo pipefail

if (( $# != 4 )); then
    echo "Usage: $0 MKXPZ_SOURCE BUILDROOT_HOST_DIR WASI_SDK WASM_OPT" >&2
    exit 2
fi

source_dir=$(realpath "$1")
sdk=$(realpath "$2")
wasi=$(realpath "$3")
wasm_opt=$(realpath "$4")
jobs=${JOBS:-$(nproc)}
toolchain="$sdk/bin/aarch64-buildroot-linux-gnu"
build_dir="$source_dir/build-rgds"

if [[ -z ${MKXPZ_STAGE1:-} ]]; then
    cd "$source_dir/libretro"
    make -j "$jobs" WASI_SDK="$wasi" WASM_OPT="$wasm_opt"
fi

cd "$source_dir"
cat > rgds-cross.ini <<EOF
[binaries]
c = '${toolchain}-gcc'
cpp = '${toolchain}-g++'
ar = '${toolchain}-ar'
strip = '${toolchain}-strip'
cmake = 'cmake'

[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'cortex-a55'
endian = 'little'
EOF

if [[ ! -f "$build_dir/build.ninja" ]]; then
    meson setup "$build_dir" --cross-file rgds-cross.ini --buildtype release \
        -Dlibretro=true -Dgfx_backend=gles -Dlibretro_save_states=false \
        "-Dlibretro_stage1_path=${MKXPZ_STAGE1:-libretro/build/libretro-stage1}" \
        -Dopenssl=disabled -Dextra_shaders=disabled
fi
meson compile -C "$build_dir" -j "$jobs"
"${toolchain}-strip" --strip-unneeded -o "$source_dir/mkxp-z_libretro.so" "$build_dir/mkxp-z_libretro.so"
