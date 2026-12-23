#!/bin/sh
# Muted on-panel ARMSX2 test. Run alongside session_hold.sh using a dedicated
# core directory with system/pcsx2/{resources,bios,inis}, on the Plus only.
set -eu
[ "$#" -eq 2 ] || { echo "usage: $0 TEST_DIRECTORY PS2_ISO" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$1" && pwd)
# Another build of the checkpoint adapter.
adapter=${RGDS_ARM_ADAPTER:-$root/armstate.so}
rom=$(realpath "$2")
core=$root/armgles.so
preload=${LD_PRELOAD:-}
case "${RGDS_ARM_PIN_EE:-0}" in
    0) ;;
    1|separate)
        [ -n "${RGDS_ARM_LOAD:-}" ] || { echo "EE placement requires checkpoint replay" >&2; exit 2; }
        export RGDS_ARM_THREAD_STATS=1 ;;
    *) echo "Expected RGDS_ARM_PIN_EE=0, 1 or separate" >&2; exit 2 ;;
esac
case "${RGDS_ARM_TRIM:-0}" in
    0) alloc=${GLIBC_TUNABLES:-} ;;
    1)
        # Use fixed thresholds for glibc's large mappings and heap trimming.
        # Scope the experiment to rgds-play, keeping the guard unchanged.
        alloc="${GLIBC_TUNABLES:+$GLIBC_TUNABLES:}glibc.malloc.mmap_threshold=131072:glibc.malloc.trim_threshold=131072"
        ;;
    *) echo "Expected RGDS_ARM_TRIM=0 or 1" >&2; exit 2 ;;
esac
case "${RGDS_ARM_SKIP_DUPES:-0}" in
    0) ;;
    1) [ "${RGDS_ARM_PRESENT_STATS:-0}" = 1 ] || {
        echo "Skipping repeated swaps requires RGDS_ARM_PRESENT_STATS=1" >&2
        exit 2
    } ;;
    *) echo "Expected RGDS_ARM_SKIP_DUPES=0 or 1" >&2; exit 2 ;;
esac
case "${RGDS_ARM_PRESENT_STATS:-0}" in
    0) ;;
    1)
        core=$adapter
        [ -s "$root/panelprobe.so" ] || { echo "Missing panelprobe.so" >&2; exit 2; }
        preload="$root/panelprobe.so${preload:+:$preload}"
        ;;
    *) echo "Expected RGDS_ARM_PRESENT_STATS=0 or 1" >&2; exit 2 ;;
esac
# ARMSX2 hands each emulated field to the frontend. Avoid batching several
# fields before the next display update when the game falls behind.
export RGDS_PLAY_PACED=${RGDS_PLAY_PACED:-1}
cfg=$root/system/pcsx2
app=/usr/share/rgds/releases/$(cat /usr/share/rgds/active)
# A test build of the player. Unset runs the installed one.
player=${RGDS_ARM_PLAYER:-$app/emulators/rgds-play/rgds-play}
[ -x "$player" ] || { echo "Missing player $player" >&2; exit 2; }
case "${RGDS_ARM_PRELOAD:-2}" in 0|1|2) ;; *) echo "Expected texture preload 0, 1 or 2" >&2; exit 2;; esac
ee_rate=${RGDS_ARM_EE_RATE:-100}
# Frames the EE may run ahead of the GS thread.
queue=${RGDS_ARM_VSYNC_QUEUE:-1}
case "$queue" in 1|2|3) ;; *) echo "Expected RGDS_ARM_VSYNC_QUEUE=1, 2 or 3" >&2; exit 2 ;; esac
case "${RGDS_ARM_FAST_ADD:-0}" in
    0) guarded=true ;;
    1) guarded=false ;;
    *) echo "Expected RGDS_ARM_FAST_ADD=0 or 1" >&2; exit 2 ;;
