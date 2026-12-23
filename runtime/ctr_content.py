"""Updates, extra content and mods of a 3DS game: what lies on the card for it, what the player switched on, and the
text that tells the engine (and later a save point) which of it a start used.

The twin of src/platform/ctr_content.hpp, same names and same results; tests/test_ctr_content.py compares them. Nothing
is installed or unpacked: a .cia is read in place, and only its header, its TMD and the first bytes of its contents.
"""
from dataclasses import dataclass, field, replace
import os
from pathlib import Path
import stat
import tempfile
from typing import Optional
import zlib

GAME, UPDATE, EXTRA, OTHER = KINDS = ('game', 'update', 'extra', 'other')
NONE, ENCRYPTED, BROKEN, EMPTY, WRONG_GAME = FAULTS = ('none', 'encrypted', 'broken', 'empty', 'wronggame')
GAME_HIGH, UPDATE_HIGH, EXTRA_HIGH = 0x00040000, 0x0004000e, 0x0004008c
MAX_CONTENTS, MAX_TMD, MAX_CIAS, MAX_MODS, MAX_FILES = 1024, 64 * 1024, 256, 32, 65536
MAX_PATH, MAX_NAME, MAX_TEXT = 1024, 120, 64 * 1024
CIA_DEPTH, MOD_DEPTH = 5, 16
TRAILER = b'T3DSCONT'
MOD_FILES = ('code.ips', 'code.bps', 'code.bin', 'exheader.bin')  # with romfs/, what a mod is made of
ENGINES = (Path('/data/rgds/engines/tanuki3ds'), Path('/usr/share/rgds/engines/tanuki3ds'))


@dataclass
class Cia:
    """One .cia: header and TMD only, the content bytes are not hashed."""
    path: Path
    kind: str = OTHER
    fault: str = NONE
    title: int = 0  # as in the TMD
    version: int = 0  # TMD u16: orders files, is not the version players know
    items: int = 0  # contents that are present
    size: int = 0  # bytes of the file


@dataclass
class Mod:
    name: str
    root: Path
    fault: str = NONE
    files: int = 0
    bytes: int = 0


@dataclass
class Set:
    """What one start uses."""
    update: Optional[Cia] = None
    extra: list = field(default_factory=list)  # sorted by title
    mods: list = field(default_factory=list)  # sorted by name, bytewise
    # the id in the text this was parsed from, or of the files when id() first asked: that reads every mod's folder
    recorded: str = ''

    def empty(self):
        return not (self.update or self.extra or self.mods)

    def id(self):
        """'plain', or 16 lower-case hex digits."""
        self.recorded = self.recorded or self.fresh_id()
        return self.recorded

    def fresh_id(self):
        """The id of the files as they are now. Extra content is left out: adding it must not stand between the player
        and a save point."""
        if not self.update and not self.mods: return 'plain'
        parts = []
        if self.update:
            parts.append(b'update %016X %d %d\n' % (self.update.title, self.update.version, self.update.size))
        for mod in self.mods:
            parts.append(b'mod ' + os.fsencode(mod.name) + b'\n')
            for name, size in _mod_files(mod.root)[0]:
                parts.append(b'%s\t%d' % (name, size))
                parts.append(b'\t%08X\n' % _crc32(mod.root / os.fsdecode(name)) if _is_code(name) else b'\n')
        value = 0xcbf29ce484222325
        for byte in b''.join(parts):
            value = (value ^ byte) * 0x100000001b3 & 0xffffffffffffffff
        return '%016x' % value


@dataclass
class Addons:
    """What exists for a game, whether used or not."""
    title: int = 0
    update: Optional[Cia] = None
    extra: list = field(default_factory=list)
    mods: list = field(default_factory=list)
    unusable: list = field(default_factory=list)  # updates and extra content of this game with a fault


@dataclass
class Choices:
    update: bool = True
    extra: bool = True
    mods_on: set = field(default_factory=set)


def _bytes(stream, at, length):
    stream.seek(at)
    return stream.read(length)


def _le(data, at, count):
    return int.from_bytes(data[at:at + count], 'little')


def _be(data, at, count):
    return int.from_bytes(data[at:at + count], 'big')


def _align(value):
    return (value + 63) & ~63


def _number(text, base=10):
    digits = b'0123456789abcdefABCDEF' if base == 16 else b'0123456789'
    if not text or len(text) > (16 if base == 16 else 19) or text.strip(digits): return None
    return int(text, base)


