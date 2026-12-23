#!/bin/sh
# On the handheld: borrow the panels, run the sample apps, always give the menu back. About a minute and a half.
#   sh device_run.sh          (beside android-loader, session_hold.sh and the two APKs)
# Touches no saves or settings: everything is in this folder, which should be under /tmp.
cd "$(dirname "$0")" || exit 1
[ "$(cat /sys/class/power_supply/*/capacity 2> /dev/null | head -1)" -lt 15 ] 2> /dev/null && { echo "battery low"; exit 1; }
sh session_hold.sh on || exit 1
trap 'sh session_hold.sh off' EXIT
trap 'exit 1' INT TERM HUP
export SDL_VIDEODRIVER=kmsdrm SDL_RENDER_DRIVER=opengles2
pad=$(sed -n 's/^SDL_GAMECONTROLLERCONFIG=//p' /run/rgds/dsab/launcher.env)
[ -z "$pad" ] || export SDL_GAMECONTROLLERCONFIG="$pad"
heat() { echo "$1: $(cat /sys/class/thermal/thermal_zone0/temp) mC, $(grep MemAvailable /proc/meminfo)"; }
run() {
    name=$1
    shift
    mkdir -p data
    heat "before $name"
    timeout 40 ./android-loader "$@" --data data --shot 400:"$name.bmp" > "$name.log" 2>&1
    echo "$name: exit $?"
    grep -E 'OpenGL ES|frames in|frame:|app part:|sound:|memory:|touch |button |android-loader:' "$name.log"
}
tap="--tap 100:512,384,6"
run tunnel-one ndk_sample_endless_tunnel.apk $tap --frames 900
run tunnel-two ndk_sample_endless_tunnel.apk $tap --frames 900 --two-screens
run tunnel-two-slow ndk_sample_endless_tunnel.apk $tap --frames 900 --second-every 4
run gles3jni gles3jni.apk --frames 600
heat after
