#!/bin/bash
# Configures Eden's CLI for the RG DS inside the rgds-image VM.
set -e
T=${EDEN_WORK:?the folder with src, build and py}
export PYTHONPATH=$T/py PATH=$T/py/bin:$PATH
nice -n 15 cmake -S $T/src -B $T/build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=/usr/bin/clang-19 -DCMAKE_CXX_COMPILER=/usr/bin/clang++-19 \
  -DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=$HOME/eden-trial/tools/usr/lib/llvm-19/bin/clang-scan-deps \
  -DCMAKE_C_FLAGS="-mcpu=cortex-a55" -DCMAKE_CXX_FLAGS="-mcpu=cortex-a55 --gcc-install-dir=$HOME/eden-trial/tools/usr/lib/gcc/aarch64-linux-gnu/14 -DBOOST_UNORDERED_DISABLE_NEON" \
  -DENABLE_QT=OFF -DYUZU_CMD=ON -DYUZU_ROOM=OFF -DYUZU_ROOM_STANDALONE=OFF -DYUZU_TESTS=OFF -DBUILD_TESTING=OFF \
  -DENABLE_OPENGL=OFF -DENABLE_CUBEB=OFF -DENABLE_LIBUSB=OFF -DENABLE_WEB_SERVICE=OFF -DENABLE_UPDATE_CHECKER=OFF \
  -DUSE_DISCORD_PRESENCE=OFF -DENABLE_RESHADE=OFF -DENABLE_WERROR=OFF -DENABLE_LTO=OFF -DOpenSSL_FORCE_BUNDLED=ON -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_UNIX_CONSOLE_BUILD=ON "$@"