def _read_all(path):
    try:
        return Path(path).read_bytes()
    except OSError:
        return b''


def _write_whole(path, content):
    path = Path(path)
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        fd, pending = tempfile.mkstemp(prefix='.pending-', dir=path.parent)
    except OSError:
        return
    try:
        with os.fdopen(fd, 'wb') as stream:
            stream.write(content)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(pending, path)
    except OSError:
        os.unlink(pending)


def _breaks_text(text):
    """A line or field of the content text would end inside it."""
    return any(c in str(text) for c in '\t\r\n')


def _too_long(path):
    return len(os.fsencode(path)) > MAX_PATH


def _real_dir(path):
    try:
        return stat.S_ISDIR(os.lstat(path).st_mode)
    except (OSError, ValueError):
        return False


def _real_file(path):
    try:
        return stat.S_ISREG(os.lstat(path).st_mode)
    except (OSError, ValueError):
        return False


def _names(folder):
    """The names in a folder, sorted bytewise; hidden ones and links are left out."""
    try:
        with os.scandir(folder) as entries:
            found = [entry.name for entry in entries if not entry.name.startswith('.') and not entry.is_symlink()]
    except OSError:
        return []
    return sorted(found, key=os.fsencode)


def _content_fault(stream, at, marked_encrypted):
    """Can the engine read this content? Encrypted bytes hide the NCCH mark. A clear NoCrypto bit is forgiven when the
    extended header is plainly readable: some tools decrypt a file and leave the bit as it was."""
    header = _bytes(stream, at, 0x200)
    if len(header) < 0x200 or header[0x100:0x104] != b'NCCH': return ENCRYPTED if marked_encrypted else BROKEN
    if header[0x18f] & 4: return NONE
    if _le(header, 0x180, 4):
        extended = _bytes(stream, at + 0x200, 0x208)
        own = _le(extended, 0x200, 8)
        if own and _le(extended, 0x1c8, 8) == own: return NONE
    return ENCRYPTED


def _scan_cia(path):
    """(read_cia's answer, where the program starts in the file); 0 when it is not there."""
    try:
        stream = open(path, 'rb')
    except OSError:
        return None, 0
    with stream:
        head = stream.read(0x2020)
        if len(head) < 4 or _le(head, 0, 4) != 0x2020: return None, 0
        cia = Cia(Path(path), fault=BROKEN, size=os.fstat(stream.fileno()).st_size)
        tmd = _align(_align(_align(0x2020) + _le(head, 8, 4)) + _le(head, 12, 4))
        length = _le(head, 16, 4)
        if len(head) < 0x2020 or length > MAX_TMD: return cia, 0
        text = _bytes(stream, tmd, length)
        body = {
            0x10000: 0x240,
            0x10003: 0x240,
            0x10001: 0x140,
            0x10004: 0x140,
            0x10002: 0x80,
            0x10005: 0x80
        }.get(_be(text, 0, 4), 0)
        if not body or len(text) < length or len(text) < body + 0xa4: return cia, 0
        cia.title = _be(text, body + 0x4c, 8)
        cia.version = _be(text, body + 0x9c, 2)
        cia.kind = {GAME_HIGH: GAME, UPDATE_HIGH: UPDATE, EXTRA_HIGH: EXTRA}.get(cia.title >> 32, OTHER)
        if cia.kind == OTHER:  # DSiWare and system titles: not for this reader
            cia.fault = NONE
            return cia, 0
        count = _be(text, body + 0x9e, 2)
        records = body + 0xc4 + 64 * 0x24
        if count > MAX_CONTENTS or len(text) < records + count * 0x30: return cia, 0
        at, fault, program = _align(tmd + length), NONE, 0
        for record in range(records, records + count * 0x30, 0x30):
            index, size = _be(text, record + 4, 2), _be(text, record + 8, 8)
            if not head[0x20 + (index >> 3)] & (0x80 >> (index & 7)): continue  # not in this file, and takes no space
            if at + size > cia.size: return cia, program  # cut short
            cia.items += 1
            if not index: program = at
            # of a game or an update only the program is used; the others are its manual and download play
            if fault == NONE and (not index or cia.kind == EXTRA):
                fault = _content_fault(stream, at, _be(text, record + 6, 2) & 1)
            at += size
    if _breaks_text(path) or _too_long(path): return cia, program  # the content file has no way to name it
    cia.fault = EMPTY if not cia.items else BROKEN if cia.kind != EXTRA and not program else fault
    return cia, program


