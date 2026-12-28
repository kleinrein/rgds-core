"""An Android app's file as it comes: a plain .apk, or an archive of its parts (.apks, .xapk, .apkm, which are zips with
the app's splits and sometimes its data, .obb). Its package name, its icon, and which parts this handheld needs."""
import io
import re
import struct
import zipfile

SUFFIXES = ('.apk', '.apks', '.xapk', '.apkm')
ICON, SPLIT = 0x01010002, 'split'
LARGEST_ICON = 8 << 20


class Part:
    """One .apk inside the file: `name` in the archive, or None when the file itself is the app."""
    def __init__(self, name, size, package, split):
        self.name, self.size, self.package, self.split = name, size, package, split


def _strings(pool):
    header, _, count, _, flags, start = struct.unpack_from('<HIIIII', pool, 2)
    found = []
    for offset in struct.unpack_from(f'<{count}I', pool, header):
        at = start + offset
        if flags & 0x100:  # UTF-8: its length twice, in characters and in bytes, each one or two bytes
            at += 2 if pool[at] & 0x80 else 1
            length = pool[at]
            at += 1
            if length & 0x80:
                length = (length & 0x7f) << 8 | pool[at]
                at += 1
            found.append(pool[at:at + length].decode('utf-8', 'replace'))
        else:
            length, = struct.unpack_from('<H', pool, at)
            at += 2
            if length & 0x8000:
                length = (length & 0x7fff) << 16 | struct.unpack_from('<H', pool, at)[0]
                at += 2
            found.append(pool[at:at + length * 2].decode('utf-16-le', 'replace'))
    return found


def _chunks(data, at, end):
    while at + 8 <= end:
        kind, header, size = struct.unpack_from('<HHI', data, at)
        if size < 8 or at + size > end:
            raise ValueError('a broken chunk')
        yield kind, at, header, size
        at += size


def elements(data):
    """Each element of a binary XML file: (its name, {attribute's name or resource id: (type, value or string)})."""
    kind, header, size = struct.unpack_from('<HHI', data, 0)
    if kind != 3:
        raise ValueError('not binary XML')
    strings, ids = [], ()
    for kind, at, header, length in _chunks(data, header, min(size, len(data))):
        if kind == 1:
            strings = _strings(data[at:at + length])
        elif kind == 0x180:
            ids = struct.unpack_from(f'<{(length - header) // 4}I', data, at + header)
        elif kind == 0x102:
            name, start, each, count = struct.unpack_from('<IHHH', data, at + 20)
            attributes = {}
            for i in range(count):
                _, key, raw, _, _, form, value = struct.unpack_from('<IIIHBBI', data, at + 16 + start + i * each)
                word = strings[raw if raw != 0xffffffff else value] if form == 3 else value
                attributes[strings[key]] = (form, word)
                if key < len(ids):
                    attributes[ids[key]] = (form, word)
            yield strings[name], attributes


def _table(data):
    """resources.arsc: {resource id: [(density, type, value or string)]}."""
    found, strings = {}, []
    _, header, size = struct.unpack_from('<HHI', data, 0)
    for kind, at, header, length in _chunks(data, header, min(size, len(data))):
        if kind == 1:
            strings = _strings(data[at:at + length])
        elif kind == 0x200:
            package, = struct.unpack_from('<I', data, at + 8)
            for kind, inner, header, size in _chunks(data, at + header, at + length):
                if kind == 0x201:
                    _entries(data, inner, header, package, strings, found)
    return found


def _entries(data, at, header, package, strings, found):
    number, flags, _, count, start, config = struct.unpack_from('<BBHIII', data, at + 8)
    density, = struct.unpack_from('<H', data, at + 20 + 14) if config >= 16 else (0,)
    for i in range(count):
        if flags & 1:  # sparse
            entry, offset = struct.unpack_from('<HH', data, at + header + i * 4)
            offset *= 4
        elif flags & 2:  # 16-bit offsets
            entry, offset = i, struct.unpack_from('<H', data, at + header + i * 2)[0]
            offset = 0xffffffff if offset == 0xffff else offset * 4
        else:
            entry, offset = i, struct.unpack_from('<I', data, at + header + i * 4)[0]
        if offset == 0xffffffff:
            continue
        place = at + start + offset
        size, marks = struct.unpack_from('<HH', data, place)
        if marks & 8:  # compact: the value follows its flags
            form, value = marks >> 8, struct.unpack_from('<I', data, place + 4)[0]
        elif marks & 1:  # a style or the like
            continue
        else:
            form, value = struct.unpack_from('<xxxBI', data, place + size)
        found.setdefault(package << 24 | number << 16 | entry,
                         []).append((density, form, strings[value] if form == 3 and value < len(strings) else value))


def _part(archive, name, size):
    for tag, attributes in elements(archive.read('AndroidManifest.xml')):
        if tag == 'manifest':
            package = attributes['package'][1]
            if not re.fullmatch(r'[A-Za-z]\w*(\.[A-Za-z]\w*)+', package, re.ASCII):
                raise ValueError('a strange package name')
            return Part(name, size, package, str(attributes[SPLIT][1]) if SPLIT in attributes else '')
    raise ValueError('no manifest')


