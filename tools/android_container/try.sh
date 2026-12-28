#!/bin/sh
# On the handheld, Android running: try.sh PACKAGE/ACTIVITY OUT.png ["X Y" to tap]   start, measure 9 s of frames, picture
D=$(dirname "$0"); inside() { timeout "$1" python3 "$D/inside.py" "$2"; }
echo "100M swappiness=200" > /run/android/cg/android/memory.reclaim 2>/dev/null
inside 50 "start lmkd; pidof ${1%%/*} > /dev/null || am start -n $1 > /dev/null; sleep 5; [ -n '$3' ] && { input tap $3; sleep 3; }
L=\$(dumpsys SurfaceFlinger --list | grep -E '^(SurfaceView\[)?${1%%/*}/' | grep -v Background | sort | head -1); echo \"layer \$L\"
rm -f /data/local/tmp/t; for n in 1 2 3 4 5 6; do dumpsys SurfaceFlinger --latency \"\$L\" | awk 'NR>1 && \$2>0 && \$2<9e18 {print \$2}' >> /data/local/tmp/t; sleep 1.2; done
# the last 128 frames are read every 1.2 s: each frame counts once, against the clock from first to last reading
sort -un /data/local/tmp/t | awk '{t[++c]=\$1} END{s=t[c]-5.5e9; for(i=2;i<=c;i++) if(t[i-1]>=s){n++; d=(t[i]-t[i-1])/1e6; if(d>m)m=d; if(d>25)o++} if(n) printf \"%.1f fps over 5.5 s, longest %.0f ms, over 25 ms: %d of %d, last frame at %.1f s\n\",n/5.5,m,o,n,t[c]/1e9; else print \"no frames\"}'; cut -d' ' -f1 /proc/uptime
screencap -p /data/local/tmp/shot.png; logcat -d -t 200 | grep -c epoll_wait"
a=$(awk '{print $14+$15+$16+$17}' /run/android/cg/android/cpu.stat 2>/dev/null; sed -n 's/^usage_usec //p' /run/android/cg/android/cpu.stat); sleep 3; b=$(sed -n 's/^usage_usec //p' /run/android/cg/android/cpu.stat)
echo "Android uses $((($(echo $b) - $(echo $a | awk '{print $NF}')) / 30000))% of one core"
mv /run/android/data/local/tmp/shot.png "$2"; python3 "$D/inside.py" --memory
echo "$(cat /sys/class/thermal/thermal_zone0/temp) mC, GPU $(cat /sys/class/devfreq/*gpu/cur_freq), menu $(pidof rgds-launcher)"
