#!/bin/sh
# boost_trial.sh OUT ARM SECS [COOL_C]: Mario Kart DS 2x from a copied state, replaying $D/idle.rec, one clock arm.
# Needs session_hold.sh on, /data/rgds/perf-boost (a data copy), $D/run.sh from mkrun.py and flips.py in $D.
# ARM: balanced | boost | boosthot | perf. Data copy only (/data/rgds/perf-boost), autosave off.
OUT=$1 ARM=$2 SECS=$3 COOL=${4:-50}
[ -e /run/rgds/dsab-hold ] || { echo "no hold" >&2; exit 1; }
CPU=/sys/devices/system/cpu/cpufreq/policy0
GPU=/sys/class/devfreq/fde60000.gpu
Z0=/sys/class/thermal/thermal_zone0 Z1=/sys/class/thermal/thermal_zone1
D=/run/rgds/dsab
trips() { for z in $Z0 $Z1; do echo $2 > $z/trip_point_1_temp; echo $1 > $z/trip_point_0_temp; done; }
trips_down() { for z in $Z0 $Z1; do echo $1 > $z/trip_point_0_temp; echo $2 > $z/trip_point_1_temp; done; }
balanced() {
    echo 408000 > $CPU/scaling_min_freq; echo 1608000 > $CPU/scaling_max_freq; echo 1104000 > $CPU/scaling_min_freq
    echo schedutil > $CPU/scaling_governor
    echo 200000000 > $GPU/min_freq; echo 800000000 > $GPU/max_freq; echo 400000000 > $GPU/min_freq
    echo simple_ondemand > $GPU/governor
    trips_down 70000 75000
}
balanced
# cool down on Balanced clocks with nothing running
while [ $(cat $Z0/temp) -gt $((COOL * 1000)) ]; do sleep 5; done
case $ARM in
balanced) ;;
boost) echo 1992000 > $CPU/scaling_max_freq; echo 800000000 > $GPU/min_freq ;;
boosthot) echo 1992000 > $CPU/scaling_max_freq; echo 800000000 > $GPU/min_freq; trips 75000 80000 ;;
perf) echo 1992000 > $CPU/scaling_max_freq; echo 1992000 > $CPU/scaling_min_freq; echo performance > $CPU/scaling_governor
      echo 800000000 > $GPU/min_freq; echo performance > $GPU/governor; trips 80000 85000 ;;
gpuonly) echo 800000000 > $GPU/min_freq ;;
cpuonly) echo 1992000 > $CPU/scaling_max_freq ;;
esac
STATS=$D/stats-$$.ini
rm -f $STATS
EXTRA_ARGS="--load-state /data/rgds/perf-boost/emulators/rgds-experimental/states/AMCE.auto.dss --replay $D/idle.rec --stats-from 600" sh $D/run.sh DS_CADENCE_LOG=$D/cad-$ARM.log $TRIAL_ENV DS_FRAME_STATS=1 RGDS_AUTOSAVE=0 RGDS_FPS=1 RGDS_FRAME_STATS=$STATS > $D/engine-$ARM.log 2>&1 &
PID=$!
T0=$(cat $Z0/temp)
n=0 cs=0 gs=0 ms=0 tmax=0 c1=0 g8=0
while [ $n -lt $SECS ] && kill -0 $PID 2>/dev/null; do
    sleep 1; n=$((n + 1))
    c=$(cat $CPU/scaling_cur_freq) g=$(cat $GPU/cur_freq) t=$(cat $Z0/temp) m=$(cat /sys/class/power_supply/battery/current_avg)
    cs=$((cs + c / 1000)); gs=$((gs + g / 1000000)); ms=$((ms + m / 1000))
    [ $t -gt $tmax ] && tmax=$t
    [ $c -lt 1992000 ] || c1=$((c1 + 1))
    [ $g -lt 800000000 ] || g8=$((g8 + 1))
    # the first 10 s are the state load and the ramp: a second stats copy marks where the measured window starts
    [ $n -eq 10 ] && cp $STATS $STATS.at10 2>/dev/null
done
kill $PID 2>/dev/null; sleep 2; kill -9 $PID 2>/dev/null
L=$D/engine-$ARM.log
echo "$ARM secs=$n t0=$((T0/100))e-1 tmax=$((tmax/100))e-1 cpu_avg=$((cs / n)) gpu_avg=$((gs / n)) cpu1992_s=$c1 gpu800_s=$g8 mA=$((ms / n))" | tee -a $OUT
python3 $D/flips.py $D/cad-$ARM.log 10 | sed "s/^/    /" | tee -a $OUT
grep -E "^frame ms|^rewind" $L | sed "s/^/    /" | tee -a $OUT
rm -f $STATS $STATS.at10 $D/cad-$ARM.log
balanced
