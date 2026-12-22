#!/bin/sh
# ps2_vice_pace.sh 2|3|4 OUTPUT_DIRECTORY [DRAW]: write a PCSX2 patch file that changes Vice City's own frame target
# and, with DRAW, how far away it draws detailed models.
# US v4.00 disc only (SLUS-20552, CRC 248E6126). The main loop at 0x277B88 waits until its vblank counter reaches
# 2 (30 fps). CTimer::Update at 0x2A3870 measures elapsed time and scales the simulation by it, so a higher count
# draws fewer pictures without slowing the game. The comparison result moves from v0 to v1, which the next call
# overwrites, so the core's own idle-loop detector can skip the wait. Four vblanks (66.7 ms) exceed the game's
# 60 ms limit for one step, so that setting raises the limit to 70 ms.
# The camera stores 70 / FOV as its distance multiplier, copies it for spawning people and cars, then scales the
# drawing copy by a global at 0x248800. DRAW replaces that global: 100, 80, 60, 50 or 40 percent of 70 / FOV.
set -eu
[ "$#" -eq 2 ] || [ "$#" -eq 3 ] || { echo "usage: $0 2|3|4 OUTPUT_DIRECTORY [DRAW]" >&2; exit 2; }
case "$1" in 2|3|4) ;; *) echo "Expected 2, 3 or 4 vblanks" >&2; exit 2 ;; esac
case "${3:-game}" in
    game) scale= ;;
    100) scale=3F80 ;;
    80) scale=3F4D ;;
    60) scale=3F1A ;;
    50) scale=3F00 ;;
    40) scale=3ECD ;;
    *) echo "Expected a draw distance of 100, 80, 60, 50 or 40" >&2; exit 2 ;;
esac
{
    printf 'patch=1,EE,20277B8C,extended,2843000%s\n' "$1"
    printf 'patch=1,EE,20277B9C,extended,1460FFFA\n'
    if [ "$1" = 4 ]; then
        printf 'patch=1,EE,202A3B0C,extended,3C034060\n'
        printf 'patch=1,EE,202A3B40,extended,24630046\n'
    fi
    if [ -n "$scale" ]; then
        # lui v1, scale; mtc1 v1, f1. The value is multiplied next and v1 is reloaded after that.
        printf 'patch=1,EE,20248800,extended,3C03%s\n' "$scale"
        printf 'patch=1,EE,20248804,extended,44830800\n'
    fi
} >"$2/SLUS-20552_248E6126.pnach"
