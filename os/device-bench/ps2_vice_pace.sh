#!/bin/sh
# ps2_vice_pace.sh 2|3|4|auto OUTPUT_DIRECTORY [DRAW]: write a PCSX2 patch file that changes Vice City's own frame target
# and, with DRAW, how far away it draws detailed models.
# US v4.00 disc only (SLUS-20552, CRC 248E6126). The main loop at 0x277B88 waits until its vblank counter reaches
# 2 (30 fps). CTimer::Update at 0x2A3870 measures elapsed time and scales the simulation by it, so a higher count
# draws fewer pictures without slowing the game. The comparison result moves from v0 to v1, which the next call
# overwrites, so the core's own idle-loop detector can skip the wait. Four vblanks (66.7 ms) exceed the game's
# 60 ms limit for one step, so that setting raises the limit to 70 ms.
# auto: the target is a word in memory that the adapter sets as the game runs, 2 or 3 (ps2_pace.c). Needs that adapter:
# without it the word stays 0 and the game does not wait at all. DRAW is then the most detail; the adapter lowers it
# in a second word while the handheld cannot keep up.
# The camera stores 70 / FOV as its distance multiplier, copies it for spawning people and cars, then scales the
# drawing copy by a global at 0x248800. DRAW replaces that global: 100, 80, 60, 50 or 40 percent of 70 / FOV.
set -eu
[ "$#" -eq 2 ] || [ "$#" -eq 3 ] || { echo "usage: $0 2|3|4|auto OUTPUT_DIRECTORY [DRAW]" >&2; exit 2; }
case "$1" in 2|3|4|auto) ;; *) echo "Expected 2, 3 or 4 vblanks, or auto" >&2; exit 2 ;; esac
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
    if [ "$1" = auto ]; then
        # lw v1, -7440(gp); slt a0, v0, v1; bne a0, zero, loop. The next call overwrites a0 before reading it.
        printf 'patch=1,EE,20277B8C,extended,8F83E2F0\n'
        printf 'patch=1,EE,20277B90,extended,0043202A\n'
        printf 'patch=1,EE,20277B9C,extended,1480FFFA\n'
    else
        printf 'patch=1,EE,20277B8C,extended,2843000%s\n' "$1"
        printf 'patch=1,EE,20277B9C,extended,1460FFFA\n'
    fi
    if [ "$1" = 4 ]; then
        printf 'patch=1,EE,202A3B0C,extended,3C034060\n'
        printf 'patch=1,EE,202A3B40,extended,24630046\n'
    fi
    if [ -n "$scale" ]; then
        # lui v1, scale; mtc1 v1, f1. The value is multiplied next and v1 is reloaded after that.
        printf 'patch=1,EE,20248800,extended,3C03%s\n' "$scale"
        if [ "$1" = auto ]; then
            # lwc1 f1, -7436(gp): the adapter's word, never more than the scale above, which it reads from this code.
            printf 'patch=1,EE,20248804,extended,C781E2F4\n'
        else
            printf 'patch=1,EE,20248804,extended,44830800\n'
        fi
    fi
} >"$2/SLUS-20552_248E6126.pnach"
