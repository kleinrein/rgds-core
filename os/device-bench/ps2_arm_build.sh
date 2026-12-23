#!/usr/bin/env bash
# Linux ARM64 diagnostic build, intended for a fresh directory on tmpfs.
# Usage: bash ps2_arm_build.sh /dev/shm/armsx2 control|guard|dispatch|both|poll|livein|phase|lag|profile|pgogen|pgo
# pgogen records which code runs (an instrumented core: LLVM_PROFILE_FILE names its file); pgo is the fast build made
# from WORKDIR/ps2.profdata (llvm-profdata-19 merge). Both are for the Cortex-A55 only, with guard and dispatch.
set -euo pipefail
test "$#" = 2 || { echo "usage: $0 WORKDIR control|guard|dispatch|both|poll|livein|phase|lag|profile|pgogen|pgo" >&2; exit 2; }
case "$2" in
    control|guard|dispatch|both|poll|livein|phase|lag|profile|pgogen|pgo) variant=$2 ;;
    *) echo "unknown variant $2" >&2; exit 2 ;;
esac
test "$(uname -sm)" = "Linux aarch64" || { echo "Linux ARM64 builder required" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
revision=30f990c113a763b4582468be832161604edb57e8
mkdir -p "$1"
cd "$1"
w=$PWD
export TMPDIR=$w
if [[ ! -f .rgds-source ]]; then
    # Avoid mixing a partial extraction or a user checkout with the experiment.
    mkdir src
    # A release's source archive has the same tree beside this script (tools/armsx2/stage_engine.py).
    { if [[ -s $here/upstream.tar.gz ]]; then cat "$here/upstream.tar.gz"; else
        curl -fsSL --retry 2 "https://codeload.github.com/ARMSX2/ARMSX2/tar.gz/$revision"
    fi; } |
        tar -xz --strip-components=1 --exclude="*/platforms" --exclude="*/pcsx2-qt" -C src
    for patchfile in "$here"/ps2_arm_{pbo,iop4,guard,dispatch}.patch; do
        patch --batch --fuzz=0 -d src -p1 < "$patchfile"
    done
    cat >> src/pcsx2/CMakeLists.txt <<'CMAKE'

if(RGDS_ARM_VARIANT MATCHES "^(guard|both|pgogen|pgo)$")
    set_property(SOURCE arm64/iFPU-arm64.cpp APPEND PROPERTY COMPILE_DEFINITIONS RGDS_EE_GUARD_SELECT=1)
endif()
if(RGDS_ARM_VARIANT MATCHES "^(dispatch|both|pgogen|pgo)$")
    set_property(SOURCE arm64/iR5900-arm64.cpp APPEND PROPERTY COMPILE_DEFINITIONS RGDS_EE_DIRECT_RAM=1)
endif()
CMAKE
    echo "$revision" > .rgds-source
fi
test "$(cat .rgds-source)" = "$revision"
if [[ ! -f .rgds-map ]]; then
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_map.patch"
    cat >> src/common/CMakeLists.txt <<'CMAKE'

if(RGDS_ARM_VARIANT STREQUAL "profile")
    set_property(SOURCE Perf.cpp APPEND PROPERTY COMPILE_DEFINITIONS ENABLE_PERF_MAP=1 RGDS_TIMED_MAP=1)
endif()
CMAKE
    touch .rgds-map
fi
if [[ ! -f .rgds-poll ]]; then
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_poll.patch"
    cat >> src/pcsx2/CMakeLists.txt <<'CMAKE'

if(RGDS_ARM_VARIANT STREQUAL "poll")
    set_property(SOURCE IopThread/IopThread.cpp APPEND PROPERTY COMPILE_DEFINITIONS RGDS_IOP_SHORT_POLL=1)
endif()
CMAKE
    touch .rgds-poll
fi
if [[ ! -f .rgds-livein ]]; then
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_livein.patch"
    cat >> src/pcsx2/CMakeLists.txt <<'CMAKE'

if(RGDS_ARM_VARIANT STREQUAL "livein")
    set_property(SOURCE arm64/iR5900-arm64.cpp APPEND PROPERTY COMPILE_DEFINITIONS RGDS_EE_LIVEIN=1)
endif()
CMAKE
    touch .rgds-livein
fi
if [[ ! -f .rgds-phase ]]; then
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_phase.patch"
    cat >> src/pcsx2/CMakeLists.txt <<'CMAKE'

if(RGDS_ARM_VARIANT STREQUAL "phase")
    set_property(SOURCE R5900.cpp APPEND PROPERTY COMPILE_DEFINITIONS RGDS_EVENT_PHASE=1)
endif()
CMAKE
    touch .rgds-phase
fi
if [[ ! -f .rgds-lag ]]; then
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_lag.patch"
    cat >> src/pcsx2/CMakeLists.txt <<'CMAKE'

if(RGDS_ARM_VARIANT STREQUAL "lag")
    set_property(SOURCE IopThread/IopThreadVm.cpp APPEND PROPERTY COMPILE_DEFINITIONS RGDS_LAG_TRIAL=1)
endif()
CMAKE
    touch .rgds-lag
fi
if [[ ! -f .rgds-handoff ]]; then
    # The GS thread may be two vsyncs ahead of the player instead of waiting for it at each one.
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_handoff.patch"
    touch .rgds-handoff
fi
if [[ ! -f .rgds-ramread ]]; then
    # The EE reads IOP RAM without stopping the IOP thread. RGDS_PS2_TIGHT and RGDS_PS2_RAM_SLACK set the distances.
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_ramread.patch"
    touch .rgds-ramread
fi
if [[ ! -f .rgds-events ]]; then
    # RGDS_PS2_EVENT_CYCLES: the longest the EE runs between event tests.
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_events.patch"
    # RGDS_PROF=PREFIX writes the map of generated code from the tuned build too.
    sed -i 's/RGDS_ARM_VARIANT STREQUAL "profile"/RGDS_ARM_VARIANT MATCHES "^(profile|pgo)$"/' src/common/CMakeLists.txt
    touch .rgds-events
fi
if [[ ! -f .rgds-ramwrite ]]; then
    # The EE writes IOP RAM without stopping the IOP thread too. RGDS_PS2_RAM_WRITES=0 stops it as before.
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_ramwrite.patch"
    touch .rgds-ramwrite
fi
if [[ ! -f .rgds-vu0miss ]]; then
    # Vice City's certain collision misses are answered without starting the VU0 program. RGDS_PS2_VU0_MISS=0 is as
    # before, =check runs both and counts disagreements.
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_vu0miss.patch"
    touch .rgds-vu0miss
fi
if [[ ! -f .rgds-preload ]]; then
    # Every program the game is known to draw with is built while it starts: at the first draw each one stops the game.
    patch --batch --fuzz=0 -d src -p1 < "$here/ps2_arm_preload.patch"
    touch .rgds-preload
fi
if [[ ! -f .rgds-pgo ]]; then
    # The recording is written when the player unloads the core: the player may leave without running exit handlers.
    python3 - src/pcsx2-libretro/Main.cpp <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
mark = "\tLibretroCore::s_frame_buffer.clear();\n\tLibretroCore::s_frame_buffer.shrink_to_fit();\n}\n"
assert text.count(mark) == 1
write = "#ifdef RGDS_PGOGEN\n\t__llvm_profile_write_file();\n#endif\n"
text = text.replace(mark, write + mark)
text = '#ifdef RGDS_PGOGEN\nextern "C" int __llvm_profile_write_file(void);\n#endif\n' + text
open(path, "w").write(text)
PY
    cat >> src/pcsx2/CMakeLists.txt <<'CMAKE'

if(RGDS_ARM_VARIANT STREQUAL "pgogen")
    # Generated code calls these two and keeps values in registers a recording call would overwrite.
    set_property(SOURCE VUops.cpp FPU.cpp APPEND PROPERTY COMPILE_OPTIONS "-fno-profile-generate")
endif()
CMAKE
    touch .rgds-pgo
fi
if [[ ! -f .rgds-iopstats ]]; then
    # RGDS_IOP_STATS=1 prints how long the EE waited for the IOP thread. The stock libretro core has no way to show it.
    python3 - src/pcsx2/PerformanceMetrics.cpp <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
mark = "\t// Rolling perf log (uses this window's frame count before it resets).\n"
assert text.count(mark) == 1
text = text.replace(mark, '\tstatic const bool s_iop_stats = std::getenv("RGDS_IOP_STATS") != nullptr;\n'
    '\tif (s_iop_stats)\n\t\tConsole.WriteLn(fmt::format("armwait frame {} {}", s_frame_number, IopThread::OsdStatsLine()));\n\tif (s_iop_stats)\n\t\tConsole.WriteLn(fmt::format("armgs frame {} draws {:.0f} calls {:.0f} passes {:.0f} copies {:.0f} uploads {:.0f} readbacks {:.0f} barriers {:.0f} blocking {:.0f}", s_frame_number,\n\t\t\tg_perfmon.Get(GSPerfMon::Draw), g_perfmon.Get(GSPerfMon::DrawCalls), g_perfmon.Get(GSPerfMon::RenderPasses), g_perfmon.Get(GSPerfMon::TextureCopies),\n\t\t\tg_perfmon.Get(GSPerfMon::TextureUploads), g_perfmon.Get(GSPerfMon::Readbacks), g_perfmon.Get(GSPerfMon::Barriers), g_perfmon.Get(GSPerfMon::GpuBlockingWaits)));\n\n' + mark)
mark = '#include "GS.h"\n'
assert text.count(mark) == 1
text = text.replace(mark, mark + '#include "IopThread/IopThreadVm.h"\n#include "fmt/format.h"\n#include <cstdlib>\n')
open(path, "w").write(text)
PY
    touch .rgds-iopstats
fi
build_dependencies() (
    export CC=clang-19 CXX=clang++-19
    prefix=$PWD/deps
    mkdir -p downloads "$prefix"
    cd downloads
    dep() {
        local name=$1 sum=$2 url=$3 sub=$4
        shift 4
        echo "Building $name"
        if [[ ! -f "$name.tgz" ]] || ! echo "$sum  $name.tgz" | sha256sum --status -c -; then
            curl -fLsS --retry 2 --max-time 90 "$url" -o "$name.tgz"
        fi
        echo "$sum  $name.tgz" | sha256sum -c -
        mkdir -p "$name"
        tar -xzf "$name.tgz" --strip-components=1 -C "$name"
        cmake -S "$name/$sub" -B "$name/out" -G Ninja -DCMAKE_INSTALL_PREFIX="$prefix" \
            -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_BUILD_TYPE=Release \
            -DBUILD_SHARED_LIBS=OFF "$@" >"$name.log" 2>&1 || { tail -20 "$name.log"; exit 1; }
        ninja -j${JOBS:-4} -C "$name/out" install >>"$name.log" 2>&1 || { tail -20 "$name.log"; exit 1; }
    }
    dep vg 7bd4e79ce18b1d47517e7e91fbb7cf19d4f01942804a519bc7c0bf32b6325dd5 \
            https://codeload.github.com/sammycage/plutovg/tar.gz/refs/tags/v1.3.2 . \
            -DPLUTOVG_BUILD_EXAMPLES=OFF
    dep svg 78561b571ac224030cdc450ca2986b4de915c2ba7616004a6d71a379bffd15f3 \
            https://codeload.github.com/sammycage/plutosvg/tar.gz/refs/tags/v0.0.7 . \
            -DPLUTOSVG_ENABLE_FREETYPE=ON -DPLUTOSVG_BUILD_EXAMPLES=OFF
    dep pcap 6cd9835338ca334b699b1217e2aee2b873463c76aafd19b8b9d4710554f025ac \
            https://codeload.github.com/the-tcpdump-group/libpcap/tar.gz/refs/tags/libpcap-1.10.5 . \
            -DDISABLE_DBUS=ON -DDISABLE_RDMA=ON -DDISABLE_DAG=ON -DDISABLE_SEPTEL=ON -DDISABLE_SNF=ON \
            -DDISABLE_TC=ON -DDISABLE_NETMAP=ON -DDISABLE_DPDK=ON -DDISABLE_BLUETOOTH=ON \
            -DDISABLE_LINUX_USBMON=ON -DBUILD_WITH_LIBNL=OFF -DENABLE_REMOTE=OFF
    dep webp e4ab7009bf0629fd11982d4c2aa83964cf244cffba7347ecd39019a9e38c4564 \
            https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz . \
            -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF -DWEBP_BUILD_EXTRAS=OFF \
            -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF \
            -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_LIBWEBPMUX=OFF
    dep lz4 537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b \
            https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz build/cmake \
            -DLZ4_BUILD_CLI=OFF
    dep sdl dad488474a51a0b01d547cd2834893d6299328d2e30f479a3564088b5476bae2 \
            https://libsdl.org/release/SDL3-3.2.26.tar.gz . -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_VIDEO=OFF \
            -DSDL_POWER=OFF -DSDL_SENSOR=OFF -DSDL_DIALOG=OFF -DSDL_TRAY=OFF -DSDL_TEST_LIBRARY=OFF \
            -DSDL_UNIX_CONSOLE_BUILD=ON
    df -h .
)
if [[ ! -f .rgds-deps ]]; then
    build_dependencies
    touch .rgds-deps
fi
version="rgds-${revision:0:10}-$variant"
# Ubuntu can point the unversioned development symlink at GnuTLS.
# Match the OpenSSL ABI of the existing RG DS benchmark dependencies.
curl_so=/usr/lib/aarch64-linux-gnu/libcurl.so.4
readelf -V "$curl_so" | grep -F CURL_OPENSSL_4 >/dev/null
tree=build
arch="-march=armv8-a -mtune=cortex-a55 -moutline-atomics"
link="-fuse-ld=lld-19"
case "$variant" in
    pgogen) tree=build-pgogen arch="-mcpu=cortex-a55 -DRGDS_PGOGEN=1 -fprofile-generate -mllvm -vp-counters-per-site=4" ;;
    pgo)
        test -s ps2.profdata || { echo "ps2.profdata is missing" >&2; exit 2; }
        tree=build-pgo
        arch="-mcpu=cortex-a55 -flto=thin -ffunction-sections -fprofile-use=$w/ps2.profdata -Wno-profile-instr-out-of-date -Wno-profile-instr-unprofiled"
        link="$link -Wl,--lto-O3 -Wl,--gc-sections -Wl,--icf=safe -Wl,--thinlto-jobs=${JOBS:-4} -Wl,--thinlto-cache-dir=$w/thinlto" ;;
