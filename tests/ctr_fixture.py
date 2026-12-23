"""3DS game, update, extra content and mod files for the tests, made from nothing: no game data."""
from pathlib import Path
import struct

import ctr_content

MK7 = 0x0004000000030700


def update_of(title):
    return ctr_content.UPDATE_HIGH << 32 | title & 0xffffffff


def extra_of(title, part=0):
    return ctr_content.EXTRA_HIGH << 32 | (title & 0xffffff00) | part


def align(data, unit=64):
    return data + bytes(-len(data) % unit)


def ncch(title, extended=True, plain=True, jump=None, services=(), size=0x800):
    """A program: header, extended header and filler. jump: the extended header's jump id, its own title by default."""
    data = bytearray(size)
    data[0x100:0x104] = b'NCCH'
    struct.pack_into('<IQ', data, 0x104, size // 0x200, title)
    struct.pack_into('<Q', data, 0x118, title)
    data[0x18f] = 4 if plain else 0
    if extended:
        struct.pack_into('<I', data, 0x180, 0x400)
        struct.pack_into('<Q', data, 0x200 + 0x1c8, title if jump is None else jump)
        struct.pack_into('<Q', data, 0x200 + 0x200, title)
        for number, service in enumerate(services):
            data[0x450 + number * 8:0x458 + number * 8] = service.encode().ljust(8, b'\0')
    return bytes(data)


def cartridge(title, **program):
    """A card image (.3ds, .cci) with one program."""
    inside = ncch(title, **program)
    head = bytearray(0x4000)
    head[0x100:0x104] = b'NCSD'
    struct.pack_into('<Q', head, 0x108, title)
    struct.pack_into('<II', head, 0x120, 0x4000 // 0x200, len(inside) // 0x200)
    return bytes(head) + inside


def cia(title, version=0, contents=None, absent=(), encrypted=False, signature=0x10004):
    """contents: [(content index, bytes)], one plain program by default. absent: indexes the TMD names and the file
    does not hold."""
    if contents is None: contents = [(0, ncch(title, extended=title >> 32 != ctr_content.EXTRA_HIGH))]
    present = bytearray(0x2000)
    records, body = b'', b''
    for number, (index, data) in enumerate(contents):
        records += struct.pack('>IHHQ', number, index, 1 if encrypted else 0, len(data)) + bytes(32)
        if index not in absent:
            present[index >> 3] |= 0x80 >> (index & 7)
            body += data
    fields = bytearray(0xc4)
    struct.pack_into('>Q', fields, 0x4c, title)
    struct.pack_into('>HH', fields, 0x9c, version, len(contents))
    tmd = struct.pack('>I', signature) + bytes(0x13c) + bytes(fields) + bytes(64 * 0x24) + records
    certificates, ticket = bytes(0xa00), bytes(0x350)
    head = struct.pack('<IHHIIIIQ', 0x2020, 0, 0, len(certificates), len(ticket), len(tmd), 0, len(body))
    return b''.join(map(align, (head + bytes(present), certificates, ticket, tmd))) + body


def mod(folder, files):
    """files: {relative path: bytes}."""
    for name, data in files.items():
        path = Path(folder) / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return Path(folder)


def state(path, content=None):
    """A save point as the engine leaves it: the picture of the machine, then the content text when one was used."""
    path.parent.mkdir(parents=True, exist_ok=True)
    trailer = content + struct.pack('<I', len(content)) + ctr_content.TRAILER if content else b''
    path.write_bytes(b'the machine' * 20 + trailer)
    return path
