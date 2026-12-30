"""Browser transfers while the Beam sheet is open. Only the handheld can enable downloads."""
import errno
import json
import os
from pathlib import Path
import re
import secrets
import threading
import time
import shutil
from urllib.parse import quote, urlsplit
import zipfile
import zlib

import album_share
import ctr_content
import dsiware
from fields import write_fields
from library import game_key
import switch_game
from play_options import SYSTEMS, FOLDER_EXTENSIONS
from port_files import serve, Handler, Refused, clean_parts, free_bytes, mount_type, FAT_LIMIT, SPARE_BYTES
from profiles import player_root

MEDIA = {
    'music': 'mp3 flac aac m4a ogg opus wav aiff aif wma ape wv mpc tta ac3 mod xm s3m it',
    'videos': 'mkv mp4 m4v webm avi mov ts m2ts mpg wmv flv ogv 3gp vob srt vtt ass',
    'books': 'pdf epub mobi fb2 xps cbz cbt txt svg',
}
BIOS = {
    Path(name).name.lower(): name
    for name in (
        'scph5501.bin scph5500.bin scph5502.bin syscard3.pce bios_CD_U.bin bios_CD_E.bin bios_CD_J.bin '
        'colecovision.rom exec.bin grom.bin dc/dc_boot.bin dc/dc_flash.bin saturn_bios.bin sega_101.bin mpr-17933.bin 5200.rom lynxboot.img '
        'bios9.bin bios7.bin dsi_bios9.bin dsi_bios7.bin'
    ).split() + ['7800 BIOS (U).rom']
}
GAMES = dict(SYSTEMS, nds=('.nds', '.dsi', '.srl', '.cia'))
LABELS = dict(
    nds='Nintendo DS',
    gba='Game Boy Advance',
    gb='Game Boy',
    gbc='Game Boy Color',
    psx='PlayStation',
    ps2='PlayStation 2',
    zxnext='ZX Spectrum Next',
    dc='Dreamcast',
    saturn='Saturn',
    md='Mega Drive',
    segacd='Mega-CD',
    pcecd='PC Engine CD',
    sms='Master System',
    arcade='Arcade',
    switch='Nintendo Switch',
    **{'3ds': 'Nintendo 3DS'}
)

# What Updates & mods > Add files (--game) takes for its game.
ADDONS = 'Send an update or extra content (.cia), a mod (.zip) or cheat codes (.txt).'
ADDON_WORDS = {
    'encrypted': 'This file is encrypted. Copy the decrypted file instead.',
    'broken': 'This file is damaged. Copy it again.',
    'empty': 'There is nothing in this mod the game can use.',
    'nospace': 'Not enough space on the card.',
}
ADDON_KEYS = ('addon', 'addon_name', 'addon_title', 'addon_fault')
MOD_BYTES = 4 << 30
CODES_BYTES = 1 << 20  # as much as the engine reads
CLOSE_SECONDS = .4  # the launcher gives a session one second to end


class NotTaken(Refused):
    """A file for a 3DS game that nothing can be done with; it is not kept."""
    def __init__(self, fault):
        super().__init__(ADDON_WORDS[fault])
        self.fault = fault


class Closing(Refused):
    """The page is closed while a mod is unpacked."""
    def __init__(self):
        super().__init__('Beam was closed.', 503)


def free_name(path):
    """path, or the first of "name (2).ext", "name (3).ext"... that is not taken."""
    found, index = path, 2
    while found.exists():
        found = path.with_name('%s (%d)%s' % (path.stem, index, path.suffix))
        index += 1
    return found


def mod_members(archive, title):
    """([(member, path in the mod)], the title the mod says it is for, else title) of a mod's .zip, without the folders
    it is wrapped in."""
    found = []
    for info in archive.infolist():
        if info.is_dir(): continue
        name = info.filename.replace('\\', '/')
        link = (info.external_attr >> 16) & 0o170000 == 0o120000
        if link or info.flag_bits & 1 or name.startswith('/'): raise NotTaken('broken')
        parts = clean_parts(name)  # refuses ".."
        if parts: found.append((info, parts))
    if len(found) > ctr_content.MAX_FILES or sum(info.file_size for info, _ in found) > MOD_BYTES:
        raise NotTaken('broken')
    while True:
        folders = {parts[0] for _, parts in found if len(parts) > 1}
        files = {parts[0].lower() for _, parts in found if len(parts) == 1}
        if len(folders) != 1 or folders & {'romfs', 'exefs', 'luma'} or files & set(ctr_content.MOD_FILES): break
        folder = folders.pop()
        if re.fullmatch('00040000[0-9A-Fa-f]{8}', folder): title = int(folder, 16)
        found = [(info, parts[1:]) for info, parts in found if len(parts) > 1]  # a readme beside it is left out
    inside = {parts[2] for _, parts in found if parts[:2] == ['luma', 'titles'] and len(parts) > 3}
    inside = {int(name, 16) for name in inside if re.fullmatch('00040000[0-9A-Fa-f]{8}', name)}
    return found, title if title in inside or not inside else min(inside)