esac
# Let EE-started IOP transfers run without stopping the EE (threaded builds).
case "${RGDS_ARM_DEFER_SIF:-0}" in
    0) defer=false ;;
    1) defer=true ;;
    *) echo "Expected RGDS_ARM_DEFER_SIF=0 or 1" >&2; exit 2 ;;
esac
# Vertical blanks per drawn picture in Vice City. Unset keeps the game's code.
pace=${RGDS_VICE_PACE:-game}
case "$pace" in
    game|2|3|4|auto) ;;
    *) echo "Expected RGDS_VICE_PACE=2, 3, 4 or auto" >&2; exit 2 ;;
esac
# Vice City's detail distance in percent. Needs a frame target; 2 keeps 30 fps.
draw=${RGDS_VICE_DRAW:-game}
if [ "$draw" != game ] && [ "$pace" = game ]; then
    echo "RGDS_VICE_DRAW needs RGDS_VICE_PACE" >&2
    exit 2
fi
case "$ee_rate" in
    50|60|75|100) ;;
    *) echo "Expected EE rate 50, 60, 75 or 100" >&2; exit 2 ;;
esac
# The stock persistent path uses roughly 190 MiB more GPU memory. Keep
# modified builds separate from the nightly and its shared dependencies.
libs=$root
variant=$root/armsx2_libretro.so
threaded=0
case "${RGDS_ARM_STORAGE:-direct}" in
    direct) export MESA_EXTENSION_OVERRIDE=-GL_EXT_buffer_storage ;;
    persistent) unset MESA_EXTENSION_OVERRIDE ;;
    pbo16|io4all|source-control|source-guard|source-dispatch|source-both|source-poll|source-livein|source-phase|source-lag|source-profile|source-pgogen|source-pgo*)
        unset MESA_EXTENSION_OVERRIDE
        variant=$root/$RGDS_ARM_STORAGE/armsx2_libretro.so
        libs=$root/$RGDS_ARM_STORAGE:$root
        if [ "$RGDS_ARM_STORAGE" != pbo16 ]; then threaded=1; fi
        ;;
    *) echo "Invalid ARMSX2 storage variant" >&2; exit 2 ;;
esac
# Panfrost can copy images on the CPU even with GL_EXT_copy_image.
# This switch selects the core's framebuffer path on Mesa ES 3.1.
case "${RGDS_ARM_COPY:-auto}" in
    auto) ;;
    framebuffer)
        export MESA_EXTENSION_OVERRIDE="${MESA_EXTENSION_OVERRIDE:+$MESA_EXTENSION_OVERRIDE }-GL_EXT_copy_image"
        ;;
    *) echo "Expected auto or framebuffer copy" >&2; exit 2 ;;
esac
if [ -n "${RGDS_ARM_LOAD:-}" ] && [ -n "${RGDS_ARM_SAVE:-}" ]; then
    echo "Choose either checkpoint save or replay" >&2
    exit 2
fi
case "${RGDS_ARM_VIDEO:-lean}" in
    lean) blend=Minimum; dither=Off; trilinear=Off; reads="Disable Readbacks" ;;
    accurate) blend=Minimum; dither=Off; trilinear=Off; reads=Accurate ;;
    basic) blend=Basic; dither=Unscaled; trilinear=Automatic; reads=Accurate ;;
    *) echo "Expected lean, accurate or basic video settings" >&2; exit 2 ;;
esac
# Custom disc runs may supply a boot or gameplay input file, or use the
# physical controls. Never mix that route with the Vice City button script.
if [ -n "${RGDS_ARM_INPUT:-}" ]; then
    export RGDS_VICE_ROUTE=0
    if [ "$RGDS_ARM_INPUT" = manual ]; then
        unset RGDS_PLAY_INPUT
    else
        RGDS_PLAY_INPUT=$(realpath "$RGDS_ARM_INPUT")
        [ -f "$RGDS_PLAY_INPUT" ] && [ -r "$RGDS_PLAY_INPUT" ] || exit 2
        export RGDS_PLAY_INPUT
    fi
