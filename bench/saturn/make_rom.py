#!/usr/bin/env python3
"""A Saturn boot ROM of our own that works both SH-2s, the 68000, the SCSP and both video chips as a game does, for
timing the Saturn core without a BIOS or a game (docs/PLAY_CORES.md#saturn).

  python3 bench/saturn/make_rom.py OUT.bin [SEED|-] [SCENE]

A SEED gives other settings of the video chips, and memory that changes as they draw; - none. SCENE 0 (the default) is
scrolling layers with plain polygons, 1 a picture of textured sprites, 2 sprites on a rotating plane.

Both processors work through the same fixed amount each game frame and leave a checksum of it, so a change to the core
that is faster but wrong shows. In high RAM: 0x06003024 game frames done, 0x06003100 + 4 * (frame & 255) their checksums.
"""
import math
import random
import re
import struct
import sys

HWRAM, IMAGE = 0x06004000, 0x1000

# name: (base, operand kinds); n = Rn at bit 8, m = Rm at bit 4, d = 4-bit displacement, i = 8-bit immediate
OPS = {
    "mov rm,rn": 0x6003, "mov.b @rm,rn": 0x6000, "mov.w @rm,rn": 0x6001, "mov.l @rm,rn": 0x6002,
    "mov.b @rm+,rn": 0x6004, "mov.w @rm+,rn": 0x6005, "mov.l @rm+,rn": 0x6006,
    "mov.b rm,@rn": 0x2000, "mov.w rm,@rn": 0x2001, "mov.l rm,@rn": 0x2002, "mov.l rm,@-rn": 0x2006,
    "mov.b @(r0,rm),rn": 0x000C, "mov.w @(r0,rm),rn": 0x000D, "mov.l @(r0,rm),rn": 0x000E, "mov.l rm,@(r0,rn)": 0x0006,
    "add rm,rn": 0x300C, "sub rm,rn": 0x3008, "and rm,rn": 0x2009, "or rm,rn": 0x200B, "xor rm,rn": 0x200A,
    "tst rm,rn": 0x2008, "cmp/eq rm,rn": 0x3000, "cmp/hs rm,rn": 0x3002, "cmp/ge rm,rn": 0x3003, "cmp/gt rm,rn": 0x3007,
    "mul.l rm,rn": 0x0007, "mac.l @rm+,@rn+": 0x000F, "xtrct rm,rn": 0x200D, "swap.w rm,rn": 0x6009, "extu.b rm,rn": 0x600C,
    "extu.w rm,rn": 0x600D, "exts.w rm,rn": 0x600F, "neg rm,rn": 0x600B, "div1 rm,rn": 0x3004,
    "dt rn": 0x4010, "shll rn": 0x4000, "shlr rn": 0x4001, "shll2 rn": 0x4008, "shlr2 rn": 0x4009, "shll8 rn": 0x4018,
    "shlr8 rn": 0x4019, "shll16 rn": 0x4028, "shlr16 rn": 0x4029, "rotl rn": 0x4004, "rotcl rn": 0x4024,
    "sts macl,rn": 0x001A, "sts mach,rn": 0x000A, "sts.l pr,@-rn": 0x4022, "lds.l @rn+,pr": 0x4026, "ldc rn,sr": 0x400E,
    "jmp @rn": 0x402B, "jsr @rn": 0x400B, "rts": 0x000B, "nop": 0x0009, "clrmac": 0x0028, "div0u": 0x0019
}  # yapf: disable
BRANCH = {"bt": 0x8900, "bf": 0x8B00, "bt/s": 0x8D00, "bf/s": 0x8F00, "bra": 0xA000, "bsr": 0xB000}