def unpack_mod(path, mods, name, title, progress=lambda done, total: None):
    """Unpack a mod's .zip to mods/<TITLEID>/<name>/: (its folder, the title it is for). progress may raise to stop it."""
    try:
        with zipfile.ZipFile(path) as archive:
            members, title = mod_members(archive, title)
            folder = mods / ('%016X' % title)
            folder.mkdir(parents=True, exist_ok=True)
            total, done = sum(info.file_size for info, _ in members), 0
            if total + SPARE_BYTES > free_bytes(folder): raise NotTaken('nospace')
            pending = folder / ('.' + secrets.token_hex(12) + '.pending')
            try:
                for info, parts in members:
                    target = pending.joinpath(*parts)
                    target.parent.mkdir(parents=True, exist_ok=True)
                    with archive.open(info) as source, target.open('xb') as out:
                        while block := source.read(1 << 20):
                            progress(done, total)
                            out.write(block)
                            done += len(block)
                progress(done, total)
                fault = ctr_content.read_mod(pending, title).fault
                if fault != ctr_content.NONE: raise NotTaken(fault if fault in ADDON_WORDS else ctr_content.EMPTY)
                dest = free_name(folder / name)
                pending.rename(dest)
                return dest, title
            finally:
                shutil.rmtree(pending, ignore_errors=True)
    except (NotTaken, Closing):
        raise
    except (Refused, zipfile.BadZipFile, NotImplementedError, EOFError, ValueError, FileExistsError, zlib.error):
        raise NotTaken('broken') from None
    except OSError as error:
        if error.errno != errno.ENOSPC: raise
        raise NotTaken('nospace') from None


def choices(parts, game=None):
    name = parts[-1].lower()
    ext = Path(name).suffix
    if game or ext == '.cia': return ['3ds']  # Library.shelve reads what it is
    if name in BIOS: return ['bios']
    if ext == '.png':
        if name.endswith('.p8.png') or 'pico8' in (p.lower() for p in parts[:-1]): return ['pico8']
        return ['inbox']
    if name.endswith('.rgdssave.zip') or name.startswith('save-backup-'): return ['inbox']
    for kind, formats in MEDIA.items():
        if ext[1:] in formats.split(): return [kind]
    options = []
    for system, formats in GAMES.items():
        if system == 'switch' and not switch_game.engine().is_dir(): continue  # an image without it
        if ext in formats + FOLDER_EXTENSIONS.get(system, ()) or ext in ('.zip', '.7z'):
            shelf = 'sms' if system in ('gg', 'sg') else system
            if shelf not in options: options.append(shelf)
    if ext == '.bin': options.extend(['psx', 'ps2', 'dc', 'segacd', 'pcecd'])
    if ext == '.zip': options.append('books')
    for parent in reversed(parts[:-1]):
        if parent.lower() in options: return [parent.lower()]
    return options or ['inbox']


