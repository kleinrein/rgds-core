#!/bin/bash
# Builds eden-cli in the rgds-image VM: 4 low-priority jobs. Stops itself when the Mac has under
# 5 GB free or the VM under 400 MB, because a full disk has broken this shared VM before.
T=${EDEN_WORK:?the folder with src, build and py}
export PYTHONPATH=$T/py PATH=$T/py/bin:$PATH
setsid nice -n 15 ionice -c3 cmake --build $T/build --target yuzu-cmd -j${JOBS:-4} -- -k ${KEEP:-400} > $T/build.log 2>&1 &
job=$!
while kill -0 $job 2>/dev/null; do
  mac=$(df --output=avail -m $T | tail -1); vm=$(df --output=avail -m / | tail -1); mem=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo)
  if [ "$mac" -lt ${MINMAC:-5000} ] || [ "$vm" -lt 400 ] || [ "$mem" -lt 500 ]; then
    echo "STOPPED: mac=${mac}MB vm=${vm}MB mem=${mem}MB" | tee -a $T/build.log
    kill -- -$job; exit 3
  fi
  sleep 5
done
wait $job; code=$?; echo "build exit $code" | tee -a $T/build.log; exit $code
