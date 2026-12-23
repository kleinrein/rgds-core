#!/usr/bin/env python3
"""Build cheats.db, the 3DS engine's built-in cheat codes, from a checkout of the Sharkive list.

  build_cheats.py CHECKOUT OUTPUT      OUTPUT is cheats.db; the list's licence goes beside it as cheats.LICENSE

CHECKOUT is https://github.com/FlagBrew/Sharkive at COMMIT, cloned by hand: nothing is downloaded here. Needs `zstd`.

cheats.db, little endian: "RGC1", u32 count, count times {u64 title, u32 offset, u32 packed, u32 raw} sorted by title,
then one zstd frame of UTF-8 text per title in the Gateway text form (rgds_cheats.h). The engine (rgds_cheats.c) reads
one title of it. A cheat it cannot run stays in the list and is shown as such.
"""
import argparse
from collections import Counter
from pathlib import Path
import re
import struct
import subprocess
import sys

COMMIT = 'aeab5fd3b001ed22c013efd1a02b092575d825ed'
SOURCE = 'https://github.com/FlagBrew/Sharkive'
LICENCE = 'GNU GENERAL PUBLIC LICENSE'
TEXT_MAX = 1 << 20  # TEXT_MAX and CHEATS_MAX in rgds_cheats.c
CHEATS_MAX = 2000
PATCH_MAX = 4096
CODE = re.compile(r'([0-9A-Fa-f]{8})[ \t]+([0-9A-Fa-f]{8})')


def fault(lines):
    """Why the engine cannot run these code lines (can_run in rgds_cheats.c), or None."""
    code = [CODE.fullmatch(line) for line in lines]
    if not all(code):
        return 'a line that is no code'
    code = [(int(m[1], 16), int(m[2], 16)) for m in code]
    at = 0
    while at < len(code):
        a, b = code[at]
        kind, low = a >> 28, a & 0xffffff
        at += 1
        if kind == 0xf:
            return 'F codes'
        if kind == 0xc and a != 0xc0000000:
            return 'C codes other than C0'
        if kind == 0xd:
            kind = a >> 24 & 15
            if kind == 15:
                return 'DF codes'
            if low > (kind == 14):
                return 'a second register'
            if kind <= 2 and b:
                return 'D0 and D2 with a value'
        elif kind == 0xe:
            at += (b + 7) // 8
            if b > PATCH_MAX or at > len(code):
                return 'a patch without its lines or over 4,096 bytes'
    return None if code else 'no code'


def cheats(text):
    """(name, code lines) of every cheat of a text, as cheat_parse in rgds_cheats.c reads it."""
    found = []
    for line in text.split('\n'):
        line = line.strip()
        if line.startswith('['):
            found.append((line[1:].removesuffix(']'), []))
        elif line and found and line[0] not in '*#':
            found[-1][1].append(line)
    return found


def build(checkout, output):
    texts, skipped, faults, count = {}, [], Counter(), 0
    for path in sorted((checkout / '3ds').glob('*.txt')):
        # only games: an update, a demo or a system title is never what the engine asks for
        if not re.fullmatch('00040000[0-9A-F]{8}', path.stem):
            skipped.append(path.name)
            continue
        text = '\n'.join(path.read_bytes().decode('utf-8-sig').splitlines()) + '\n'
        found = cheats(text)
        if not found or len(found) > CHEATS_MAX or len(text.encode()) > TEXT_MAX:
            raise SystemExit(f'{path}: {len(found)} cheats in {len(text)} characters')
        texts[int(path.stem, 16)] = text.encode()
        count += len(found)
        faults.update(why for _, lines in found if (why := fault(lines)))
    if not texts:
        raise SystemExit(f'{checkout}: no cheat lists in 3ds/')
    licence = (checkout / 'LICENSE').read_text()
    if LICENCE not in licence or 'Version 3' not in licence:
        raise SystemExit(f'{checkout}/LICENSE is not the GPL version 3')

    index, body = b'', b''
    start = 8 + 20 * len(texts)
    for title, raw in sorted(texts.items()):
        packed = subprocess.run(['zstd', '-19', '-q', '-c'], input=raw, stdout=subprocess.PIPE, check=True).stdout
        index += struct.pack('<QIII', title, start + len(body), len(packed), len(raw))
        body += packed
    output.write_bytes(b'RGC1' + struct.pack('<I', len(texts)) + index + body)
    output.with_name('cheats.LICENSE').write_text(f'cheats.db is made from {SOURCE} at commit {COMMIT}.\n\n{licence}')
    print(
        f'{output}: {output.stat().st_size} bytes, {len(texts)} titles, {count} cheats, {sum(faults.values())} unusable'
    )
    for why, n in faults.most_common():
        print(f'  {n} unusable: {why}')
    if skipped:
        print(f'  {len(skipped)} lists left out, not of a game: {" ".join(skipped)}')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('checkout', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    head = subprocess.run(['git', '-C', str(args.checkout), 'rev-parse', 'HEAD'], stdout=subprocess.PIPE, text=True)
    if head.stdout.strip() != COMMIT:
        sys.exit(f'{args.checkout} is not a checkout of {SOURCE} at {COMMIT}')
    build(args.checkout, args.output)


if __name__ == '__main__':
    main()
