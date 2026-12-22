"""Write a tiny PS2 homebrew ELF and SYSTEM.CNF in a new directory for Play! smoke tests.

The program sends GS register writes and loops. It exercises the EE JIT, GIF and
frame delivery without a game or BIOS. Expect a blank screen. See docs/PLAY_CORES.md.
"""
import argparse
from pathlib import Path
import struct


def program(idle):
    # EE starts at 1 MiB. The two 128-bit loads fetch the GIFtag and A+D payload
    # from the end of the program. Store them in the GIF FIFO, delay and repeat.
    words = [
        0x3C081000, 0x3C090010, 0x792A0040, 0x792B0050, 0x7D0A6000, 0x7D0B6000, 0x3C0C0006, 0x258CFFFF, 0x1580FFFE, 0,
        0x1000FFF9, 0
    ]
    if idle:
        # No GIF writes. The frontend must still get control back each vblank.
        words = [0x1000FFFF, 0]
    code = struct.pack(f'<{len(words)}I', *words).ljust(64, b'\0') + struct.pack('<4Q', 0x1000000000008001, 14, 0, 0)
    entry = 0x100000
    header = struct.pack('<16sHHIIIIIHHHHHH', b'\x7fELF\1\1\1', 2, 8, 1, entry, 52, 0, 0x20924001, 52, 32, 1, 40, 0, 0)
    segment = struct.pack('<8I', 1, 256, entry, entry, len(code), len(code), 5, 256)
    return (header + segment).ljust(256, b'\0') + code


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('--idle', action='store_true')
    args = parser.parse_args()
    args.directory.mkdir(parents=True)
    (args.directory / 'TEST_001.00').write_bytes(program(args.idle))
    (args.directory / 'SYSTEM.CNF').write_bytes(b'BOOT2 = cdrom0:\\TEST_001.00\r\nVER = 1.00\r\nVMODE = NTSC\r\n')
