"""What a Switch homebrew file (.nro) says about itself: its name and its picture (a JPEG), after the program."""
import os
import struct
from pathlib import Path

PICTURE_LIMIT = 4 << 20


def engine():
    """The Switch engine's folder: a development copy on the data partition first, else the image's."""
    named = os.environ.get('RGDS_SWITCH_ENGINE')
    if named: return Path(named)
    own = Path('/data/rgds/engines/eden')
    return own if (own / 'run.sh').is_file() else Path('/usr/share/rgds/engines/eden')


def assets(path):
    """(name, picture bytes), either empty; never an error for a file without them, damaged or of another kind."""
    try:
        with Path(path).open('rb') as stream:
            head = stream.read(0x1c)
            if len(head) < 0x1c or head[0x10:0x14] != b'NRO0': return '', b''
            base = struct.unpack_from('<I', head, 0x18)[0]
            stream.seek(base)
            table = stream.read(0x28)
            if len(table) < 0x28 or table[:4] != b'ASET': return '', b''
            icon, icon_size, card, card_size = struct.unpack_from('<QQQQ', table, 8)
            name, picture = '', b''
            if card_size >= 0x200:
                stream.seek(base + card)
                name = stream.read(0x200).split(b'\0')[0].decode('utf-8', 'replace').strip()
            if 0 < icon_size <= PICTURE_LIMIT:
                stream.seek(base + icon)
                picture = stream.read(icon_size)
            return name, picture if len(picture) == icon_size and picture[:2] == b'\xff\xd8' else b''
    except (OSError, OverflowError, ValueError):
        return '', b''


def title(path):
    return assets(path)[0]


def picture(path):
    return assets(path)[1]
