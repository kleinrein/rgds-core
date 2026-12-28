#!/bin/sh
# pack.sh DIR: Android's image (fetch.py) as one read-only file and an empty data disk, for a card that is exFAT
set -e
cd "$1"
gzip -dc layers/01.tar | mksquashfs - system.squashfs -tar -noappend -comp lz4 -Xhc -quiet -no-progress
truncate -s 768M data.ext4
mkfs.ext4 -q -F -m0 -E lazy_itable_init=0 data.ext4
ls -la system.squashfs data.ext4
