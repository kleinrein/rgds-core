#!/bin/bash
# Switch games for RG DS Core (src/runtime/plan_impl.hpp switch_plan): run.sh GAME. The runner gives the profile's
# folder as HOME, the SD card, the picture's size and the panels.
E=$(cd "$(dirname "$0")" && pwd)
[ -x $E/eden-panels ] || { echo "no engine in $E"; exit 1; }
mkdir -p "$HOME/config/eden" "$HOME/share" "$HOME/cache" "$HOME/log" || exit 1
esc() { printf '%s' "$1" | sed 's/[&#\\]/\\&/g'; }
# Made at every start, so an old copy cannot linger
sed -e "s#@SHARE@#$(esc "$HOME/share")#g; s#@CARD@#$(esc "${RGDS_SWITCH_CARD:-$HOME/sdmc}")#; s#@SIZE@#${RGDS_SWITCH_SIZE:-1}#" \
    "$E/base.ini" > "$HOME/config/eden/sdl2-config.ini"
export XDG_CONFIG_HOME="$HOME/config" XDG_DATA_HOME="$HOME/share" XDG_CACHE_HOME="$HOME/cache"
export LD_LIBRARY_PATH=$E/lib SDL_VIDEODRIVER=dummy EDEN_HEADLESS=1
export EDEN_PANELS=${RGDS_PANEL_WIDTH:-640}x${RGDS_PANEL_HEIGHT:-480} EDEN_PANELS_LOG="$HOME/log" SDL_MAIN_CALLBACK_RATE=waitevent
# Shapes are drawn directly, without three helper jobs each (vk_buffer_cache.cpp, WantsIndexCopy)
export PANVK_DIRECT_INDEXED=1 PANVK_VARYING_SLAB_KB=1024
export VK_ICD_FILENAMES=$E/panfrost.json PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1 MESA_VK_VERSION_OVERRIDE=1.1
[ -f "$HOME/debug.env" ] && . "$HOME/debug.env" # measuring only
# The game runs on 64 KB pages (host_memory.cpp, WantLargePages)
T=/sys/kernel/mm/transparent_hugepage
[ -w $T/hugepages-64kB/shmem_enabled ] && echo advise > $T/hugepages-64kB/shmem_enabled
[ -w $T/hugepages-2048kB/shmem_enabled ] && echo never > $T/hugepages-2048kB/shmem_enabled
# On 1 GB (RG DS Plus) Eden's idle start-up memory (~500 MB) leaves nothing for the Menu, and the host never swaps by
# itself (vm.swappiness 0): the engine gets its own memory group, whose cold pages go to zram. The limits are hard: a
# game that needs more is closed alone (exit 137). Without them it froze the whole Plus (NX VR, 2026-12-27).
if [ "$(awk '/^MemTotal/{print int($2/1024)}' /proc/meminfo)" -lt 1500 ]; then
  C=/run/switch-cg; mkdir -p $C; mountpoint -q $C || mount -t cgroup2 none $C
  G=$C/switch; echo +memory > $C/cgroup.subtree_control; mkdir -p $G
  if echo 620M > $G/memory.max && echo 380M > $G/memory.swap.max && echo 540M > $G/memory.high; then
    echo 1 > $G/memory.oom.group; echo $$ > $G/cgroup.procs
    ( echo 0 > $C/cgroup.procs # not in the group itself; full=0
      while kill -0 $$; do
        read -r now < $G/memory.current
        [ $now -gt 471859200 ] && echo "48M swappiness=200" > $G/memory.reclaim
        # At both limits for 6 s: it does not fit, and would stand still on a black screen
        read -r swapped < $G/memory.swap.current
        [ $now -gt 555745280 ] && [ $swapped -gt 387973120 ] && full=$((full + 1)) || full=0
        [ $full -ge 20 ] && { echo "run.sh: this game needs more memory than there is" >> "$HOME/log/eden.log"; kill -9 $$; }
        sleep 0.3
      done ) > /dev/null 2>&1 &
  fi
fi
ulimit -n 4096
exec $E/eden-panels "$1" > "$HOME/log/eden.log" 2>&1
