cd /mnt/akernel/linux; H=/home/andreasrein.guest/own-os/output/rgds-os/host; export PATH=$H/bin:$PATH
M="make -s ARCH=arm64 CROSS_COMPILE=$H/bin/aarch64-buildroot-linux-gnu- INSTALL_MOD_STRIP=1"
mkdir -p /mnt/akernel/hostlib; for l in $H/lib/libcrypto* $H/lib/libssl* $H/lib/libelf* $H/lib/libz.*; do ln -sf $l /mnt/akernel/hostlib/; done
m() { $M HOSTPKG_CONFIG=false HOSTCC="gcc -O2 -I$H/include -L/mnt/akernel/hostlib -Wl,-rpath,$H/lib" "$@"; }

./scripts/kconfig/merge_config.sh -m .config "$1" > ../merge.log 2>&1 && m olddefconfig 2>&1 | tail -3
echo "== asked for but not set"; grep -E '^CONFIG' "$1" | while read l; do grep -qxF "$l" .config || echo "$l"; done
echo "== turned off or changed from the release"; ./scripts/diffconfig ../release.config .config | grep -vE '^\+' 
echo "== added: $(./scripts/diffconfig ../release.config .config | grep -cE '^\+.*[ym]$')"
[ "$2" = build ] || exit 0
m clean; start=$(date +%s)
m -j6 Image modules dtbs && m INSTALL_MOD_PATH=/mnt/akernel/out modules_install && echo "BUILD OK $(($(date +%s)-start)) s" || echo "BUILD FAILED"
