# kpack.sh OUT: the release's root filesystem plus this kernel's modules, its kernel and device trees, checked against the release
set -e
OUT=$1; O=/home/andreasrein.guest/own-os/output/rgds-os; H=$O/host/bin; W=/mnt/akernel; L=$W/linux/arch/arm64/boot
V=$(cat $W/linux/include/config/kernel.release); echo "kernel $V"
mkdir -p $OUT; rm -rf $W/root
unsquashfs -q -n -d $W/root $O/images/rootfs.squashfs > /dev/null
rm -f $W/out/lib/modules/$V/build $W/out/lib/modules/$V/source; cp -a $W/out/lib/modules/$V $W/root/lib/modules/; chown -R 0:0 $W/root/lib/modules/$V
$H/depmod -b $W/root $V
mksquashfs $W/root $W/rootfs.squashfs -noappend -quiet -no-progress -comp lz4 -Xhc > /dev/null
$H/lz4 -9 -f --no-frame-crc $L/Image $W/Image.lz4 > /dev/null 2>&1
# checks
list() { unsquashfs -llc $1 | grep '^[-dlcbps]' | grep -v "lib/modules/$V" | awk '{$4="";$5="";print}' | sort; }
list $O/images/rootfs.squashfs > $W/a; list $W/rootfs.squashfs > $W/b; echo "files that differ from the release: $(diff $W/a $W/b | grep -c '^[<>]' || true)"; diff $W/a $W/b | head -5 || true
echo "drivers: release $(find $W/root/lib/modules/7.2.7-rgds -name '*.ko' | wc -l), trial $(find $W/root/lib/modules/$V -name '*.ko' | wc -l)"
for k in $(cd $W/root/lib/modules/7.2.7-rgds && find . -name '*.ko'); do [ -f $W/root/lib/modules/$V/$k ] || echo "MISSING $k"; done
for d in rk3568-anbernic-rg-ds rk3568-anbernic-rg-ds-plus; do cmp $L/dts/rockchip/$d.dtb $O/images/$d.dtb && echo "$d.dtb same as the release"; cp $L/dts/rockchip/$d.dtb $OUT/; done
s=$(stat -c %s $W/rootfs.squashfs); echo "rootfs $((s/1048576)) MiB of 768; kernel $(stat -c %s $W/Image.lz4) bytes, release $(stat -c %s $O/images/Image.lz4)"; [ $s -lt 805306368 ]
$H/lz4 -dc $W/Image.lz4 | cmp - $L/Image && echo "kernel unpacks correctly"
cp $W/rootfs.squashfs $W/Image.lz4 $OUT/; cp $O/images/extlinux.conf $O/images/u-boot-rockchip.bin $OUT/; cp $W/linux/.config $OUT/config
( cd $O/build/linux-custom && sha256sum .config arch/arm64/boot/Image ) | cut -c1-16; cut -c1-16 $W/release.sha
