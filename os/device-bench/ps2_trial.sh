#!/bin/sh
# ps2_trial.sh on FOLDER | off: lay FOLDER/rgds-run, FOLDER/rgds-play and, if it is there, FOLDER/rgds-launcher over the
# installed ones with bind mounts, to try the PS2 engine from the menu without a new image. Nothing in the image is written: a restart undoes it.
set -eu
app=/usr/share/rgds/releases/$(cat /usr/share/rgds/active)
run=$app/bin/rgds-run
play=$app/emulators/rgds-play/rgds-play
menu=$app/bin/rgds-launcher
idle() {
    if pidof rgds-play rgds-experimental rgds-experimental-vulkan ctremu >/dev/null; then echo "a game is open" >&2; exit 1; fi
}
case "${1:-}" in
on)
    [ "$#" -eq 2 ] && [ -s "$2/rgds-run" ] && [ -s "$2/rgds-play" ] || { echo "usage: $0 on FOLDER" >&2; exit 2; }
    idle
    if grep -q " $run " /proc/mounts || grep -q " $play " /proc/mounts; then echo "a trial is on already" >&2; exit 1; fi
    chmod 755 "$2/rgds-run" "$2/rgds-play"
    mount --bind "$2/rgds-run" "$run"
    mount --bind "$2/rgds-play" "$play" || { umount "$run"; exit 1; }
    # The menu that is open now keeps running; the next one started (the game menu too) is the new one.
    if [ -s "$2/rgds-launcher" ]; then
        chmod 755 "$2/rgds-launcher"
        mount --bind "$2/rgds-launcher" "$menu" || { umount "$play" "$run"; exit 1; }
    fi
    echo on ;;
off)
    idle
    for f in "$menu" "$play" "$run"; do if grep -q " $f " /proc/mounts; then umount "$f" || umount -l "$f"; fi; done
    echo off ;;
*) echo "usage: $0 on FOLDER | off" >&2; exit 2 ;;
esac