def read_cia(path):
    """None: not a CIA."""
    return _scan_cia(path)[0]


def game_ncch(game):
    """(where a game's program starts in its file, its length in units of 0x200 bytes); a length of 0: none."""
    try:
        with open(game, 'rb') as stream:
            head = stream.read(0x200)
            offset = 0
            if _le(head, 0, 4) == 0x2020:
                offset = _scan_cia(game)[1]
                if not offset: return 0, 0
            elif len(head) == 0x200 and head[0x100:0x104] == b'NCSD':
                offset = _le(head, 0x120, 4) * 0x200
            header = _bytes(stream, offset, 0x200)
    except OSError:
        return 0, 0
    if len(header) < 0x200 or header[0x100:0x104] != b'NCCH': return offset, 0
    return offset, _le(header, 0x104, 4)


def game_title(game):
    """The title id of a .3ds, .cci, .cxi or .cia, told apart by content; 0: unknown."""
    try:
        with open(game, 'rb') as stream:
            head = stream.read(0x200)
    except OSError:
        return 0
    if _le(head, 0, 4) == 0x2020:
        cia = read_cia(game)
        return cia.title if cia else 0
    if len(head) < 0x120: return 0
    # a card image's media id is its game's program id
    at = {b'NCSD': 0x108, b'NCCH': 0x118}.get(head[0x100:0x104])
    return _le(head, at, 8) if at else 0


def game_has_wireless(game):
    """Does the game ask the system for local wireless? Its extended header lists the services it may use."""
    offset, length = game_ncch(game)
    if not length: return False
    try:
        with open(game, 'rb') as stream:
            services = _bytes(stream, offset + 0x450, 34 * 8)
    except OSError:
        return False
    return any(services[at:at + 8] == b'nwm::UDS' for at in range(0, len(services), 8))


def roots(game):
    """Where a game's updates, extra content and mods are looked for: its 3DS folder, then the handheld's own."""
    game = Path(game)
    nearest = next((folder for folder in game.parents if folder.name.lower() == '3ds'), game.parent)
    device = Path(os.environ.get('RGDS_3DS_CONTENT_ROOT') or '/data/roms/3ds')
    return [nearest] if os.path.realpath(nearest) == os.path.realpath(device) else [nearest, device]


def _find_cias(folder, depth, out):
    for name in _names(folder):
        if len(out) >= MAX_CIAS: return
        path = folder / name
        if _real_dir(path):
            if depth < CIA_DEPTH and name != 'Pocket Native' and not (depth == 1 and name == 'mods'):
                _find_cias(path, depth + 1, out)
        elif os.path.splitext(name)[1].lower() == '.cia':
            out.append(path)


def _mod_files(root):
    """([(relative path, size)] of every file under a mod's root, sorted bytewise, fault): BROKEN over a limit."""
    out = []

    def walk(relative, depth):
        for name in _names(root / relative):
            inside = relative + '/' + name if relative else name
            path = root / inside
            if _breaks_text(inside) or _too_long(path) or depth > MOD_DEPTH or len(out) >= MAX_FILES: return BROKEN
            if _real_dir(path):
                if walk(inside, depth + 1) != NONE: return BROKEN
            else:
                try:
                    size = os.stat(path).st_size
                except OSError:
                    size = 0
                out.append((os.fsencode(inside), size))
        return NONE

    fault = walk('', 1)
    return sorted(out), fault


def _is_code(relative):
    """The files that change a mod's program. The engine checks a save point against what they hold, so their size does
    not tell enough: a new version of a code.bin is often as long as the old one."""
    return os.fsdecode(relative).lower().removeprefix('exefs/') in MOD_FILES


def _crc32(path):
    value = 0
    try:
        with open(path, 'rb') as stream:
            while part := stream.read(1 << 16):
                value = zlib.crc32(part, value)
    except OSError:
        pass
    return value


def _is_mod(folder):
    return _real_dir(folder / 'romfs'
                     ) or any(_real_file(folder / name) or _real_file(folder / 'exefs' / name) for name in MOD_FILES)


