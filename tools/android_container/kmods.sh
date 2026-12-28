#!/bin/sh
# kmods.sh CONFIG OUT: in the VM, build only the extra netfilter modules for the trial kernel CONFIG belongs to.
# Needs no kernel build: a trimmed copy of the source in memory, modules_prepare, and an outside module folder.
set -e
O=/home/andreasrein.guest/own-os/output/rgds-os; S=$O/build/linux-custom; H=$O/host; W=/mnt/kmods
export PATH=$H/bin:$PATH
mkdir -p $W; mountpoint -q $W || mount -t tmpfs -o size=1500m tmpfs $W
trap 'cd /; umount $W; rmdir $W' EXIT
mkdir $W/linux $W/lib $W/mod
# every Kconfig and Makefile, but C files only where the preparation needs them
(cd $S; { find . \( -name 'Kconfig*' -o -name 'Makefile*' -o -name 'Kbuild*' \) -type f; find include scripts tools/include tools/lib tools/build tools/objtool tools/scripts arch/arm64 kernel lib/vdso arch/x86/entry/syscalls init security/selinux/include -type f ! -name '*.o' ! -name '*.cmd' ! -name '*.a' ! -name '*.dtb' ! -name '*.ko'; ls localversion* 2>/dev/null || true; } | sort -u | tar -cf - -T -) | tar -xf - -C $W/linux
for l in $H/lib/libcrypto* $H/lib/libssl* $H/lib/libelf* $H/lib/libz.*; do ln -sf $l $W/lib/; done
cd $W/linux; grep -rlE 'CONFIG_NETFILTER_NETLINK(_LOG)?\b|CONFIG_NETFILTER_XT_(TARGET_NFLOG|MATCH_POLICY|MATCH_LIMIT)' include arch/arm64/include | sed 's/^/header that depends on them: /'
cp "$1" .config
./scripts/config -m NETFILTER_NETLINK -m NETFILTER_NETLINK_LOG -m NETFILTER_XT_TARGET_NFLOG -m NETFILTER_XT_MATCH_POLICY -m NETFILTER_XT_MATCH_LIMIT
m() { make -s ARCH=arm64 CROSS_COMPILE=$H/bin/aarch64-buildroot-linux-gnu- HOSTPKG_CONFIG=false HOSTCC="gcc -O2 -I$H/include -L$W/lib -Wl,-rpath,$H/lib" "$@"; }
m olddefconfig; echo "== changed against the trial kernel"; ./scripts/diffconfig "$1" .config
m -j6 modules_prepare
for f in nfnetlink nfnetlink_log xt_NFLOG xt_policy xt_limit; do cp $S/net/netfilter/$f.c $W/mod/; echo "obj-m += $f.o"; done > $W/mod/Kbuild
m -j6 M=$W/mod KBUILD_MODPOST_WARN=1 modules > $W/mod.log 2>&1 || { cat $W/mod.log; exit 1; }
mkdir -p "$2"; for f in $W/mod/*.ko; do $H/bin/aarch64-buildroot-linux-gnu-strip --strip-debug -o "$2/$(basename $f)" $f; done
for f in "$2"/*.ko; do $H/bin/aarch64-buildroot-linux-gnu-nm -u $f; done | awk '{print $2}' | sort -u > "$2/needs.txt"
grep -c NETFILTER_NETLINK $S/net/netfilter/core.c $S/net/netfilter/nf_log.c $S/net/netfilter/Makefile || true; sed -n '/config NETFILTER_NETLINK$/,/help/p' $S/net/netfilter/Kconfig
strings "$2/nfnetlink.ko" | grep vermagic; ls -la "$2"
