#!/bin/sh
# ps2_engine.sh TEST_DIRECTORY CORE_SO [DESTINATION]: put together the optional PS2 engine the menu uses
# (src/runtime/ps2_engine.hpp) from an ARMSX2 test directory (docs/PLAY_CORES.md). Run on the Plus. CORE_SO is the
# adapter built from ps2_armgles.c and ps2_pace.c. The core is the tuned build (source-pgo) when the directory has it. Refuses to replace an engine folder.
set -eu
[ "$#" -ge 2 ] || { echo "usage: $0 TEST_DIRECTORY CORE_SO [DESTINATION]" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$1" && pwd)
to=${3:-/data/rgds/engines/armsx2}
cfg=$root/system/pcsx2
lib=$root/source-pgo/armsx2_libretro.so
[ -s "$lib" ] || lib=$root/io4all/armsx2_libretro.so
[ ! -e "$to" ] || { echo "$to exists" >&2; exit 1; }
[ -s "$2" ] && [ -s "$lib" ] && [ -d "$cfg/bios" ] && [ -d "$cfg/resources" ] &&
    [ -s "$cfg/inis/armsx2-libretro.ini" ] || { echo "Incomplete test directory" >&2; exit 2; }
new=$to.new
[ ! -e "$new" ] || { echo "$new exists" >&2; exit 1; }
mkdir -p "$new/system/cheats"
# The libraries beside the core, not the bench's own preloads and adapters.
for f in "$root"/lib*.so.*; do
    cp "$f" "$new/"
done
cp "$lib" "$new/"
cp "$2" "$new/core.so"
cp -r "$cfg/bios" "$cfg/resources" "$new/system/"
# 30 pictures a second, 20 when that is too much, with detail distance 40 for Vice City US v4.00. The file is named after that disc's checksum,
# so no other game reads it.
sh "$here/ps2_vice_pace.sh" auto "$new/system/cheats" 40
ini=$new/system/armsx2-libretro.ini
sed -e 's/^texture_preloading = .*/texture_preloading = 2/; s/^VsyncQueueSize = .*/VsyncQueueSize = 3/' \
    -e 's/^IOPThreadChoice = .*/IOPThreadChoice = 1/; s/^iopThreadDeferSif = .*/iopThreadDeferSif = false/' \
    "$cfg/inis/armsx2-libretro.ini" >"$ini"
for line in 'texture_preloading = 2' 'VsyncQueueSize = 3' 'IOPThreadChoice = 1'; do
    grep -qx "$line" "$ini" || { echo "Missing setting: $line" >&2; exit 1; }
done
sync
mv "$new" "$to"
echo "Installed in $to ($(du -sh "$to" | cut -f1))"