def assemble(text, base, known=None):
    items, labels, pool, at = [], dict(known or {}), [], base

    def flush():
        nonlocal at, pool
        if at % 4 and pool:
            items.append((at, "nop"))
            at += 2
        for value, users in pool:
            for user in users:
                user[1] = at
            items.append((at, ("long", value)))
            at += 4
        pool = []

    for raw in text.splitlines():
        line = raw.split(";")[0].strip()
        if not line:
            continue
        if line.endswith(":"):
            labels[line[:-1]] = at
            continue
        if line == ".pool":
            flush()
            continue
        if match := re.fullmatch(r"mov\.l =(\S+),r(\d+)", line):
            use = [int(match[2]), 0]
            for value, users in pool:
                if value == match[1]:
                    users.append(use)
                    break
            else:
                pool.append((match[1], [use]))
            items.append((at, ("literal", use)))
        else:
            items.append((at, line))
        at += 2
    flush()
    out = bytearray(at - base)

    def number(word):
        return labels[word] if word in labels else int(word, 0)

    for where, item in items:
        i = where - base
        if isinstance(item, tuple) and item[0] == "long":
            struct.pack_into(">I", out, i, number(item[1]) & 0xFFFFFFFF)
            continue
        if isinstance(item, tuple):
            register, target = item[1]
            distance = (target - ((where + 4) & ~3)) // 4
            assert 0 <= distance < 256, "literal too far"
            code = 0xD000 | register << 8 | distance
        else:
            code = encode(item, where, number)
        struct.pack_into(">H", out, i, code)
    return bytes(out), labels


def encode(line, where, number):
    name = line.split()[0]
    if name in BRANCH:
        distance = (number(line.split()[1]) - where - 4) // 2
        wide = name in ("bra", "bsr")
        assert -(2048 if wide else 128) <= distance < (2048 if wide else 128), line
        return BRANCH[name] | distance & (0xFFF if wide else 0xFF)
    if match := re.fullmatch(r"(mov|add) #(-?\w+),r(\d+)", line):
        value = int(match[2], 0)
        assert -128 <= value < 128, line
        return (0xE000 if match[1] == "mov" else 0x7000) | int(match[3]) << 8 | value & 0xFF
    if match := re.fullmatch(r"(tst|and) #(\w+),r0", line):
        return (0xC800 if match[1] == "tst" else 0xC900) | int(match[2], 0)
    if match := re.fullmatch(r"mov\.l @\((\d+),r(\d+)\),r(\d+)", line):
        return 0x5000 | int(match[3]) << 8 | int(match[2]) << 4 | int(match[1]) // 4
    if match := re.fullmatch(r"mov\.l r(\d+),@\((\d+),r(\d+)\)", line):
        return 0x1000 | int(match[3]) << 8 | int(match[1]) << 4 | int(match[2]) // 4
    for form, code in OPS.items():
        pattern = re.sub(r"\br([mn])\b", r"r(?P<\1>\\d+)", re.escape(form).replace("\\ ", " "))
        if match := re.fullmatch(pattern, line):
            found = match.groupdict()
            return code | int(found.get("n") or 0) << 8 | int(found.get("m") or 0) << 4
    raise ValueError("no such instruction: " + line)


ROM = """
start:
  mov.l =0xF0,r0
  ldc r0,sr
  mov.l =0xFFFFFFE0,r0      ; BCR1: its top bit tells the slave from the master
  mov.l @r0,r1
  mov.l =0x8000,r2
  tst r2,r1
  bf slave
  mov.l =0x00001000,r4
  mov.l =0x06004000,r5
  mov.l =0x1000,r6
copy:
  mov.l @r4+,r0
  mov.l r0,@r5
  add #4,r5
  dt r6
  bf copy
  mov.l =main,r0
  jmp @r0
  nop
slave:
  mov.l =0x26003000,r1
wait_go:
  mov.l @r1,r0
  tst r0,r0
  bt wait_go
  mov.l =slave_main,r0
  jmp @r0
  nop
.pool
"""

