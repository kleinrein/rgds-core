#!/usr/bin/env python3
"""A Saturn boot ROM of random SH-2 programs, to compare the compiler with the interpreter.

make_fuzz.py OUT SEED [CASES]   Every case sets all registers, runs a random piece of code (arithmetic, memory, delay
slots, branches both ways, counted loops, calls, code that writes code) and stores what came out at 0x06040000 on. bench.c's BENCH_RAM writes
the RAM of a run to a file: the two cores' files must be the same. Counts to 1 at 0x06003024 when all of it has run.
"""
import random
import struct
import sys

BASE, DATA, OUT = 0x06004000, 0x060E0000, 0x06080000
CASE_WORDS = 21  # r0-r14, MACH, MACL, PR, GBR, SR and the case's number


class Code:
    def __init__(self, base):
        self.base, self.words, self.literals = base, [], []

    @property
    def pc(self):
        return self.base + len(self.words) * 2

    def op(self, *ops):
        self.words += ops

    def load(self, reg, value):
        """mov.l =value, reg"""
        self.literals.append((len(self.words), reg, value & 0xFFFFFFFF))
        self.op(0xD000 | reg << 8)

    def pool(self):
        """The literals so far, jumped over"""
        jump = len(self.words)
        self.op(0xA000, 0x0009)
        if len(self.words) & 1:
            self.op(0x0009)
        for at, reg, value in self.literals:
            pc = self.base + at * 2
            disp = (self.pc - ((pc + 4) & ~3)) // 4
            assert 0 <= disp < 256, disp
            self.words[at] |= disp
            self.op(value >> 16, value & 0xFFFF)
        self.words[jump] |= (len(self.words) - jump - 2) & 0xFFF
        self.literals = []


r = random.Random(int(sys.argv[2]))
VALUES = [0, 1, 2, 0x7F, 0x80, 0xFF, 0x7FFF, 0x8000, 0xFFFF, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFFFF80, 0x01010101]


def value():
    return r.choice(VALUES) if r.random() < 0.45 else r.getrandbits(32)


def plain(free):
    """An instruction without memory: any register is read, only a free one is written"""
    n, m = r.choice(free), r.randrange(15)
    N, M = n << 8, m << 4
    two = [
        0x2007, 0x2008, 0x2009, 0x200A, 0x200B, 0x200C, 0x200D, 0x200E, 0x200F, 0x3000, 0x3002, 0x3003, 0x3004, 0x3004,
        0x3005, 0x3006, 0x3007, 0x3008, 0x300A, 0x300A, 0x300B, 0x300C, 0x300D, 0x300E, 0x300E, 0x300F, 0x6003, 0x6007,
        0x6008, 0x6009, 0x600A, 0x600A, 0x600B, 0x600C, 0x600D, 0x600E, 0x600F, 0x0007
    ]
    one = [
        0x4000, 0x4001, 0x4004, 0x4005, 0x4008, 0x4009, 0x4010, 0x4011, 0x4015, 0x4018, 0x4019, 0x4020, 0x4021, 0x4024,
        0x4025, 0x4028, 0x4029, 0x0029, 0x0002, 0x0012, 0x000A, 0x001A, 0x002A, 0x400A, 0x401A, 0x402A
    ]
    kind = r.random()
    if kind < 0.55:
        return r.choice(two) | N | M
    if kind < 0.8:
        return r.choice(one) | N
    if kind < 0.9:
        return r.choice([0x7000, 0xE000]) | N | r.randrange(256)
    if 0 in free:
        return r.choice([0x8800, 0xC800, 0xC900, 0xCA00, 0xCB00]) | r.randrange(256)
    return r.choice([0x0008, 0x0018, 0x0019, 0x0009, 0x0028])


