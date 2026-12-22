"""Browser transfers while the Beam sheet is open. Only the handheld can enable downloads."""
import json
import os
from pathlib import Path
import re
import secrets
import time
import shutil
from urllib.parse import quote, urlsplit

import album_share
from fields import write_fields
from library import game_key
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
        'colecovision.rom exec.bin grom.bin dc/dc_boot.bin dc/dc_flash.bin 5200.rom lynxboot.img '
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
    md='Mega Drive',
    segacd='Mega-CD',
    pcecd='PC Engine CD',
    sms='Master System',
    arcade='Arcade',
    **{'3ds': 'Nintendo 3DS'}
)


def choices(parts):
    name = parts[-1].lower()
    ext = Path(name).suffix
    if name in BIOS: return ['bios']
    if ext == '.png':
        if name.endswith('.p8.png') or 'pico8' in (p.lower() for p in parts[:-1]): return ['pico8']
        return ['inbox']
    if name.endswith('.rgdssave.zip') or name.startswith('save-backup-'): return ['inbox']
    for kind, formats in MEDIA.items():
        if ext[1:] in formats.split(): return [kind]
    options = []
    for system, formats in GAMES.items():
        if ext in formats + FOLDER_EXTENSIONS.get(system, ()) or ext in ('.zip', '.7z'):
            shelf = 'sms' if system in ('gg', 'sg') else system
            if shelf not in options: options.append(shelf)
    if ext == '.bin': options.extend(['psx', 'ps2', 'dc', 'segacd', 'pcecd'])
    if ext == '.zip': options.append('books')
    for parent in reversed(parts[:-1]):
        if parent.lower() in options: return [parent.lower()]
    return options or ['inbox']


class Library:
    def __init__(self, data, card):
        self.data, self.card = data.resolve(), card.resolve()
        self.player = player_root(self.data)
        self.downloads = False
        self.jobs = {}
        self.received = self.bytes = 0
        self.theme = ''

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

    def close(self):
        for job in list(self.jobs.values()):
            if not job.get('saved'):
                job['part'].unlink(missing_ok=True)

    def toggle_downloads(self, status):
        self.downloads = not self.downloads
        status.update(force=True, downloads=int(self.downloads))

    def destination(self, parts, target):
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
            result.append(choices(parts) if parts else [])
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
                if size + SPARE_BYTES > free_bytes(path.parent): raise Refused('Not enough space on the card.')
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
            dest, index = path, 2
            while dest.exists():
                if target == 'bios': raise Refused('This BIOS is already installed.')
                dest = path.with_name('%s (%d)%s' % (path.stem, index, path.suffix))
                index += 1
            part.rename(dest)
            lib.received += 1
            lib.bytes += end
            job['saved'] = dest.name
            if lib.received == 1:
                write_fields(lib.data / 'session/beam-received.ini', {'files': 1}, durable=False)
            if target in GAMES:
                status.update(game_system=target)
            status.update(force=True, state='received', file=dest.name, received=lib.received, bytes=lib.bytes)
        job['offset'] = end
        self.reply(200, dict(offset=end, saved=job.get('saved')))


def serve_beam(args):
    library = Library(args.data, args.beam)
    library.appearance(getattr(args, 'palette', ''), getattr(args, 'pixel', False), getattr(args, 'still', False))
    if args.hotspot:
        import beam_hotspot
        return beam_hotspot.run(args, lambda ap: serve(args, library, BeamHandler, ap))
    return serve(args, library, BeamHandler)