fi
if [ -n "${RGDS_ARM_LOAD:-}" ] || [ -n "${RGDS_ARM_SAVE:-}" ]; then
    core=$adapter
    if [ -n "${RGDS_ARM_LOAD:-}" ]; then
        RGDS_ARM_LOAD=$(realpath "$RGDS_ARM_LOAD")
        export RGDS_ARM_LOAD
        [ -r "$RGDS_ARM_LOAD" ] || exit 2
        export RGDS_ARM_STATE_AT=360 RGDS_PLAY_QUIT_AT=1080
        # Avoid panel readback and BMP writes inside the measured interval.
        # Keep the final capture close enough to verify the route visually.
        if [ "${RGDS_ARM_POST_SHOT:-0}" = 1 ]; then
            [ -d "${RGDS_PLAY_SHOTS:-}" ] || { echo "Missing screenshot directory" >&2; exit 2; }
            [ ! -e "$RGDS_PLAY_SHOTS/1082.bmp" ] || { echo "Capture exists" >&2; exit 2; }
            export RGDS_PLAY_SHOT_EVERY=1082 RGDS_PLAY_QUIT_AT=1140
        fi
        if [ -z "${RGDS_ARM_INPUT:-}" ]; then
            [ -r "$here/ps2_armroute.input" ] || exit 2
            export RGDS_PLAY_INPUT="$here/ps2_armroute.input" RGDS_VICE_ROUTE=0
        fi
    else
        case "$RGDS_ARM_SAVE" in /*) ;; *) echo "Use an absolute save path" >&2; exit 2;; esac
        [ ! -e "$RGDS_ARM_SAVE" ] || { echo "Checkpoint exists" >&2; exit 2; }
        if [ -n "${RGDS_ARM_INPUT:-}" ]; then
            at=${RGDS_ARM_SAVE_AT:-6660}
            case "$at" in ''|*[!0-9]*|0*|??????*) echo "Invalid save callback" >&2; exit 2;; esac
            export RGDS_ARM_STATE_AT="$at" RGDS_PLAY_QUIT_AT=$(( (at / 60 + 4) * 60 ))
        else
            export RGDS_ARM_STATE_AT=6650 RGDS_PLAY_QUIT_AT=6900 RGDS_VICE_ROUTE=1
        fi
    fi
fi
[ -r "$rom" ] && [ -r "$core" ] && [ -s "$variant" ] &&
    [ -d "$cfg/bios" ] && [ -d "$cfg/resources" ] &&
    [ -r "$cfg/inis/armsx2-libretro.ini" ] || { echo "Incomplete ARMSX2 test directory or missing disc" >&2; exit 2; }

# The card may be exFAT. Keep symlinks in RAM and cards and caches on disk.
run=$(mktemp -d /tmp/armsx2.XXXXXX)
out=$(mktemp -d "$root/trial.XXXXXX")
cache=$out/cache
if [ -n "${RGDS_ARM_CACHE:-}" ]; then
    cache=$(cd "$RGDS_ARM_CACHE" && pwd)
    case "$cache" in "$root"/*) ;; *) echo "Cache must be inside the test directory" >&2; exit 2;; esac
fi
echo "Logs and temporary cards in $out"
sampler=
case "${RGDS_ARM_STORAGE:-direct}" in
    source-profile) sampler=$root/rgds_prof.so; extra=perf.jit ;;
    source-phase) sampler=$root/source-phase/phase.so; extra=perf.phases ;;
esac
if [ -n "$sampler" ]; then
    # Keep buffered registrations and sampler files in the private run directory.
    [ -n "${RGDS_ARM_LOAD:-}" ] || { echo "Source profiling requires a checkpoint" >&2; exit 2; }
    [ -s "$sampler" ] || { echo "Missing $sampler" >&2; exit 2; }
    export RGDS_PROF="$run/perf"
    export RGDS_PROF_START=0
    export RGDS_PROF_HZ=1000
    unset RGDS_ARM_IOP_STATS
    preload="$sampler${preload:+:$preload}"
    echo "Profile in $run"
fi
echo "Core $variant, texture preload ${RGDS_ARM_PRELOAD:-2}" >"$out/settings.log"
echo "Cache $cache" >>"$out/settings.log"
# The temporary HOME is unique for each replay. Keep the Mesa cache on the
# card across launches so old runs do not accumulate shader indices in RAM.
export MESA_SHADER_CACHE_DIR="$root/mesa-cache"
mkdir -p "$MESA_SHADER_CACHE_DIR"
echo "Mesa cache $MESA_SHADER_CACHE_DIR" >>"$out/settings.log"
echo "EE cycle rate $ee_rate%, vsync queue $queue, deferred SIF $defer" >>"$out/settings.log"
echo "Vice City frame target $pace, detail distance $draw" >>"$out/settings.log"
echo "FPU guarded add/sub $guarded" >>"$out/settings.log"
echo "Fixed allocation thresholds ${RGDS_ARM_TRIM:-0}" >>"$out/settings.log"
echo "EE placement trial ${RGDS_ARM_PIN_EE:-0}" >>"$out/settings.log"
echo "Frontend pacing $RGDS_PLAY_PACED, panel probe ${RGDS_ARM_PRESENT_STATS:-0}" >>"$out/settings.log"
echo "Frame limit ${RGDS_PLAY_FRAME_LIMIT:-1}, skip repeated swaps ${RGDS_ARM_SKIP_DUPES:-0}" >>"$out/settings.log"
echo "Storage ${RGDS_ARM_STORAGE:-direct}, copy ${RGDS_ARM_COPY:-auto}" >>"$out/settings.log"
cd "$run"
mkdir -p system/pcsx2/inis system/pcsx2/cheats "$out/cards" "$out/save" "$cache"
if [ "$pace" != game ]; then sh "$here/ps2_vice_pace.sh" "$pace" system/pcsx2/cheats "$draw"; fi
# RGDS_VICE_WORDS="ADDRESS=VALUE,...": more 32-bit words for the same patch file, in hex, written every field.
for word in $(echo "${RGDS_VICE_WORDS:-}" | tr ',' ' '); do
    case "$word" in
        [0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F]=[0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F][0-9A-F]) ;;
        *) echo "Expected RGDS_VICE_WORDS entries like 4B4610=3F000000" >&2; exit 2 ;;
    esac
    [ "$pace" != game ] || { echo "RGDS_VICE_WORDS needs RGDS_VICE_PACE" >&2; exit 2; }
    printf 'patch=1,EE,20%s,extended,%s\n' "${word%=*}" "${word#*=}" >>system/pcsx2/cheats/SLUS-20552_248E6126.pnach
done
ln -s "$cfg/bios" system/pcsx2/bios
ln -s "$cfg/resources" system/pcsx2/resources
ln -s "$cache" system/pcsx2/cache
ln -s "$out/cards" system/pcsx2/memcards
iop_edit=
case "${RGDS_ARM_TEST_SCALE:-1}" in
    1) scale_edit= ;;
    0.5|0.75)
        scale_edit="s/^upscale_multiplier = .*/upscale_multiplier = $RGDS_ARM_TEST_SCALE/"
        echo "Diagnostic internal scale $RGDS_ARM_TEST_SCALE" >>"$out/settings.log" ;;
    *) echo "Expected RGDS_ARM_TEST_SCALE=1, 0.75 or 0.5" >&2; exit 2 ;;