def read_mod(folder, title):
    """A mod's folder as the game with this title would use it."""
    mod = Mod(folder.name, folder)
    if _breaks_text(folder) or len(os.fsencode(folder.name)) > MAX_NAME:
        mod.fault = BROKEN
        return mod
    if not _is_mod(folder):
        titles = folder / 'luma/titles'
        mod.root = titles / ('%016X' % title)
        if not _is_mod(mod.root):
            mod.fault = EMPTY if _real_dir(mod.root) or not _names(titles) else WRONG_GAME
            mod.root = folder
            return mod
    files, mod.fault = _mod_files(mod.root)
    mod.files, mod.bytes = len(files), sum(size for _, size in files)
    if mod.fault == NONE and not files: mod.fault = EMPTY
    return mod


def _read_cache(path):
    out = {}
    for line in _read_all(path).split(b'\n') if path else ():
        f = line.split(b'\t')
        if len(f) != 8: continue
        kind, fault = f[3].decode('ascii', 'replace'), f[4].decode('ascii', 'replace')
        size, title, version, items = _number(f[1]), _number(f[5], 16), _number(f[6]), _number(f[7])
        if kind not in KINDS or fault not in FAULTS or None in (size, title, version, items): continue
        out[f[0]] = (f[1] + b'\t' + f[2], Cia(Path(os.fsdecode(f[0])), kind, fault, title, version, items, size))
    return out


def _cache_text(cache):
    return b''.join(
        b'%s\t%s\t%s\t%s\t%016X\t%d\t%d\n' %
        (path, stamp, cia.kind.encode(), cia.fault.encode(), cia.title, cia.version, cia.items)
        for path, (stamp, cia) in sorted(cache.items())
    )


def find(game, cache_file=None):
    """cache_file: remembers what each .cia is, so that a cold card is not read again; it may be deleted at any time."""
    out = Addons(game_title(game))
    if not out.title: return out
    low = out.title & 0xffffffff
    cache = _read_cache(cache_file)
    before = _cache_text(cache)
    extra, mod_folders = {}, {}
    for root in roots(game):
        files = []
        _find_cias(root, 1, files)
        below, here = os.fsencode(root) + b'/', {os.fsencode(path) for path in files}
        cache = {path: entry for path, entry in cache.items() if not path.startswith(below) or path in here}
        for path in files:
            try:
                info = os.stat(path)
            except OSError:
                continue
            stamp = b'%d\t%d' % (info.st_size, info.st_mtime_ns)
            known = cache.get(os.fsencode(path))
            if known and known[0] == stamp:
                cia = known[1]
            else:
                cia = read_cia(path)
                if cia is None: continue
                if not _breaks_text(path): cache[os.fsencode(path)] = (stamp, cia)
            its_low = cia.title & 0xffffffff
            update = cia.kind == UPDATE and its_low == low
            if not update and not (cia.kind == EXTRA and its_low >> 8 == low >> 8): continue
            if cia.fault != NONE:
                out.unusable.append(cia)
            elif update:
                if out.update is None or cia.version > out.update.version: out.update = cia
            elif cia.title not in extra or cia.version > extra[cia.title].version:
                extra[cia.title] = cia
        for name in ('%016X' % out.title, os.path.splitext(Path(game).name)[0]):
            for mod in _names(root / 'mods' / name):
                folder = root / 'mods' / name / mod
                if _real_dir(folder): mod_folders.setdefault(mod, folder)
    out.extra = [extra[title] for title in sorted(extra)]
    out.mods = [read_mod(mod_folders[name], out.title) for name in sorted(mod_folders, key=os.fsencode)[:MAX_MODS]]
    after = _cache_text(cache)
    if cache_file and after != before: _write_whole(cache_file, after)
    return out


def read_choices(addons_ini):
    out = Choices()
    for line in _read_all(addons_ini).split(b'\n'):
        key, equals, value = line.partition(b'=')
        if not equals: continue
        if key == b'update': out.update = value != b'0'
        elif key == b'extra': out.extra = value != b'0'
        elif key.startswith(b'mod_on_'): out.mods_on.add(os.fsdecode(value))
    return out


def write_choices(addons_ini, choices):
    """Differences only: with nothing changed there is no file."""
    if choices.update and choices.extra and not choices.mods_on:
        Path(addons_ini).unlink(missing_ok=True)
        return
    text = b'schema=1\n' + (b'' if choices.update else b'update=0\n') + (b'' if choices.extra else b'extra=0\n')
    for number, name in enumerate(sorted(map(os.fsencode, choices.mods_on))):
        text += b'mod_on_%d=%s\n' % (number, name)
    _write_whole(addons_ini, text)


