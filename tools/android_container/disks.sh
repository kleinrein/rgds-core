#!/bin/sh
# disks.sh OUT: the two empty ext4 disks runtime/android.py starts from (the handheld has no mkfs.ext4). Their
# bookkeeping lies at the front, so only that part is kept, compressed; the rest of each file is zeros. Run on Linux.
set -e
for d in system:1900 data:2048; do
    n=${d%%:*}; t=$(mktemp); truncate -s "${d##*:}M" "$t"
    mke2fs -t ext4 -q -F -m0 -O '^has_journal,^resize_inode,^metadata_csum,sparse_super2' \
        -E num_backup_sb=0,packed_meta_blocks=1,lazy_itable_init=1,nodiscard "$t"
    python3 - "$t" "$1/$n.ext4.gz" <<'P'
import gzip, sys
end = at = 0
with open(sys.argv[1], 'rb') as disk:
    while block := disk.read(1 << 16):
        at += len(block)
        if block.strip(b'\0'):
            end = at
    disk.seek(0)
    with open(sys.argv[2], 'wb') as out, gzip.GzipFile('', 'wb', 9, out, 0) as packed:
        packed.write(disk.read(end))
print(sys.argv[2], end >> 10, 'KB kept')
P
    e2fsck -fn "$t" > /dev/null; rm "$t"
done
