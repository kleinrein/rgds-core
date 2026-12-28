#!/bin/sh
# Builds our Tanuki3DS fork for aarch64 (desktop GL 3.3 core through SDL3) plus the SDL3 it links, under ~/3ds-spike.
set -e
PATCH_DIR=$(cd "$(dirname "$0")" && pwd)
W=$HOME/3ds-spike
mkdir -p "$W"
cd "$W"
log() { echo "[$(date +%T)] $*"; }
J=${J:-6}

log apt
sudo DEBIAN_FRONTEND=noninteractive apt-get install -y -q clang-19 libssl-dev lld-19 libfdk-aac-dev libopengl0 libxxhash-dev libcglm-dev libzstd-dev libdrm-dev > apt.log 2>&1 || { tail apt.log; exit 1; }

if [ ! -d SDL ]; then
  log clone SDL3
  git clone -q --depth 1 -b release-3.2.24 https://github.com/libsdl-org/SDL SDL || git clone -q --depth 1 https://github.com/libsdl-org/SDL SDL
fi
# Our fork of Tanuki3DS; TANUKI_REF picks a branch, tag or commit of it (the rgds branch by default).
TANUKI_REPO=${TANUKI_REPO:-https://github.com/kleinrein/Tanuki3DS-rgds}
TANUKI_REF=${TANUKI_REF:-rgds}
if [ ! -d tanuki ]; then
  log clone tanuki
  git clone -q "$TANUKI_REPO" tanuki
fi
if [ -z "$TANUKI_KEEP" ]; then
  [ -z "$(git -C tanuki status --porcelain)" ] || { echo "tanuki has local changes; commit them or set TANUKI_KEEP=1"; exit 1; }
  [ "$(git -C tanuki remote get-url origin)" = "$TANUKI_REPO" ] || git -C tanuki remote set-url origin "$TANUKI_REPO"
  git -C tanuki fetch -q origin
  git -C tanuki checkout -q --detach "origin/$TANUKI_REF" 2>/dev/null || git -C tanuki checkout -q --detach "$TANUKI_REF"
fi
log "SDL $(git -C SDL describe --tags 2>/dev/null || git -C SDL rev-parse --short HEAD), tanuki $(git -C tanuki rev-parse --short HEAD) ($TANUKI_REF)"

# SDL3 with KMSDRM (the handheld has no compositor), installed into a private prefix.
log build SDL3
if ! git -C SDL apply --reverse --check "$PATCH_DIR/panel-scaling.patch" 2>/dev/null; then
  git -C SDL apply --check "$PATCH_DIR/panel-scaling.patch"
  git -C SDL apply "$PATCH_DIR/panel-scaling.patch"
fi
cmake -S SDL -B SDL/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$W/sdl3 \
  -DSDL_KMSDRM=ON -DSDL_UNIX_CONSOLE_BUILD=ON -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_PIPEWIRE=OFF -DSDL_PULSEAUDIO=OFF -DSDL_JACK=OFF \
  -DSDL_ALSA=ON -DSDL_VULKAN=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF > sdl-configure.log 2>&1 || { tail -30 sdl-configure.log; exit 1; }
grep -q "SDL_KMSDRM .*: ON" sdl-configure.log || { grep -i kmsdrm sdl-configure.log; echo "no KMSDRM"; exit 1; }
nice ninja -C SDL/build -j$J install > sdl-build.log 2>&1 || { tail -30 sdl-build.log; exit 1; }

# zstd with threads: the distribution's libzstd.a has none, and packing a save point is what leaving a game waits for.
if [ ! -f zstd-mt/lib/libzstd.a ]; then
  log build zstd
  curl -fsSL -o zstd.tar.gz https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz
  echo "eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3  zstd.tar.gz" | sha256sum -c --quiet -
  rm -rf zstd-1.5.7
  tar xzf zstd.tar.gz
  { make -C zstd-1.5.7/lib -j$J CC=clang-19 CFLAGS="-O3 -mcpu=cortex-a55 -fno-pie" libzstd.a-mt &&
    make -C zstd-1.5.7/lib PREFIX="$W/zstd-mt" install-static install-includes; } > zstd-build.log 2>&1 || { tail -30 zstd-build.log; exit 1; }
  rm -rf zstd-1.5.7 zstd.tar.gz
fi

log build tanuki
cd tanuki
# The original RG DS needs the bounded presentation wait at 2x too.
# Keep historical refs and developer checkouts reproducible. Remove our
# patches after make so the next build can check out a clean tree.
if [ -z "$TANUKI_KEEP" ] && [ "$(git rev-parse HEAD)" = 3f350a8e61b11edd59160608f5eebf4ad1c54fcc ]; then
  log "applying 2x pacing, ARM64 ETC1A4 decoding, mono rendering, controls, wireless, geometry shaders, shader constants, Smash surface width, cube maps, the taller 3D view, wait loops, faster generated code, one eye on both panel sizes, shrinking while copying, internet answers, code modules, updates and mods, cheats, wireless for every game, the menu's answers, automatic resolution, quick leaving, the software keyboard, pictures cut above their framebuffer, short vectors and exclusive stores"
  git apply "$PATCH_DIR/rgds-2x.patch" "$PATCH_DIR/rgds-etc1a4.patch" "$PATCH_DIR/rgds-mono.patch" "$PATCH_DIR/rgds-controls.patch" "$PATCH_DIR/rgds-wireless.patch" "$PATCH_DIR/rgds-gsh.patch" "$PATCH_DIR/rgds-fsconst.patch" "$PATCH_DIR/rgds-smash.patch" "$PATCH_DIR/rgds-cube.patch" "$PATCH_DIR/rgds-tall.patch" "$PATCH_DIR/rgds-spin.patch" "$PATCH_DIR/rgds-jit.patch" "$PATCH_DIR/rgds-panels.patch" "$PATCH_DIR/rgds-shrink.patch" "$PATCH_DIR/rgds-offline.patch" "$PATCH_DIR/rgds-cro.patch" "$PATCH_DIR/rgds-content.patch" "$PATCH_DIR/rgds-cheats.patch" "$PATCH_DIR/rgds-friends.patch" "$PATCH_DIR/rgds-bridge.patch" "$PATCH_DIR/rgds-autoscale.patch" "$PATCH_DIR/rgds-restart.patch" "$PATCH_DIR/rgds-fill.patch" "$PATCH_DIR/rgds-keep.patch" "$PATCH_DIR/rgds-keyboard.patch" "$PATCH_DIR/rgds-rows.patch" "$PATCH_DIR/rgds-vectors.patch" "$PATCH_DIR/rgds-exclusive.patch"
  # last to first: later patches change lines of earlier ones
  trap 'git apply -R "$PATCH_DIR/rgds-exclusive.patch" "$PATCH_DIR/rgds-vectors.patch" "$PATCH_DIR/rgds-rows.patch" "$PATCH_DIR/rgds-keyboard.patch" "$PATCH_DIR/rgds-keep.patch" "$PATCH_DIR/rgds-fill.patch" "$PATCH_DIR/rgds-restart.patch" "$PATCH_DIR/rgds-autoscale.patch" "$PATCH_DIR/rgds-bridge.patch" "$PATCH_DIR/rgds-friends.patch" "$PATCH_DIR/rgds-cheats.patch" "$PATCH_DIR/rgds-content.patch" "$PATCH_DIR/rgds-cro.patch" "$PATCH_DIR/rgds-offline.patch" "$PATCH_DIR/rgds-shrink.patch" "$PATCH_DIR/rgds-panels.patch" "$PATCH_DIR/rgds-jit.patch" "$PATCH_DIR/rgds-spin.patch" "$PATCH_DIR/rgds-tall.patch" "$PATCH_DIR/rgds-cube.patch" "$PATCH_DIR/rgds-smash.patch" "$PATCH_DIR/rgds-fsconst.patch" "$PATCH_DIR/rgds-gsh.patch" "$PATCH_DIR/rgds-wireless.patch" "$PATCH_DIR/rgds-controls.patch" "$PATCH_DIR/rgds-mono.patch" "$PATCH_DIR/rgds-etc1a4.patch" "$PATCH_DIR/rgds-2x.patch"' EXIT
fi
# a state stores services and scheduler events by name: one savestate.c does not know would make saving fail
for port in $(grep -rhoE '^DECL_PORT(_ARG)?\([a-z0-9_]+' src | sed 's/.*(//' | sort -u); do
  grep -q "PORT($port)" src/savestate.c || { echo "src/savestate.c: no entry for the service $port"; exit 1; }
done
for callback in $(grep -rhoE 'add_event\(&s->sched, \(SchedulerCallback\) [a-z0-9_]+' src | sed 's/.* //' | sort -u); do
  grep -q "CALLBACK($callback," src/savestate.c || { echo "src/savestate.c: no entry for the event $callback"; exit 1; }
done
cat > config.mk <<EOF
CC := clang-19
CXX := clang++-19
EOF
nice make -j$J USER=1 \
  CFLAGS_RELEASE="-O3 -g -mcpu=cortex-a55 -fno-pie -no-pie" \
  LIBDIRS="$W/zstd-mt/lib $W/sdl3/lib /usr/lib/aarch64-linux-gnu" \
  CPPFLAGS="-MP -MMD -D_GNU_SOURCE -isystem $W/zstd-mt/include -isystem $W/sdl3/include -Isrc --embed-dir=sys_files -DNOCAPSTONE -DEMUVERSION=\\\"spike\\\" -DFASTMEM -DJIT_FASTMEM" \
  > ../tanuki-build.log 2>&1 || { tail -40 ../tanuki-build.log; exit 1; }
log "tanuki done: $(ls -la build/ctremu)"