class Library:
    def __init__(self, data, card, game=None):
        self.data, self.card = data.resolve(), card.resolve()
        self.game = game
        self.player = player_root(self.data)
        self.downloads = False
        self.jobs = {}
        self.received = self.bytes = 0
        self.theme = ''
        self.closing = threading.Event()
        self.unpacking = threading.Lock()

    def appearance(self, palette, pixel, still):
        # Only validated numeric colours enter the inline stylesheet, never a device name or a file name.
        keys = ('bg', 'panel', 'slot', 'ink', 'muted', 'accent', 'on', 'line')
        style = ''
        if re.fullmatch('[0-9a-fA-F]{48}', palette):
            style = ''.join(f'--{key}:#{palette[i*6:i*6+6]};' for i, key in enumerate(keys))
        self.theme = f'style="{style}" class="{"pixel" if pixel else ""} {"still" if still else ""}"'

    def artwork(self, path, target):
        # Render only on the handheld. The browser has access to bundled system icons, never the cover cache.
        if target in GAMES:
            for cover in (
                self.player / 'library' / game_key(path) / 'box.bmp', path.parent / 'Imgs' / (path.stem + '.png')
            ):
                if cover.is_file() and cover.resolve() == cover: return str(cover)
        return ''

    def sweep(self):
        """Remove what a session that was killed left half done; the thread that does it."""
        shelves = {self.card / 'roms/3ds', self.addons_folder()}
        left = [path for shelf in shelves for path in (shelf / 'mods').glob('*/.*.pending')]
        for folder in [shelf / name for shelf in shelves
                       for name in ('updates', 'mods')] + [self.player / 'emulators/rgds-play/cheats/3ds']:
            left += folder.glob('.beam-*.part')
        left = [path for path in left if re.fullmatch(r'\.(beam-)?[0-9a-f]{24}\.(pending|part)', path.name)]

        def remove():
            for path in left:
                if path.is_dir(): shutil.rmtree(path, ignore_errors=True)
                else: path.unlink(missing_ok=True)

        thread = threading.Thread(target=remove, daemon=True)
        thread.start()
        return thread

    def unpack(self, part, mods, name, title, progress):
        def step(done, total):
            if self.closing.is_set(): raise Closing()
            progress(done, total)

        with self.unpacking:
            return unpack_mod(part, mods, name, title, step)

    def close(self):
        self.closing.set()
        if self.unpacking.acquire(timeout=CLOSE_SECONDS): self.unpacking.release()
        for job in list(self.jobs.values()):
            if not job.get('saved'):
                job['part'].unlink(missing_ok=True)

    def toggle_downloads(self, status):
        self.downloads = not self.downloads
        status.update(force=True, downloads=int(self.downloads))

    def destination(self, parts, target):
        if self.game or parts[-1].lower().endswith('.cia'): return self.addon_part(parts)
        options = choices(parts)
        if target not in options and target != 'inbox': raise Refused('Choose a destination.')
        base = self.card
        if target == 'bios':
            path = base / 'rgds' / 'bios' / BIOS[parts[-1].lower()]
        else:
            if parts[0].lower() == target and len(parts) > 1: parts = parts[1:]
            folder = base / 'roms' if target in GAMES else base
            path = (folder / target).joinpath(*parts)
        if any(p.startswith('.') for p in parts) or path.resolve() != path:
            raise Refused('Hidden files and links are not supported.')
        return path

    def addons_folder(self):
        """The 3DS games folder updates, extra content and mods go into: the card's, unless the game does not look
        there."""
        folder = self.card / 'roms/3ds'
        if not self.game: return folder
        looked_in = ctr_content.roots(self.game)
        return folder if any(root.resolve() == folder.resolve() for root in looked_in) else looked_in[0]

    def addon_part(self, parts):
        """Where a file for a 3DS game is received; shelve moves it on once it can be read."""
        name = parts[-1]
        if name.startswith('.'): raise Refused('Hidden files and links are not supported.')
        folder = {
            '.cia': self.addons_folder() / 'updates',
            '.zip': self.addons_folder() / 'mods',
            '.txt': self.player / 'emulators/rgds-play/cheats/3ds'
        }.get(Path(name).suffix.lower())
        if not folder: raise Refused(ADDONS)
        return folder / name

    def is_addon(self, path):
        return bool(self.game) or path.suffix.lower() == '.cia'

    @staticmethod
    def not_taken(path, fault):
        return dict.fromkeys(ADDON_KEYS, '') | dict(addon='refused', addon_name=path.name, addon_fault=fault)

    def shelve(self, part, path, progress=lambda done, total: None):
        """Put a file for a 3DS game where it belongs: (where it is now, what the launcher says about it)."""
        own = ctr_content.game_title(self.game) if self.game else 0
        kind = path.suffix.lower()
        if kind == '.txt':
            if part.stat().st_size > CODES_BYTES: raise NotTaken('broken')
            dest = path.with_name('%016X.txt' % own)
            # The engine reads one file of codes, so the new one takes the name and the old one steps aside.
            if dest.exists(): dest.rename(free_name(dest))
            part.rename(dest)
            return dest, dict(addon='codes', addon_name=path.name, addon_title='%016X' % own)
        if kind == '.zip':
            name = path.stem.encode()[:ctr_content.MAX_NAME - 8].decode(errors='ignore').strip(' .') or 'Mod'
            dest, title = self.unpack(part, path.parent, name, own, progress)
            part.unlink()
            fields = dict(addon='mod', addon_name=dest.name, addon_title='%016X' % title)
        else:
            cia, shelf = ctr_content.read_cia(part), dsiware.cia_shelf(part)
            if self.game and not (cia and cia.title): raise NotTaken('broken')
            if shelf != 'nds' and cia.fault != ctr_content.NONE: raise NotTaken(cia.fault)
            folder = self.card / 'roms/nds' if shelf == 'nds' else self.addons_folder() / shelf[4:]
            folder.mkdir(parents=True, exist_ok=True)
            dest = free_name(folder / path.name)
            part.rename(dest)
            if not self.game and (shelf == 'nds' or cia.kind == ctr_content.OTHER): return dest, {}
            title = cia.title
            fields = dict(addon=cia.kind, addon_name=dest.name, addon_title='%016X' % title)
        low, own_low = title & 0xffffffff, own & 0xffffffff
        belongs = low >> 8 == own_low >> 8 if title >> 32 == ctr_content.EXTRA_HIGH else low == own_low
        if fields['addon'] == ctr_content.OTHER or (self.game and not belongs and fields['addon'] != ctr_content.GAME):
            fields.update(addon='refused', addon_fault='wronggame')  # kept, for the game it is for
        return dest, fields

    def exports(self):
        if not self.downloads: raise Refused('Enable downloads on the handheld first.', 403)
        files = {}
        if self.player == self.data:
            for path in sorted((self.data / 'exports').glob('*.zip'), reverse=True):
                if path.name.startswith('save-backup-') or path.name.endswith('.rgdssave.zip'):
                    files['save/' + path.name] = (path, path.name)
        if player_root(self.data) != self.player: raise Refused('Profile changed. Reopen Beam.', 403)
        for item in album_share.listing(self.player):
            path = album_share.picture(self.player, quote(item['id']))
            files[item['id']] = (path, album_share.download_name(self.player, path))
        return {key: (p, name) for key, (p, name) in files.items() if p.is_file() and p.resolve() == p}