esac
if [ "$threaded" = 1 ]; then
    iop_edit="s/^IOPThreadChoice = .*/IOPThreadChoice = 1/; s/^iopThreadDeferSif = .*/iopThreadDeferSif = $defer/"
fi
sed -e "s/^texture_preloading = .*/texture_preloading = ${RGDS_ARM_PRELOAD:-2}/; s/^VsyncQueueSize = .*/VsyncQueueSize = $queue/; s/^fpuGuardedAddSub = .*/fpuGuardedAddSub = $guarded/; $iop_edit" -e "$scale_edit" \
    "$cfg/inis/armsx2-libretro.ini" >system/pcsx2/inis/armsx2-libretro.ini
if [ -n "$scale_edit" ]; then
    grep -Fxq "upscale_multiplier = $RGDS_ARM_TEST_SCALE" system/pcsx2/inis/armsx2-libretro.ini || exit 2
fi
# RGDS_ARM_INI="Key=Value Key=Value" changes settings that the INI already has, for one trial.
for edit in ${RGDS_ARM_INI:-}; do
    key=${edit%%=*}
    grep -q "^$key = " system/pcsx2/inis/armsx2-libretro.ini || { echo "No $key in the test INI" >&2; exit 2; }
    sed -i "s/^$key = .*/$key = ${edit#*=}/" system/pcsx2/inis/armsx2-libretro.ini
    echo "Trial setting $edit" >>"$out/settings.log"
