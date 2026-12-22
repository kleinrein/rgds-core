#!/bin/sh
# Optional sampler for an already running single rgds-play benchmark on the Plus.
# Usage: sh ps2_panfrost.sh > counters.log
set -eu
set -- $(pidof rgds-play)
[ "$#" = 1 ] || { echo "Expected one rgds-play process" >&2; exit 1; }
pid=$1
profile=/sys/class/devfreq/fde60000.gpu/device/profiling
old=$(cat "$profile")
case "$old" in 0|1) ;; *) exit 1;; esac
fd=
for f in /proc/"$pid"/fdinfo/*; do
    if grep -q '^drm-driver:.*panfrost' "$f" &&
        grep -q '^drm-resident-memory:.*[1-9]' "$f"; then
        fd=$f
        break
    fi
done
[ -n "$fd" ] || { echo "No active Panfrost client" >&2; exit 1; }
trap 'echo "$old" > "$profile"' EXIT
trap 'exit 1' HUP TERM INT
echo 1 > "$profile"
while [ -r "$fd" ]; do
    cat /proc/uptime /sys/devices/system/cpu/cpufreq/policy0/scaling_cur_freq \
        /sys/class/thermal/thermal_zone0/temp
    grep '^drm-' "$fd" || break
    sleep 2
done
