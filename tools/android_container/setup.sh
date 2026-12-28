set -e
cd "$1"
truncate -s 5G android.ext4; mkfs.ext4 -q -F -m0 android.ext4
mkdir -p /mnt/android; mount -o loop android.ext4 /mnt/android; mkdir -p /mnt/android/root /mnt/android/deb
( tar --numeric-owner --xattrs --xattrs-include='*' -xzpf layers/01.tar -C /mnt/android/root; echo unpacked ) &
K=$(uname -r)
( cd /mnt/android/deb && curl -sS -o extra.deb "http://ports.ubuntu.com/ubuntu-ports/pool/main/l/linux/linux-modules-extra-${K}_6.8.0-149.149_arm64.deb" &&
  echo "cf3edfaa6f8cd82a3a939a14c102a14cc162d918a5f8084ea8a681d250095a845f11dd4a9f463bb8a649f2fb535a4d621cbb666c930ddc6e74084d30a6fb39ab  extra.deb" | sha512sum -c &&
  dpkg-deb --fsys-tarfile extra.deb | tar -xf - --wildcards '*binder_linux*' '*ashmem*' 2>/dev/null; find . -name '*.ko*'; rm -f extra.deb )
wait; du -sm /mnt/android/root; ls /mnt/android/root