def choose(addons, choices):
    return Set(
        addons.update if choices.update else None,
        list(addons.extra) if choices.extra else [],
        [mod for mod in addons.mods if mod.fault == NONE and mod.name in choices.mods_on],
    )


def text(chosen, title):
    """The content file the engine reads (bytes); a save point made with it carries the same bytes."""
    def rest(cia):
        return b'%d\t%d\t%s\n' % (cia.version, cia.size, os.fsencode(cia.path))

    out = b'rgds-content\t1\ntitle\t%016X\nid\t%s\n' % (title, chosen.id().encode())
    if chosen.update: out += b'update\t' + rest(chosen.update)
    for cia in chosen.extra:
        out += b'extra\t%016X\t' % cia.title + rest(cia)
    for mod in chosen.mods:
        out += b'mod\t%s\t%s\n' % (os.fsencode(mod.name), os.fsencode(mod.root))
    return out


def parse(content):
    """(Set, the game's title), or None when this is no content text."""
    if len(content) > MAX_TEXT or not content.endswith(b'\n'): return None
    lines = content[:-1].split(b'\n')
    if lines[0] != b'rgds-content\t1': return None
    out, title = Set(), None
    for line in lines[1:]:
        f = line.split(b'\t')
        if f[0] == b'title' and len(f) == 2:
            title = _number(f[1], 16)
        elif f[0] == b'id' and len(f) == 2:
            out.recorded = f[1].decode('ascii', 'replace')
        elif (f[0], len(f)) in ((b'update', 4), (b'extra', 5)):
            own = title if f[0] == b'update' else _number(f[1], 16)
            version, size = map(_number, f[-3:-1])
            if None in (own, version, size): return None
            path = Path(os.fsdecode(f[-1]))
            if f[0] == b'update':
                own = UPDATE_HIGH << 32 | own & 0xffffffff
                out.update = Cia(path, UPDATE, title=own, version=version, size=size)
            else:
                out.extra.append(Cia(path, EXTRA, title=own, version=version, size=size))
        elif f[0] == b'mod' and len(f) == 3:
            out.mods.append(Mod(os.fsdecode(f[1]), Path(os.fsdecode(f[2]))))
        else:
            return None
    return (out, title) if title is not None and out.recorded else None


def state_text(state):
    """The content text at the end of a save point made with updates, extra content or mods; None: made without."""
    try:
        with open(state, 'rb') as stream:
            size = stream.seek(0, os.SEEK_END)
            if size < 12: return None
            tail = _bytes(stream, size - 12, 12)
            length = _le(tail, 0, 4)
            if tail[4:] != TRAILER or length > MAX_TEXT or length > size - 12: return None
            return _bytes(stream, size - 12 - length, length)
    except OSError:
        return None


def state_id(state):
    """'plain', the id, or 'unknown' for a text this version cannot read."""
    content = state_text(state)
    if content is None: return 'plain'
    made = parse(content)
    return made[0].recorded if made else 'unknown'


def still_there(chosen):
    """Every file and folder is there and is the same one."""
    for cia in ([chosen.update] if chosen.update else []) + chosen.extra:
        now = read_cia(cia.path)
        if now is None or replace(now, kind=cia.kind, items=cia.items) != cia: return False
    if not all(_real_dir(mod.root) for mod in chosen.mods): return False
    return chosen.id() == chosen.fresh_id()


def differs(state, chosen):
    """Would this save point be refused by a game started with the set, or miss extra content it was made with?"""
    if not _real_file(state): return False
    content = state_text(state)
    if content is None: return chosen.id() != 'plain'
    made = parse(content)
    if made is None or made[0].recorded != chosen.id(): return True
    return not {cia.title for cia in made[0].extra} <= {cia.title for cia in chosen.extra}


def engine_folder(engines=ENGINES):
    """The installed 3DS engine: a copy on the data partition goes before the system's. RGDS_3DS_ENGINE names one in
    tests."""
    own = os.environ.get('RGDS_3DS_ENGINE')
    return next((folder for folder in ([Path(own)] if own else engines) if (folder / 'run.sh').is_file()), None)


def engine_has(engine, feature):
    """What this engine can do: a line "<feature> 1" in its features file. An older engine has no such file."""
    return feature.encode() + b' 1' in _read_all(Path(engine) / 'features').split(b'\n')