esac
cmake -S src -B "$tree" -G Ninja \
    -DCURL_LIBRARY_RELEASE="$curl_so" \
    -DARMSX2_VERSION="$version" \
    -DRGDS_ARM_VARIANT="$variant" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$w/deps" \
    -DCMAKE_C_COMPILER=clang-19 \
    -DCMAKE_CXX_COMPILER=clang++-19 \
    -DCMAKE_EXE_LINKER_FLAGS_INIT="$link" \
    -DCMAKE_SHARED_LINKER_FLAGS_INIT="$link" \
    -DCMAKE_MODULE_LINKER_FLAGS_INIT="$link" \
    -DCMAKE_CXX_FLAGS="$arch" \
    -DCMAKE_C_FLAGS="$arch" \
    -DENABLE_QT_UI=OFF \
    -DENABLE_SDL_FRONTEND=OFF \
    -DENABLE_LIBRETRO=ON \
    -DENABLE_GSRUNNER=OFF \
    -DENABLE_TESTS=OFF \
    -DENABLE_RECOMPILER_TEST_HOOKS=OFF \
    -DENABLE_SETCAP=OFF \
    -DUSE_BACKTRACE=OFF \
    -DX11_API=OFF \
    -DWAYLAND_API=OFF \
    -DDISABLE_ADVANCE_SIMD=TRUE \
    -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON \
    -DUSE_VULKAN=OFF \
    -DUSE_OPENGL=ON
