set -e
O=/home/andreasrein.guest/own-os/output/rgds-os; S=$O/build/linux-custom
du -sm $S | cut -f1; ls -la --time-style=long-iso $S/.config $S/arch/arm64/boot/Image; ls -a $S | grep stamp | tr '\n' ' '; echo
truncate -s 8G $1/kernel.ext4; mkfs.ext4 -q -F -m0 $1/kernel.ext4; mkdir -p /mnt/akernel; mount -o loop $1/kernel.ext4 /mnt/akernel
cp -a $S /mnt/akernel/linux; mkdir /mnt/akernel/out; chown -R --reference=$S /mnt/akernel/out; chown --reference=$S /mnt/akernel
df -h /mnt/akernel | tail -1; ls $O/host/bin | grep -E 'linux-gnu-gcc$|ccache|kmod|depmod|lz4$'
sha256sum $S/.config $S/arch/arm64/boot/Image > /mnt/akernel/release.sha; cat /mnt/akernel/release.sha
grep -hE 'CONFIG_LOCALVERSION|CONFIG_CC_VERSION|CONFIG_LTO_|CONFIG_MODVERSIONS|CONFIG_MODULE_SIG|TRIM_UNUSED' $S/.config
find $O/target/lib/modules -name '*.ko*' | wc -l; ls $O/target/lib/modules
