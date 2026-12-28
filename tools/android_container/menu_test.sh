#!/bin/sh
# On the handheld: menu_test.sh [SECONDS]   the real menu with a test profile and only the DS and Android shelves, then
# the owner's own menu again.
D=$(cd "$(dirname "$0")" && pwd); A=/usr/share/rgds/releases/$(cat /usr/share/rgds/active); T=$D/menudata
sh "$D/session_hold.sh" on || exit 1
trap 'kill $menu 2> /dev/null; sleep 2; sh "$D/session_hold.sh" off' EXIT
trap 'exit 1' INT TERM HUP
mkdir -p "$T"
printf 'done=1\n' > "$T/setup.ini"
printf 'schema=1\nhome_layout=carousel\nbackground=plain\nshow_systems=1\n' > "$T/ui.ini"
while read -r line; do export "${line?}"; done < /run/rgds/dsab/launcher.env
export RGDS_READY_FILE=/run/android/menu-ready
"$A/bin/rgds-launcher" --app "$A" --data "$T" --top-display 0 --bottom-display 1 --allow-launch --rom-dir /data/roms/nds \
    --system-dir android="$A/runtime/android_files/entry" --system-dir android=/data/roms/android &
menu=$!
sleep "${1:-60}"