done
if [ "$guarded" = false ]; then
    grep -qx 'fpuGuardedAddSub = false' system/pcsx2/inis/armsx2-libretro.ini ||
        { echo "Missing fpuGuardedAddSub setting in the test INI" >&2; exit 2; }
fi

ulimit -c 0
if [ "${RGDS_VICE_ROUTE:-0}" = 1 ]; then
    export RGDS_PLAY_INPUT="$run/input"
    {
        frame=100
        while [ "$frame" -le 6700 ]; do
            echo "$frame B"
            echo "$((frame + 8)) -"
            frame=$((frame + 100))
        done
        echo "6850 UP+B"
        echo "7100 -"
        echo "7500 A"
        echo "7520 -"
    } >"$RGDS_PLAY_INPUT"
fi
sh "$here/session_hold.sh" on
# Closing the launcher restores the clock limits it found, which can be a throttled reading. Set Balanced's ceiling and
# log what the run gets.
cpufreq=/sys/devices/system/cpu/cpu0/cpufreq
if [ -w "$cpufreq/scaling_max_freq" ]; then
    echo "CPU ceiling $(cat "$cpufreq/scaling_max_freq") after the hold, set to 1608000" >>"$out/settings.log"
    echo 1608000 >"$cpufreq/scaling_max_freq"
fi
# RGDS_ARM_PERFORMANCE=1: the Performance power mode's clocks and passive trips (POWER_MODES, helpers_system.hpp) for
# this run only. The critical trip stays. finish puts Balanced's values back.
gpufreq=/sys/class/devfreq/fde60000.gpu
performance() {
    for zone in /sys/class/thermal/thermal_zone[01]; do echo 85000 >"$zone/trip_point_1_temp"; echo 80000 >"$zone/trip_point_0_temp"; done
    echo 1992000 >"$cpufreq/scaling_max_freq"
    echo 1992000 >"$cpufreq/scaling_min_freq"
    echo performance >"$cpufreq/scaling_governor"
    echo 800000000 >"$gpufreq/min_freq"
}
balanced() {
    echo schedutil >"$cpufreq/scaling_governor"
    echo 1104000 >"$cpufreq/scaling_min_freq"
    echo 1608000 >"$cpufreq/scaling_max_freq"
    echo 400000000 >"$gpufreq/min_freq"
    for zone in /sys/class/thermal/thermal_zone[01]; do echo 70000 >"$zone/trip_point_0_temp"; echo 75000 >"$zone/trip_point_1_temp"; done
}
job=
guard=
finish() {
    if [ -n "$guard" ]; then kill "$guard" 2>/dev/null || true; fi
    if [ -n "$job" ]; then
        kill -TERM "$job" 2>/dev/null || true
        sleep 1
        kill -KILL "$job" 2>/dev/null || true
        wait "$job" 2>/dev/null || true
    fi
    if [ "${RGDS_ARM_PERFORMANCE:-0}" = 1 ] || [ -n "${RGDS_ARM_BOOST:-}" ]; then balanced; fi
    sh "$here/session_hold.sh" off
}
trap finish EXIT
trap 'exit 1' HUP INT TERM
# RGDS_ARM_BOOST=cpu: Balanced with the CPU free to reach its top clock, trips unchanged. both: and the GPU held at its
# own, as for an upscaled DS game (BALANCED_BOOST, helpers_system.hpp).
case "${RGDS_ARM_BOOST:-}" in
    cpu) echo 1992000 >"$cpufreq/scaling_max_freq" ;;
    both) echo 1992000 >"$cpufreq/scaling_max_freq"; echo 800000000 >"$gpufreq/min_freq" ;;