PROGRAM = """
main:
  mov.l =0x06002000,r15
  mov.l =0x06003000,r1      ; the mailbox, and the checksums after it, cleared
  mov.l =0x140,r2
  mov #0,r0
clear:
  mov.l r0,@r1
  add #4,r1
  dt r2
  bf clear
  mov.l =0x06010000,r1      ; 16384 longs of numbers
  mov.l =0x4000,r2
  mov.l =1103515245,r3
  mov.l =12345,r4
  mov.l =0x1234567,r5
fill:
  mul.l r3,r5
  sts macl,r5
  add r4,r5
  mov.l r5,@r1
  add #4,r1
  dt r2
  bf fill
  mov.l =video,r0
  jsr @r0
  nop
  mov.l =sound,r0
  jsr @r0
  nop
  mov.l =0x20100063,r1      ; SMPC: the slave on, when it is done with the sound
smpc:
  mov.b @r1,r0
  tst #1,r0
  bf smpc
  mov #1,r0
  mov.b r0,@r1
  mov.l =0x2010001F,r1
  mov #2,r0
  mov.b r0,@r1
  mov.l =0x26003000,r1
  mov #1,r0
  mov.l r0,@r1
  mov #0,r14                ; the game's frame
frame:
  add #1,r14
  mov.l =0x25F80070,r1      ; the background goes a dot, the level two
  mov.w r14,@r1
  mov r14,r0
  add r0,r0
  add #16,r1
  mov.w r0,@r1
  mov.l =0x25E3F044,r1      ; and the plane that turns two (see rotation() below)
  mov.w r0,@r1
  mov.l =0x20060200,r1      ; so many longs of the VDP2's memory change, each frame elsewhere
  mov.l @r1,r2
  tst r2,r2
  bt unchanged
  mov.l =0x06010000,r3
  mov r14,r0
  mov.l =0x7F,r1
  and r1,r0
  shll8 r0
  shll2 r0
  mov.l =0x25E10000,r1
  add r0,r1
  mov r14,r0
  extu.b r0,r0
  shll2 r0
  add r0,r3
change:
  mov.l @r3+,r0
  mov.l r0,@r1
  add #4,r1
  dt r2
  bf change
unchanged:
  mov.l =0x26003010,r1      ; the slave starts on it
  mov.l r14,@r1
  mov.l =0x06010000,r4
  mov.l =0x06030000,r5
  mov.l =transform,r0
  jsr @r0
  mov r14,r6
  mov r0,r13
  mov.l =0x06020000,r4
  mov.l =bytes,r0
  jsr @r0
  mov r14,r6
  xor r0,r13
  mov.l =0x06030000,r4
  mov.l =0x06050000,r5
  mov.l =blocks,r0
  jsr @r0
  nop
  mov.l =0x06030000,r4
  mov.l =draw,r0
  jsr @r0
  nop
  mov.l =0x26003014,r1      ; and its half is waited for
wait_slave:
  mov.l @r1,r0
  cmp/eq r14,r0
  bf wait_slave
  mov.l =0x26003018,r1
  mov.l @r1,r0
  xor r0,r13
  mov r14,r0
  extu.b r0,r0
  shll2 r0
  mov.l =0x06003100,r1
  mov.l r13,@(r0,r1)
  mov.l =0x06003024,r1
  mov.l r14,@r1
  mov.l =0x25F80004,r1      ; the next picture: out of the blanking and into it again
out:
  mov.w @r1,r0
  tst #8,r0
  bf out
into:
  mov.w @r1,r0
  tst #8,r0
  bt into
  bra frame
  nop
.pool

slave_main:
  mov.l =0x06001800,r15
  mov #0,r14
slave_wait:
  mov.l =0x26003010,r1
again:
  mov.l @r1,r0
  cmp/eq r14,r0
  bt again
  mov r0,r14
  mov.l =0x06014000,r4
  mov.l =0x06040000,r5
  mov.l =transform,r0
  jsr @r0
  mov r14,r6
  mov r0,r13
  mov.l =0x06018000,r4
  mov.l =bytes,r0
  jsr @r0
  mov r14,r6
  xor r0,r13
  mov.l =0x26003018,r1
  mov.l r13,@r1
  mov.l =0x26003014,r1
  mov.l r14,@r1
  bra slave_wait
  nop
.pool

; 640 points through a 3 x 3 matrix, with a divide each: r4 the points, r5 where they go, r6 the frame; r0 a sum
transform:
  mov.l r8,@-r15
  mov.l r9,@-r15
  mov.l r10,@-r15
  mov.l r11,@-r15
  sts.l pr,@-r15
  mov.l =640,r8
  mov #0,r11
  mov r6,r9
  extu.b r9,r9
  shll2 r9
  add r4,r9                 ; the matrix: another nine numbers each frame
point:
  bsr row
  mov r9,r7
  mov.l r0,@r5
  bsr row
  nop
  mov.l r0,@(4,r5)
  bsr row
  nop
  mov.l r0,@(8,r5)
  bsr divide
  mov r0,r2
  mov.l r0,@(12,r5)
  add r0,r11
  rotl r11
  add #16,r5
  dt r8
  bf/s point
  add #12,r4
  mov r11,r0
  lds.l @r15+,pr
  mov.l @r15+,r11
  mov.l @r15+,r10
  mov.l @r15+,r9
  rts
  mov.l @r15+,r8
.pool
row:
  clrmac
  mac.l @r4+,@r7+
  mac.l @r4+,@r7+
  mac.l @r4+,@r7+
  sts mach,r0
  sts macl,r1
  xtrct r0,r1
  mov r1,r0
  rts
  add #-12,r4
divide:                     ; 16 of the SH-2's division steps (what they cost, not a true quotient)
  mov.l =0x7FFF,r3
  and r2,r3
  add #1,r3
  shll16 r3
  mov.l =0xFFFFFF,r1
  mov #16,r10
  div0u
step:
  dt r10
  div1 r3,r1
  rotcl r1
  mov r10,r0
  tst r0,r0
  bf step
  rts
  mov r1,r0
.pool

; 6000 bytes looked up through a table and branched on: r4 the bytes, r6 the frame; r0 a sum
bytes:
  mov.l =6000,r7
  mov.l =0x06010000,r5
  mov r6,r3
look:
  mov.b @r4+,r0
  extu.b r0,r0
  mov.b @(r0,r5),r1
  add r1,r3
  tst #1,r0
  bt even
  shll2 r3
  xor r0,r3
  bra next
  nop
even:
  tst #6,r0
  bf next
  add #7,r3
next:
  rotl r3
  dt r7
  bf look
  rts
  mov r3,r0
.pool

blocks:                     ; 10 KB copied
  mov.l =640,r6
block:
  mov.l @r4+,r0
  mov.l @r4+,r1
  mov.l @r4+,r2
  mov.l @r4+,r3
  mov.l r0,@r5
  mov.l r1,@(4,r5)
  mov.l r2,@(8,r5)
  mov.l r3,@(12,r5)
  dt r6
  bf/s block
  add #16,r5
  rts
  nop
.pool

; 200 polygons for the VDP1 from the points at r4, and the end after them; or sprites, see sprites() below
draw:
  mov.l =0x25C00000,r5
  mov.l =0x20060204,r1
  mov.l @r1,r0
  tst r0,r0
  bf sprites
  mov.l =200,r6
  mov.l =0x007F007F,r7
polygon:
  mov.l =0x00040000,r0
  mov.l r0,@r5
  mov.l =0x00C08000,r0
  mov.l @(12,r4),r1
  mov.l =0x7FFF,r2
  and r2,r1
  or r1,r0
  mov.l r0,@(4,r5)
  mov #0,r0
  mov.l r0,@(8,r5)
  mov.l @r4+,r1
  and r7,r1
  mov.l r1,@(12,r5)
  mov.l @r4+,r1
  and r7,r1
  mov.l r1,@(16,r5)
  mov.l @r4+,r1
  and r7,r1
  mov.l r1,@(20,r5)
  mov.l @r4+,r1
  and r7,r1
  mov.l r1,@(24,r5)
  mov.l r0,@(28,r5)
  dt r6
  bf/s polygon
  add #32,r5
  mov.l =0x80000000,r0
  mov.l r0,@r5
  rts
  nop
.pool

sprites:
  mov.l =200,r6
  mov.l =0x01FF00FF,r7
  mov.l =0x20061000,r3
sprite:
  mov.l @r3+,r0
  mov.l r0,@r5
  mov.l @r3+,r0
  mov.l r0,@(4,r5)
  mov.l @r3+,r0
  mov.l r0,@(8,r5)
  mov.l @r4+,r1
  and r7,r1
  mov.l r1,@(12,r5)
  mov.l @r4+,r1
  and r7,r1
  mov.l r1,@(16,r5)
  mov.l @r4+,r1
  and r7,r1
  mov.l r1,@(20,r5)
  mov.l @r4+,r1
  and r7,r1
  mov.l r1,@(24,r5)
  mov.l @r3+,r0
  mov.l r0,@(28,r5)
  dt r6
  bf/s sprite
  add #32,r5
  mov.l =0x80000000,r0
  mov.l r0,@r5
  rts
  nop
.pool

video:
  mov.l =0x25C10000,r1      ; what the sprites look like
  mov.l =0x20068000,r3
  mov.l =0x6000,r2
looks:
  mov.l @r3+,r0
  mov.l r0,@r1
  add #4,r1
  dt r2
  bf looks
  mov.l =0x25F80000,r1      ; VDP2: 320 x 224, four cell layers (see layers() below)
  mov #0,r0
  mov.l =0x90,r2
registers:
  mov.w r0,@r1
  add #2,r1
  dt r2
  bf registers
  mov.l =0x25E00000,r1
  mov.l =0x20020000,r3
  mov.l =0x10000,r2
cells:
  mov.l @r3+,r0
  mov.l r0,@r1
  add #4,r1
  dt r2
  bf cells
  mov.l =0x25F00000,r1
  mov.l =0x06010000,r3
  mov.l =0x400,r2
colours:
  mov.l @r3+,r0
  mov.l r0,@r1
  add #4,r1
  dt r2
  bf colours
  mov.l =0x25F80000,r1      ; its registers, see registers() below
  mov.l =0x20060000,r3
  mov.l =0x90,r2
settings:
  mov.w @r3+,r0
  mov.w r0,@r1
  add #2,r1
  dt r2
  bf settings
  mov.l =0x25D00004,r1      ; VDP1: draw at every change of picture
  mov #2,r0
  mov.w r0,@r1
  mov.l =0x25C00000,r1
  mov.l =0x80000000,r0
  mov.l r0,@r1
  rts
  nop
.pool

sound:
  mov.l =0x25A00000,r1      ; the 68000: its stack, its start, and a loop that adds up memory
  mov.l =0x7FFE,r0
  mov.l r0,@r1
  mov.l =0x1000,r0
  mov.l r0,@(4,r1)
  mov.l =0x25A01000,r1
  mov.l =0x41F82000,r0
  mov.l r0,@r1
  mov.l =0x303C01FF,r0
  mov.l r0,@(4,r1)
  mov.l =0xD25851C8,r0
  mov.l r0,@(8,r1)
  mov.l =0xFFFC60F0,r0
  mov.l r0,@(12,r1)
  mov.l =0x25A04000,r1      ; a wave
  mov.l =0x06010000,r3
  mov.l =0x400,r2
wave:
  mov.l @r3+,r0
  mov.l r0,@r1
  add #4,r1
  dt r2
  bf wave
  mov.l =0x25B00400,r1
  mov #0x0F,r0
  mov.w r0,@r1
  mov.l =0x25B00000,r1      ; all 32 voices on it, in a loop
  mov #32,r2
voice:
  mov.l =0x18204000,r0
  mov.l =0x08204000,r3
  mov.l r3,@r1
  mov.l =0x00000400,r3
  mov.l r3,@(4,r1)
  mov.l =0x001F0000,r3
  mov.l r3,@(8,r1)
  mov #0,r3
  mov.l r3,@(12,r1)
  mov.l r3,@(16,r1)
  mov.l =0x0000E000,r3
  mov.l r3,@(20,r1)
  mov.l r0,@r1
  add #32,r1
  dt r2
  bf voice
  mov.l =0x25B00402,r1      ; the effects: their ring from 0x40000 on, and 128 steps
  mov.l =0x0120,r0
  mov.w r0,@r1
  mov.l =0x25B00700,r1
  mov.l =0x20060400,r3
  mov.l =0x280,r2
effects:
  mov.w @r3+,r0
  mov.w r0,@r1
  add #2,r1
  dt r2
  bf effects
  mov.l =0x20100063,r1      ; SMPC: sound on
  mov #1,r0
  mov.b r0,@r1
  mov.l =0x2010001F,r1
  mov #6,r0
  mov.b r0,@r1
  rts
  nop
.pool
"""