def memory(free):
    """One through r13 (read and written in steps), r14 (fixed), r15 (the stack, left as it was) or GBR"""
    n = r.choice(free)
    m = r.randrange(13)
    N, M = n << 8, m << 4
    d = r.randrange(16)
    pick = r.randrange(16)
    if pick < 3:
        return [r.choice([0x6000, 0x6001, 0x6002]) | N | 0xE0]
    if pick < 5:
        return [r.choice([0x2000, 0x2001, 0x2002]) | 0xE00 | M]
    if pick == 5:
        return [0x1E00 | M | d]
    if pick == 6:
        return [0x5000 | N | 0xE0 | d]
    if pick == 7 and 0 in free:
        return [r.choice([0x8400, 0x8500]) | 0xE0 | d]
    if pick == 8:
        return [r.choice([0x8000, 0x8100]) | 0xE0 | d]
    if pick == 9 and 0 in free:
        return [r.choice([0xC400, 0xC500, 0xC600]) | r.randrange(64)]
    if pick == 10:
        return [r.choice([0xC000, 0xC100, 0xC200]) | r.randrange(64)]
    if pick == 11 and 0 in free:  # through GBR + r0
        return [0xE000 | r.randrange(127), r.choice([0xCC00, 0xCD00, 0xCE00, 0xCF00]) | r.randrange(256)]
    if pick == 12:  # through r14 + r0, in halves that keep the alignment
        if 0 in free:
            size = r.choice([0, 1, 2])
            return [0xE000 | r.randrange(0, 124, 4), r.choice([0x000C | N | 0xE0, 0x0E04 | M]) + size]
    if pick == 13:  # down and up the stack
        size = r.choice([0, 1, 2])
        return [0x2F04 | M | size, 0x60F4 | N | size]
    if pick == 14:
        a, b = r.choice([(0x4F02, 0x4F06), (0x4F12, 0x4F16), (0x4F22, 0x4F26), (0x4F13, 0x4F17), (0x4F02, 0x4F16)])
        return [a, b]
    if pick == 15:  # multiply and add, by r13 which then goes back
        kind = r.choice([0x000F, 0x400F])
        other = r.choice([0xD, 0xE])
        steps = 4 if kind == 0x000F else 2
        back = [0x7D00 | (-steps * (2 if other == 0xD else 1)) & 0xFF]
        if other == 0xE:
            back.append(0x7E00 | -steps & 0xFF)
        return [kind | r.choice([0xD << 8 | other << 4, other << 8 | 0xD << 4])] + back
    if r.random() < 0.5:
        size = r.choice([0, 1, 2])
        return [0x6004 | N | 0xD0 | size, 0x7D00 | -(1 << size) & 0xFF]
    return [0x401B | 0xE00]


def body(code, free, depth, length):
    for _ in range(length):
        kind = r.random()
        if kind < 0.55:
            code.op(plain(free))
        elif kind < 0.8:
            code.op(*memory(free))
        elif kind < 0.9:  # over some, with or without a delay slot
            skipped = r.randrange(1, 4)
            slot = r.random() < 0.5
            code.op((r.choice([0x8D00, 0x8F00]) if slot else r.choice([0x8900, 0x8B00])) | skipped - (0 if slot else 1))
            if slot:
                code.op(plain(free))
            for _ in range(skipped):
                code.op(plain(free))
            code.op(0x0009)
        elif kind < 0.92 and len(free) > 4:  # runs an instruction three times, changing it before each
            where, what, count, changed = r.sample(free, 4)
            at = len(code.words)
            code.op(0xD000 | where << 8, 0xD000 | what << 8, 0xE003 | count << 8)
            code.op(0x2001 | where << 8 | what << 4, 0xA000, 0x7001 | what << 8)
            code.literals += [(at, where, code.pc), (at + 1, what, 0x7000 | changed << 8 | r.randrange(253))]
            code.op(0x0009, 0x4010 | count << 8, 0x8BF9)
        elif kind < 0.95 and depth and len(free) > 3:  # a counted loop
            count = free[-1]
            inner = free[:-1]
            code.op(0xE000 | count << 8 | r.randrange(1, 6))
            start = len(code.words)
            body(code, inner, depth - 1, r.randrange(1, 5))
            code.op(0x4010 | count << 8)
            slot = r.random() < 0.5
            assert len(code.words) + 2 - start < 128
            code.op((0x8F00 if slot else 0x8B00) | (start - len(code.words) - 2) & 0xFF)
            if slot:
                code.op(plain(inner))
        else:  # ahead, over a word that is no instruction
            code.op(0xA001, plain(free), 0xFFFF)