class BeamHandler(Handler):
    def log_message(self, *args):
        pass  # the QR link contains the pairing code

    def check_pair(self):
        if not self.authorised(): raise Refused('Scan again or enter the new code.', 401)

    def get(self):
        route = urlsplit(self.path).path
        if route == '/':
            return self.reply(
                200,
                Path(__file__).with_name('beam.html'
                                         ).read_text().replace('data-beam-theme', self.server.ports.theme, 1).encode(),
                'text/html; charset=utf-8', [
                    (
                        'Content-Security-Policy', "default-src 'self'; style-src 'unsafe-inline'; "
                        "script-src 'unsafe-inline'; frame-ancestors 'none'"
                    )
                ]
            )
        self.check_pair()
        lib = self.server.ports
        if route == '/system':
            system = self.query().get('id', '')
            if system not in GAMES: raise Refused('No matching system.', 404)
            icon = Path(__file__).resolve().parents[1] / 'assets/systems' / (system + '.bmp')
            if not icon.is_file(): raise Refused('No icon available.', 404)
            return self.reply(200, icon.read_bytes(), 'image/bmp')
        if route == '/info':
            return self.reply(200, dict(free=free_bytes(lib.card), downloads=lib.downloads, labels=LABELS))
        if route == '/files':
            return self.reply(200, [dict(key=k, name=n, size=p.stat().st_size) for k, (p, n) in lib.exports().items()])
        if route == '/download':
            item = lib.exports().get(self.query().get('key'))
            if not item: raise Refused('File unavailable.', 404)
            path, name = item
            with path.open('rb') as source:
                self.send_response(200)
                self.send_header('Content-Disposition', "attachment; filename*=UTF-8''" + quote(name))
                self.send_header('Content-Type', 'application/octet-stream')
                self.send_header('Cache-Control', 'no-store')
                self.send_header('Content-Length', str(os.fstat(source.fileno()).st_size))
                self.end_headers()
                shutil.copyfileobj(source, self.wfile, 256 * 1024)
            return
        raise Refused('File unavailable.', 404)

    def post(self):
        route = urlsplit(self.path).path
        if route == '/api/pair': return super().post()
        self.check_pair()
        if route != '/plan': raise Refused('Unknown request.', 404)
        names = json.loads(self.rfile.read(self.read_body(2 << 20)))
        if not isinstance(names, list) or len(names) > 10000: raise Refused('Choose a smaller group of files.')
        result = []
        for name in names:
            if not isinstance(name, str): raise Refused('A file needs a name.')
            parts = clean_parts(name)
            result.append(choices(parts, self.server.ports.game) if parts else [])
        self.reply(200, result)

    def put(self):
        self.check_pair()
        if urlsplit(self.path).path != '/send': raise Refused('Unknown request.', 404)
        lib, q = self.server.ports, self.query()
        parts = clean_parts(q.get('path', ''))
        if not parts: raise Refused('Choose another file.')
        target = q.get('target')
        path = lib.destination(parts, target)
        length = self.read_body(4 << 20)
        size, offset = int(q.get('size', -1)), int(q.get('offset', -1))
        ident = q.get('id', '')
        if not ident or len(ident) > 80 or offset < 0 or not length or offset + length > size:
            raise Refused('Invalid file or position.')
        with self.server.file_lock('beam'):
            job = lib.jobs.get(ident)
            if not job:
                if offset: raise Refused('Select this file again.')
                path.parent.mkdir(parents=True, exist_ok=True)
                if size > FAT_LIMIT and mount_type(path.parent) in ('vfat', 'msdos', 'fat'):
                    raise Refused('This card cannot hold a file over 4 GB.')
                if size + SPARE_BYTES > free_bytes(path.parent):
                    if lib.is_addon(path): self.server.status.update(force=True, **lib.not_taken(path, 'nospace'))
                    raise Refused('Not enough space on the card.')
                if target == 'bios' and path.exists(): raise Refused('This BIOS is already installed.')
                part = path.with_name('.beam-' + secrets.token_hex(12) + '.part')
                part.touch(exist_ok=False)
                job = lib.jobs[ident] = dict(
                    path=path, size=size, part=part, offset=0, started=time.monotonic(), art=lib.artwork(path, target)
                )
            if (path, size) != (job['path'], job['size']): raise Refused('Choose the file again.')
            if offset != job['offset'] or 'saved' in job:
                # A retry after a lost response still has a request body. Consume it before acknowledging.
                self.rfile.read(length)
                return self.reply(200, dict(offset=job['offset'], saved=job.get('saved')))
            self.receive(job, length, target)

    def receive(self, job, length, target):
        lib, status = self.server.ports, self.server.status
        part, path = job['part'], job['path']
        with part.open('r+b') as out:
            out.truncate(job['offset'])
            out.seek(job['offset'])
            remaining = length
            while remaining:
                block = self.rfile.read(min(remaining, 256 << 10))
                if not block: raise Refused('Connection interrupted.')
                out.write(block)
                remaining -= len(block)
                elapsed = time.monotonic() - job['started']
                rate = int(out.tell() / elapsed) if elapsed >= .25 else 0
                status.update(
                    state='receiving',
                    file=path.name,
                    done=out.tell(),
                    total=job['size'],
                    target=target,
                    rate=rate,
                    art=job['art']
                )
            if out.tell() == job['size']:
                out.flush()
                os.fsync(out.fileno())
        end = job['offset'] + length
        if end == job['size']:
            addon = dict.fromkeys(ADDON_KEYS, '')
            if lib.is_addon(path):
                try:
                    # The bar starts again: a large mod takes as long to unpack as to send.
                    dest, found = lib.shelve(
                        part, path, lambda done, total: status.
                        update(state='receiving', file=path.name, done=done, total=total, rate=0)
                    )
                except NotTaken as refused:
                    del lib.jobs[next(ident for ident, known in lib.jobs.items() if known is job)]
                    part.unlink(missing_ok=True)
                    status.update(
                        force=True,
                        state='received' if lib.received else 'connected',
                        **lib.not_taken(path, refused.fault)
                    )
                    raise
                addon.update(found)
                if addon['addon'] in ('', ctr_content.GAME): target = 'nds' if dest.parent.name == 'nds' else '3ds'
                else: target = ''
            else:
                if target == 'bios' and path.exists(): raise Refused('This BIOS is already installed.')
                dest = free_name(path)
                part.rename(dest)
            lib.received += 1
            lib.bytes += end
            job['saved'] = dest.name
            if lib.received == 1:
                write_fields(lib.data / 'session/beam-received.ini', {'files': 1}, durable=False)
            if target in GAMES:
                status.update(game_system=target)
            status.update(force=True, state='received', file=dest.name, received=lib.received, bytes=lib.bytes, **addon)
        job['offset'] = end
        self.reply(200, dict(offset=end, saved=job.get('saved')))


def serve_beam(args):
    library = Library(args.data, args.beam, getattr(args, 'game', None))
    library.appearance(getattr(args, 'palette', ''), getattr(args, 'pixel', False), getattr(args, 'still', False))
    library.sweep()
    if args.hotspot:
        import beam_hotspot
        return beam_hotspot.run(args, lambda ap: serve(args, library, BeamHandler, ap))
    return serve(args, library, BeamHandler)