esac
if [ "${RGDS_ARM_PERFORMANCE:-0}" = 1 ]; then
    performance
    echo "Performance clocks: CPU $(cat "$cpufreq/scaling_max_freq"), first trip $(cat /sys/class/thermal/thermal_zone0/trip_point_0_temp)" >>"$out/settings.log"
fi
export HOME="$run" XDG_CONFIG_HOME="$run" XDG_RUNTIME_DIR=/run/rgds
export SDL_VIDEODRIVER=kmsdrm SDL_KMSDRM_FIRST=DSI-2 SDL_RENDER_BATCHING=1
export SDL_TOUCH_MOUSE_EVENTS=0 SDL_AUDIODRIVER=dummy SDL_RENDER_DRIVER=opengles2
export RGDS_PLAY_REWIND=0 RGDS_NO_CHECKPOINTS=1 RGDS_CORE=rgds-play RGDS_PLAY_DEBUG=1
export RGDS_PLAY_QUIT_AT=${RGDS_PLAY_QUIT_AT:-7500}
reads=${RGDS_ARM_READS:-$reads}
export RGDS_PLAY_CORE_OPTIONS="armsx2_renderer=OpenGL;armsx2_upscale=1x;armsx2_show_fps=enabled;armsx2_blending_accuracy=$blend;armsx2_dithering=$dither;armsx2_trilinear_filtering=$trilinear;armsx2_vu1_thread=auto;armsx2_hw_download_mode=$reads"
export RGDS_PLAY_CORE_OPTIONS="$RGDS_PLAY_CORE_OPTIONS;armsx2_ee_cycle_rate=$ee_rate%"
if [ "$pace" != game ]; then export RGDS_PLAY_CORE_OPTIONS="$RGDS_PLAY_CORE_OPTIONS;armsx2_cheats=enabled"; fi
GLIBC_TUNABLES="$alloc" SDL_NO_SIGNAL_HANDLERS=1 MALLOC_ARENA_MAX=2 LD_PRELOAD="$preload" \
    LD_LIBRARY_PATH="$libs" "$player" --data "$out/save" --rom "$rom" \
    --fonts "$app/assets/fonts" --system ps2 --core "$core" --system-dir "$run/system" >"$out/front.log" 2>&1 &
