#!/bin/bash
# boot.sh LIMIT NAME [prop=value...]: start redroid under a memory limit; own namespaces, VM kernel settings read-only
L=$1; N=$2; shift 2
A=/mnt/android; R=$A/root; C=/sys/fs/cgroup/android-$N
rm -f $A/deb/extra.deb
if ! grep -q '^binder_linux' /proc/modules; then ko=$(find $A/deb -name 'binder_linux.ko*' | head -1); insmod $ko || exit 1; fi
mkdir -p $C $A/data-$N; echo $L > $C/memory.max; echo 0 > $C/memory.swap.max
echo $$ > $C/cgroup.procs
export R N A
exec unshare --pid --fork --kill-child --mount --uts --ipc --net --cgroup bash -c '
set -e
mount --make-rprivate /
mount --bind $R $R; mount --bind $A/data-$N $R/data
mkdir -p $R/dev $R/proc $R/sys
mount -t tmpfs -o mode=755,nosuid tmpfs $R/dev
while read n a b; do mknod -m 666 $R/dev/$n c $a $b; done <<< "null 1 3
zero 1 5
full 1 7
random 1 8
urandom 1 9
tty 5 0"
mkdir $R/dev/pts $R/dev/shm; mount -t devpts -o newinstance,ptmxmode=666,mode=620,gid=5 devpts $R/dev/pts; ln -s pts/ptmx $R/dev/ptmx
mount -t proc proc $R/proc
mount --bind $R/proc/sys $R/proc/sys; mount -o remount,bind,ro $R/proc/sys
mount --bind /dev/null $R/proc/sysrq-trigger
mount -t sysfs -o ro sysfs $R/sys; mount -t cgroup2 cgroup2 $R/sys/fs/cgroup
ip link set lo up
cd $R; mkdir -p .old
exec python3 -c "
import ctypes,os,sys
c=ctypes.CDLL(None,use_errno=True)
def ok(r):
    if r: raise OSError(ctypes.get_errno(),os.strerror(ctypes.get_errno()))
ok(c.pivot_root(b\".\",b\".old\")); os.chdir(\"/\"); ok(c.umount2(b\"/.old\",2))
os.execve(\"/init\",[\"/init\"]+sys.argv[1:],{\"PATH\":\"/system/bin\"})
" "$@"' x qemu=1 androidboot.hardware=redroid androidboot.use_memfd=1 androidboot.redroid_gpu_mode=guest androidboot.redroid_width=1024 androidboot.redroid_height=768 androidboot.redroid_dpi=200 androidboot.redroid_fps=30 "$@"
