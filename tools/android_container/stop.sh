C=/sys/fs/cgroup/android-$1; echo 1 > $C/cgroup.kill 2>/dev/null; sleep 1; find $C -depth -type d -exec rmdir {} \; 2>/dev/null; [ -d $C ] && echo "still there" || echo "stopped $1"