WRONG = (OSError, KeyError, IndexError, ValueError, TypeError, struct.error, zipfile.BadZipFile, RuntimeError, EOFError)


class App:
    """Raises ValueError for a file that is no complete app."""
    def __init__(self, path):
        self.path, self.data = path, []
        try:
            with zipfile.ZipFile(path) as archive:
                names = {info.filename: info for info in archive.infolist()}
                if 'AndroidManifest.xml' in names:
                    self.parts = [_part(archive, None, path.stat().st_size)]
                else:
                    self.parts = self._inside(archive, names)
                    self.data = [
                        info for name, info in names.items()
                        if re.fullmatch(r'(main|patch)\.\d+\.[\w.]+\.obb',
                                        name.rsplit('/', 1)[-1], re.ASCII)
                    ]
        except WRONG as error:
            raise ValueError(str(error)) from error
        base = [part for part in self.parts if not part.split]
        if len(base) != 1:
            raise ValueError('no complete app')
        self.base, self.package = base[0], base[0].package
        self.parts = self._wanted()

    @staticmethod
    def _inside(archive, names):
        parts = []
        for name, info in names.items():
            # bundletool's .apks also holds whole apps for old Androids (standalones) and for instant play
            if name.lower().endswith('.apk') and not re.match(r'(standalones|instant)/', name):
                with archive.open(info) as stream, zipfile.ZipFile(
                    io.BytesIO(stream.read()) if info.compress_type else stream
                ) as inner:
                    parts.append(_part(inner, name, info.file_size))
        return parts

    def _wanted(self):
        """Without the parts for other processors, and with one alone where both of ours are there."""
        kinds = {'arm64_v8a': [], 'armeabi_v7a': [], 'armeabi': [], 'x86': [], 'x86_64': [], 'mips': []}
        others, seen = [], set()
        for part in self.parts:
            if part.package != self.package or part.split in seen:
                continue
            seen.add(part.split)
            kind = re.search(r'(?:^|\.)(?:config\.)?(arm64_v8a|armeabi_v7a|armeabi|x86_64|x86|mips)$', part.split)
            (kinds[kind.group(1)] if kind else others).append(part)
        ours = kinds['arm64_v8a'] or kinds['armeabi_v7a'] or kinds['armeabi']
        if not ours and any(kinds.values()):
            raise ValueError('another processor')
        return others + ours

    def open(self, part):
        """Its bytes, as a stream to be closed."""
        if part.name is None:
            return open(self.path, 'rb')
        return zipfile.ZipFile(self.path).open(part.name)

    def icon(self):
        """The largest PNG or WebP of the app's icon, or None when it is only drawn by a program."""
        try:
            with self.open(self.base) as stream:
                with zipfile.ZipFile(stream if self.base.name is None else io.BytesIO(stream.read())) as archive:
                    return self._icon(archive)
        except WRONG:
            return None

    @staticmethod
    def _icon(archive):
        icon = None
        for tag, attributes in elements(archive.read('AndroidManifest.xml')):
            if tag == 'application':
                icon = attributes.get(ICON) or attributes.get('icon')
                break
        if not icon:
            return None
        table = _table(archive.read('resources.arsc'))

        def pictures(value, depth):
            form, word = value
            if form == 1 and depth < 5:
                for density, form, word in table.get(word, ()):
                    for found in pictures((form, word), depth + 1):
                        yield (density if density < 0xfffe else 0, found[1]) if not found[0] else found
            elif form == 3 and str(word).lower().endswith(('.png', '.webp')) and not str(word).endswith('.9.png'):
                yield 0, word

        found = sorted(pictures(icon, 0), key=lambda item: item[0], reverse=True)
        if not found:  # an adaptive icon alone: what lies in front, if that is a picture
            for _, form, word in table.get(icon[1], ()) if icon[0] == 1 else ():
                if form == 3 and str(word).endswith('.xml'):
                    for tag, attributes in elements(archive.read(word)):
                        if tag == 'foreground':
                            for value in attributes.values():
                                found += pictures(value, 0)
            found.sort(key=lambda item: item[0], reverse=True)
        if not found or archive.getinfo(found[0][1]).file_size > LARGEST_ICON:
            return None
        return archive.read(found[0][1])


def artwork(data, folder):
    """Each app's own icon as its library cover (library/<key>/box.bmp), where it has none yet."""
    from library import game_key
    from scraper import image_to_bmp
    made = 0
    for path in sorted(folder.rglob('*')) if folder.is_dir() else ():
        if path.suffix.lower() not in SUFFIXES or path.name.startswith('.') or not path.is_file():
            continue
        item = data / 'library' / game_key(path)
        mark = item / 'icon-tried'  # an app without a picture is not opened at every start
        if (item / 'box.bmp').is_file() or mark.is_file():
            continue
        try:
            item.mkdir(parents=True, exist_ok=True)
            icon = App(path).icon()
            if icon:
                image_to_bmp(icon, item / 'box.bmp')
                made += 1
            else:
                mark.touch()
        except Exception as error:  # a file the decoder refuses keeps the plain cartridge
            print(f'Android cover for {path.name}: {error}', flush=True)
            mark.touch()
    return made