job=$!
(
    tick=0
    while kill -0 "$job" 2>/dev/null; do
        while read -r key kb unit; do
            [ "$key" = MemAvailable: ] && break
        done </proc/meminfo
        if [ $((tick % 10)) -eq 0 ]; then
            if [ "$tick" -eq 30 ]; then
                grep -F "/armsx2_libretro.so" "/proc/$job/maps" >>"$out/settings.log" || true
            fi
            if [ -n "$sampler" ] && [ "$tick" -ge 30 ]; then
                # Capture thread names and JIT ranges before the core is unloaded.
                if [ ! -f "$run/live.threads" ] && grep -q '^armtime 420 ' "$out/front.log"; then
                    cat "/proc/$job/maps" >"$run/live.maps" || true
                    for task in /proc/"$job"/task/*; do
                        if read -r name <"$task/comm"; then
                            printf '%s %s\n' "${task##*/}" "$name"
                        fi
                    done >"$run/live.threads"
                fi
            fi
            peak=$(awk '/VmHWM/{print $2}' "/proc/$job/status" 2>/dev/null || true)
            echo "$((tick / 10)) $kb $peak" >>"$out/ram.log"
            if [ "${RGDS_ARM_MEMORY_STATS:-0}" = 1 ] && [ $((tick % 50)) -eq 0 ]; then
                # Keep the memory guard alive even if the process exits during collection.
                read -r stamp rest </proc/uptime
                awk -v t="$stamp" -v free="$kb" '
                    /^Rss:/ {rss=$2}
                    /^Pss:/ {pss=$2}
                    /^Anonymous:/ {anon=$2}
                    /^AnonHugePages:/ {huge=$2}
                    END {if (rss && pss && anon != "" && huge != "")
                        print t, free, rss, pss, anon, huge}
                ' "/proc/$job/smaps_rollup" >>"$out/memory.log" 2>/dev/null || true
            fi
        fi
        if [ "$kb" -lt 170000 ] || [ "$tick" -ge 4700 ]; then
            echo "Stopped at $kb KiB available after $tick checks" >&2
            kill -TERM "$job" 2>/dev/null || exit 0
            sleep 1
            kill -KILL "$job" 2>/dev/null || true
            break
        fi
        tick=$((tick + 1))
        sleep 0.1
    done
) &
guard=$!
result=0
wait "$job" || result=$?
job=
if [ -n "$sampler" ]; then
    for f in perf.origin perf.samples "$extra" live.maps live.threads; do
        [ -s "$run/$f" ] || { echo "Missing profile output $f" >&2; result=1; }
    done
fi
if [ -n "$scale_edit" ]; then
    grep -Fq "ARMSX2 adapter: using INI scale $RGDS_ARM_TEST_SCALE" "$out/front.log" || result=1
fi
if [ "${RGDS_ARM_POST_SHOT:-0}" = 1 ] && [ -n "${RGDS_ARM_LOAD:-}" ]; then
    [ -s "$RGDS_PLAY_SHOTS/1082.bmp" ] || result=1
fi
if [ "$threaded" = 1 ]; then
    grep -q "IOP thread: started in Threaded mode" "$out/front.log" || result=1
fi
case "${RGDS_ARM_STORAGE:-direct}" in
    source-*)
        # The adapter could load the stock core from the fallback directory.
        awk -v path="$variant" '$2 ~ /^r.x/ && $NF == path {found=1} END {exit !found}' "$out/settings.log" || {
            echo "Could not verify mapped core $variant" >&2
            result=1
        } ;;
esac
if [ "$pace" != game ]; then
    grep -q "Found 1 cheats in .*SLUS-20552_248E6126.pnach" "$out/front.log" || { echo "Frame target patch not applied" >&2; result=1; }
fi
if [ "${RGDS_ARM_PRESENT_STATS:-0}" = 1 ]; then
    grep -q '^armpresent 0 ' "$out/front.log" || result=1
fi
if [ "${RGDS_ARM_PIN_EE:-0}" != 0 ]; then
    # An older adapter or a runtime placement decision can defeat the trial.
    awk -v separate="${RGDS_ARM_PIN_EE}" '
        $1=="armsched" && $2>=420 && $2<=1080 {
            if ($7=="CPU" && $8=="Thread") {
                if ($4!=8 || $2!=420+60*seen) bad=1
                seen++
            } else if (separate=="separate" && $4>=8) bad=1
        }
        END {exit (bad || seen!=12)}
    ' "$out/front.log" || result=1
fi
if [ "$result" = 0 ] && [ -n "${RGDS_ARM_STATE_AT:-}" ]; then
    grep -q "^armstate .* $RGDS_ARM_STATE_AT ok$" "$out/front.log" || result=1
    grep -q "^armtime $RGDS_PLAY_QUIT_AT " "$out/front.log" || result=1
fi
exit "$result"