ninja -j${JOBS:-4} -C "$tree" pcsx2-libretro
binary=$tree/bin/armsx2_libretro.so
case "$variant" in
    pgogen | pgo) ;; # the Cortex-A55 has these atomics
    *) bash src/.github/workflows/scripts/linux/check-no-lse.sh "$binary" llvm-objdump-19 ;;
esac
mkdir -p "source-$variant"
llvm-strip-19 -o "source-$variant/armsx2_libretro.so" "$binary"
sha256sum "source-$variant/armsx2_libretro.so"
readelf -d "$binary" | grep NEEDED
if [[ "$variant" = pgo ]]; then cp "$binary" source-pgo/unstripped.so; fi
if [[ "$variant" = profile || "$variant" = phase ]]; then
    # Preserve function names and the load segments for this exact build.
    cp "$binary" "source-$variant/unstripped.so"
    if [[ "$variant" = phase ]]; then
        clang-19 -O2 -shared -fPIC -Wall -DRGDS_EVENT_PHASE "$here/rgds_prof.c" -ldl -o source-phase/phase.so
        readelf -Ws "$binary" | grep -E "WEAK.*UND rgds_event_phase" >/dev/null
    else
        clang-19 -O2 -shared -fPIC -Wall "$here/rgds_prof.c" -ldl -o rgds_prof.so
    fi
fi
clang-19 -Wall -Wextra -O2 -Isrc/3rdparty/libretro "$here/ps2_arm_check.c" -ldl -o check-core
./check-core "source-$variant/armsx2_libretro.so" "$version"