def case(code, number):
    for reg in range(15):
        if reg < 13:
            code.load(reg, value())
    code.op(0x400A | r.randrange(13) << 8, 0x401A | r.randrange(13) << 8, 0x402A | r.randrange(13) << 8)
    code.load(14, 0x3F2 if r.random() < 0.3 else 0xF0)  # S sometimes; interrupts stay off
    code.op(0x4E0E)
    code.load(14, DATA + 0x100)
    code.op(0x4E1E)  # gbr
    code.load(13, r.choice([DATA, DATA, DATA, 0x00200000, 0x26000000 | DATA & 0xFFFFFF]) + 0x40)
    code.load(14, r.choice([DATA, DATA, DATA, 0x00200000, 0x20200000]) + 0x80)
    called = r.random() < 0.4
    if called:  # through bsr, back through rts
        slot = plain(list(range(13)))
        if slot & 0xF0FF == 0x402A:  # lds rN, pr would send it anywhere
            slot = 0x0009
        code.op(0xB002, slot, 0xA000, 0x0009)
        jump = len(code.words) - 2
        code.op(0x4F22)  # the return address, which the body may change
        body(code, list(range(13)), 2, r.randrange(3, 9))
        code.op(0x4F26, 0x000B, plain(list(range(13))))
        code.words[jump] |= len(code.words) - jump - 2
    else:
        body(code, list(range(13)), 2, r.randrange(4, 14))
    # what came out: down the stack, which walks through the results
    code.op(0x4F03)  # stc.l sr, @-r15
    code.op(0x4F13, 0x4F22, 0x4F12, 0x4F02)
    for reg in reversed(range(15)):
        code.op(0x2F06 | reg << 4)
    code.op(0xE000 | number & 0x7F, 0x2F06)
    code.pool()


def main():
    cases = int(sys.argv[3]) if len(sys.argv) > 3 else 900
    code = Code(BASE)
    code.load(15, OUT + cases * CASE_WORDS * 4)
    code.pool()
    for number in range(cases):
        case(code, number)
    code.load(0, 0x06003024)
    code.op(0xE101, 0x2012, 0xAFFE, 0x0009)
    code.pool()
    program = struct.pack(f">{len(code.words)}H", *code.words)
    assert BASE + len(program) < OUT, hex(len(program))
    boot = Code(0x20000200)
    boot.load(1, 0x20001000)
    boot.load(2, BASE)
    boot.load(3, len(program) // 4 + 1)
    boot.op(0x6016, 0x2202, 0x4310, 0x8FFB, 0x7204)  # copy
    boot.load(1, DATA)
    boot.load(2, 0x12345678)
    boot.load(4, 0x00200000)
    boot.op(0xE340, 0x4308)  # 256 words of data in both RAMs
    boot.op(0x2122, 0x2422, 0x4225, 0x7201, 0x7104, 0x4310, 0x8FF8, 0x7404)
    boot.load(0, BASE)
    boot.op(0x402B, 0x0009)
    boot.pool()
    rom = bytearray(0x80000)
    for vector in range(256):
        struct.pack_into(
            ">I", rom, vector * 4, 0x20000200 if vector in (0, 2) else 0x06003000 if vector in (1, 3) else 0x20000600
        )
    assert len(boot.words) * 2 < 0x400
    struct.pack_into(f">{len(boot.words)}H", rom, 0x200, *boot.words)
    struct.pack_into(">4H", rom, 0x600, 0xAFFE, 0x0009, 0x0009, 0x0009)  # an exception stops here
    rom[0x1000:0x1000 + len(program)] = program
    open(sys.argv[1], "wb").write(rom)


main()
