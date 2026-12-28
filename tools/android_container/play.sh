#!/bin/bash
# play.sh NAME PKG/ACTIVITY OUT: open an app in the running container, tap once, record memory and frames
N=$1; I=$(cat /tmp/android-init); X=/mnt/android/data-$N; C=/sys/fs/cgroup/android-$N; P=${2%%/*}
A="nsenter -t $I -m -p -n -i -u /system/bin/env PATH=/system/bin"
$A am start -W -n $2 | grep -E 'Status|TotalTime|Error'; sleep 3; $A input tap 512 384; sleep 4
for lim in $4; do
  echo $lim > $C/memory.max; sleep 4
  f() { $A dumpsys SurfaceFlinger --latency "$($A dumpsys SurfaceFlinger --list | tr -d '\r' | grep -E "^SurfaceView.*$P|^$P" | tail -1)" 2>/dev/null | awk 'NR>1&&$2>0&&$2<9e18{if(!a)a=$2;b=$2;n++}END{if(n>1)printf "%.1f fps\n",(n-1)*1e9/(b-a)}'; }
  g=$($A pidof $P); echo "limit $lim: total $(($(cat $C/memory.current)/1048576)) MB, game $(awk '/^Pss:/{print int($2/1024)}' /proc/$(for q in $(cat $(find $C -name cgroup.procs)); do [ "$(awk '/^NSpid/{print $3}' /proc/$q/status 2>/dev/null)" = "$g" ] && echo $q; done | head -1)/smaps_rollup 2>/dev/null) MB, game pid ${g:-GONE}, $(f)"; awk '/^(anon|file|kernel|shmem) /{printf "%s %d MB; ",$1,$2/1048576}END{print ""}' $C/memory.stat; grep -E 'full' $C/memory.pressure; grep oom_kill $C/memory.events | head -1
done
$A screencap -p /data/local/tmp/s.png; cp $X/local/tmp/s.png $3
