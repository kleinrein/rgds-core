#!/bin/bash
# watch.sh NAME SECONDS: wait for boot, then report memory (Android moves its processes into child cgroups)
N=$1; C=/sys/fs/cgroup/android-$N
find_init() { for p in $(cat $(find $C -name cgroup.procs) 2>/dev/null); do [ "$(awk '/^NSpid/{print $3 $4}' /proc/$p/status 2>/dev/null)" = 1 ] && echo $p && return; done; }
for i in $(seq $(($2*2))); do
  [ $i -gt 6 ] && grep -q 'populated 0' $C/cgroup.events && { echo 'Android is not running'; exit 1; }
  I=$(find_init)
  [ -n "$I" ] && b=$(nsenter -t $I -m -p -n -i -u /system/bin/getprop sys.boot_completed 2>/dev/null) && [ "$b" = 1 ] && break; sleep 0.5
done
[ -n "$I" ] && echo "init=$I booted=${b:-no} up $(ps -o etimes= -p $I) s"; echo $I > /tmp/android-init
for t in 0 ${3:-10}; do sleep $t; echo "current $(($(cat $C/memory.current)/1048576)) MB peak $(($(cat $C/memory.peak)/1048576)) MB procs $(cat $(find $C -name cgroup.procs) | wc -l)"; awk '/^(anon|file|shmem|kernel|slab|file_mapped|inactive_file|active_file) /{printf "%s %d MB; ",$1,$2/1048576}END{print ""}' $C/memory.stat; done
tr '\n' ' ' < $C/memory.events; echo; grep -E 'some|full' $C/memory.pressure