def layers():
    """256 KB of VDP2 memory as a game has it: a page for each layer (two words a name, 8 x 8 dots, 16 colours), and
    the 4096 cells they are of. 0 a picture with a cell of its own everywhere, 1 a level of 64 cells with sky above, 2 a
    few lines of text, 3 some clouds."""
    r = random.Random(1)
    memory = bytearray(0x40000)
    first, blank = 0x800, 0x1800
    memory[first * 32:blank * 32] = bytes(r.choice((0, 0, r.randrange(256), r.randrange(256))) for _ in range(0x20000))
    for y in range(64):
        for x in range(64):
            ground = 40 - (x * 7 // 13) % 9
            names = [
                (x // 8 % 4 << 16) | (first + 128 + (y % 32) * 64 + x),
                (5 << 16 | (x & 1) << 30 | (first + (x * 5 + y * 3) % 64)) if y >= ground or
                (x // 6 + y // 5) % 7 == 0 else blank,
                (6 << 16 | (first + 64 + r.randrange(40))) if y % 8 == 1 and x % 40 < 24 else blank,
                (7 << 16 | (first + 104 + (x % 6) + (y % 3) * 6)) if (x // 6 * 5 + y // 3 * 3) % 11 == 0 else blank,
            ]
            for page, name in enumerate(names):
                struct.pack_into(">I", memory, page * 0x4000 + (y * 64 + x) * 4, name)
    return memory


def effects():
    """The SCSP's from 0x700: 64 coefficients, 32 addresses, and 128 steps that multiply, keep, read and write as an echo
    with a few filters does."""
    r = random.Random(2)
    memory = bytearray(0x500)
    struct.pack_into(">64H", memory, 0, *[r.randrange(0x2000) << 3 for _ in range(64)])
    struct.pack_into(">32H", memory, 0x80, *[r.randrange(0x2000) for _ in range(32)])
    for step in range(128):
        odd = step & 1
        write, read = odd and step % 16 == 1, odd and step % 8 == 3
        words = (
            r.randrange(128) << 9 | (step % 3 == 0) << 8 | r.randrange(128) << 1,
            (step % 2) << 15 | 1 << 13 | (0x20 | r.randrange(16) if step % 4 else r.randrange(32)) << 6 |
            (step % 8 == 5) << 5 | r.randrange(32),
            write << 14 | read << 13 | (step % 8 == 7) << 12 | r.randrange(16) << 8 | (step % 5 == 0) << 1,
            r.randrange(64) << 9 | r.randrange(32) << 2,
        )
        struct.pack_into(">4H", memory, 0x100 + step * 8, *words)
    return memory


def rotation(seed):
    """The VDP2's from 0x38000: a coefficient for each line as a plane seen from above has it, and from 0x3F000 the two
    sets of parameters."""
    r = random.Random(seed or 3)
    memory = bytearray(0x8000)
    for line in range(0x1000):
        far = 0x80000000 if line % 256 < 60 else int(65536 * 100 / (line % 256 - 50))
        struct.pack_into(">I", memory, line * 4, far)
    fixed = lambda value: int(value * 65536) & 0x1FFFFFC0
    for table in range(2):
        angle = r.random() * 6.28 if seed else 0.3 + table
        cos, sin = math.cos(angle), math.sin(angle)
        words = [-160, -112, 0, 0, 1, 1, 0, cos, -sin, 0, sin, cos, 0]
        at = 0x7000 + table * 0x80
        struct.pack_into(">13I", memory, at, *map(fixed, words))
        struct.pack_into(">8h", memory, at + 0x34, 160, 112, 200, 0, 160, 112, 0, 0)
        struct.pack_into(
            ">7I", memory, at + 0x44, fixed(300), fixed(200), 0x10000, 0x10000, 0xE000 << 16, 0x10000,
            0x10000 if seed and seed % 2 == 0 else 0
        )
    return memory


def sprites(seed):
    """200 commands for the VDP1 without their points (four longs each), and 96 KB of what they show: pictures of 32 to
    64 dots with a lot of one colour next to each other, as drawn ones have. Without a seed as a game in 3D has them, with
    one of all kinds."""
    r = random.Random(seed or 4)
    looks = bytearray()
    colour = 1
    while len(looks) < 0x17000:
        if r.random() < 0.3:
            colour = r.choice((0, 0xFF)) if r.random() < 0.1 else r.randrange(1, 0xF0)
        looks.append(colour)
    looks += b"".join(struct.pack(">H", r.randrange(0x10000) | (0x8000 if seed is None else 0)) for _ in range(0x800))
    looks = looks[:0x18000]
    commands = bytearray()
    for _ in range(200):
        which = r.randrange(40)
        kind = r.choice((0, 1, 1, 4, 5)) if seed is None else r.randrange(6)
        mode = kind << 3 | (0x04 if which % 3 == 0 else 0) | 0x80
        control, colours = 2, r.randrange(16) << 4 if kind == 0 else r.randrange(8) << 8
        if seed is not None:
            control = r.choice((0, 1, 2, 2)) | r.randrange(4) << 4 | (r.randrange(16) << 8 if r.random() < 0.3 else 0)
            mode = kind << 3 | r.randrange(8) | r.choice((0, 0x40)) | r.choice((0, 0x80)) | r.choice(
                (0, 0, 0, 0x100, 0x8000)
            )
            colours = r.randrange(0x10000)
        if kind == 1:
            colours = (0x10000 + 0x17000 + r.randrange(64) * 32) // 8
        commands += struct.pack(
            ">HHHHHHHH", control, 0, mode, colours, (0x10000 + which * 0x800) // 8,
            (4 + 2 * (which % 3)) << 8 | (32 + 16 * (which % 3)), (0x10000 + 0x17000 + which * 8) // 8, 0
        )
    return commands, looks


def registers(seed, scene=0):
    """The VDP2's: the four layers above, or with a seed any mix of what a cell layer can be."""
    words = [0] * 0x90

    def put(at, *values):
        words[at // 2:at // 2 + len(values)] = values

    put(0x00, 0x8000)
    put(0x10, *[0x0123, 0x4567] * 4)  # who may read VRAM when: names and cells of every layer in all four banks
    put(0x20, 0x000F)
    put(0x40, 0x0000, 0x0000, 0x0101, 0x0101, 0x0202, 0x0202, 0x0303, 0x0303)  # pages
    put(0x78, 1, 0, 1, 0)
    put(0x88, 1, 0, 1, 0)
    put(0xF8, 0x0304, 0x0304)
    if scene:
        put(0x1C, 0x3210)
    if scene == 2:  # RBG0 over the picture, which is off: 16 colours, its pages, from the parameters at 0x3F000
        put(0x20, 0x001A)
        put(0x2A, 0x0000)
        put(0x38, 0x0000)
        put(0x50, *[0x0100] * 16)
        put(0xB4, 0x0101)
        put(0xB6, 0x0000 if seed is None else 0)
        put(0xBC, 0x3F000 >> 17, (0x3F000 >> 1) & 0xFFFE)
        put(0xFC, 3)
    if seed is None:
        return words
    r = random.Random(seed)
    word = lambda: r.randrange(0x10000)
    some = lambda *values: r.choice(values)
    put(0x0E, some(0x0000, 0x1000, 0x2000))  # colour RAM's mode
    put(0x20, r.randrange(1, 16) | some(0, 0, r.randrange(16)) << 8)  # which are on, which have no see-through dots
    if r.random() < 0.2:
        put(0x22, some(0x1101, 0x3302, 0x2204, 0x110F))  # mosaic
    put(0x24, r.randrange(16), word())  # special function codes
    put(
        0x28,
        some(0, 1) | some(0, 1, 2, 3, 4) << 4 | some(0, 1) << 8 | some(0, 1, 2, 3) << 12,
        r.randrange(4) | r.randrange(4) << 4
    )
    put(0x30, *[some(0x0000, 0x8000, 0xC000) | r.randrange(0x400) for _ in range(4)])  # how a name is laid out
    put(0x3A, some(0, 0, 0x55, 0xFF))
    for page in range(0x40, 0x50, 2):
        put(page, r.randrange(8) | r.randrange(8) << 8)
    for scroll in (0x74, 0x84, 0x90, 0x92, 0x94, 0x96):
        put(scroll, r.randrange(1024))
    put(0xC0, r.randrange(64), 0, r.randrange(64) + 400, 200)  # both windows
    put(0xC8, r.randrange(200), r.randrange(50), r.randrange(400) + 200, 100 + r.randrange(120))
    if r.random() < 0.4:
        put(0xD0, word() & 0xBFBF, word() & 0xBFBF)
    put(0xE4, word() & 0x7777)
    put(
        0xE8,
        r.randrange(16) if r.random() < 0.2 else 0, r.randrange(256), some(0, 0,
                                                                           r.randrange(16) | some(0, 0x100)),
        r.randrange(256)
    )
    put(0xF8, r.randrange(8) | r.randrange(8) << 8, r.randrange(8) | r.randrange(8) << 8)
    put(0x108, r.randrange(32) | r.randrange(32) << 8, r.randrange(32) | r.randrange(32) << 8)
    if scene:
        put(0xE0, r.randrange(64) if r.random() < 0.6 else some(0x20, 0x23), 0)  # the kind of sprites
        put(0xF0, *[word() & 0x0707 for _ in range(4)])
        put(0x100, *[word() & 0x1F1F for _ in range(4)])
    if scene == 2:
        put(0x20, r.randrange(16) | 0x10 | some(0, 0x1000))
        put(0x2A, some(0, 1, 2, 3, 4) << 12 | some(0, 1) << 8 | some(0, 0, 0x200) | some(0, 0x400))
        put(0x0E, words[0x0E // 2] | some(0, 0x04))  # a coefficient for each dot, from the bank the tables are in
        if r.random() < 0.4:
            put(0xE8, words[0xE8 // 2] | 0x10)
            put(0xEC, words[0xEC // 2] | some(0, 0x10))
        put(0x38, some(0x0000, 0x8000, 0xC000) | r.randrange(0x400))
        put(
            0x3A,
            some(0, 0x55, 0xFF) | (some(0, 1, 3) | some(0, 1, 3) << 4) << 8 |
            (r.randrange(4) << 2 | r.randrange(4) << 6) << 8
        )
        put(0x3E, r.randrange(2) | r.randrange(2) << 4)
        put(0x50, *[r.randrange(4) | r.randrange(4) << 8 for _ in range(16)])
        put(0xA8, 0, word() & 0x7FFF)
        put(0xB0, r.randrange(4))
        put(0xB4, r.randrange(32) & ~0x10 | (r.randrange(32) & ~0x10) << 8)
        put(0xB8, word(), word())
        put(0xFC, r.randrange(1, 8))
    return words


def main():
    seed = int(sys.argv[2]) if len(sys.argv) > 2 and sys.argv[2] != "-" else None
    scene = int(sys.argv[3]) if len(
        sys.argv
    ) > 3 else 0  # 0 four layers and polygons, 1 textured sprites, 2 and a plane that turns
    program, labels = assemble(PROGRAM, HWRAM)
    boot, _ = assemble(ROM, 0x200, labels)
    rom = bytearray(512 * 1024)
    struct.pack_into(">IIII", rom, 0, 0x200, 0x06002000, 0x200, 0x06002000)
    rom[0x200:0x200 + len(boot)] = boot
    rom[IMAGE:IMAGE + len(program)] = program
    rom[0x20000:0x60000] = layers()
    rom[0x58000:0x60000] = rotation(seed)
    commands, looks = sprites(seed)
    rom[0x61000:0x61000 + len(commands)] = commands
    rom[0x68000:0x80000] = looks
    struct.pack_into(">I", rom, 0x60204, scene > 0)
    struct.pack_into(">144H", rom, 0x60000, *registers(seed, scene))
    rom[0x60400:0x60900] = effects()
    struct.pack_into(">I", rom, 0x60200, 0 if seed is None else (0, 16, 128, 1024)[seed % 4])
    with open(sys.argv[1], "wb") as out:
        out.write(rom)
    print(f"{sys.argv[1]}: boot {len(boot)} bytes, program {len(program)} bytes")


if __name__ == "__main__":
    main()
