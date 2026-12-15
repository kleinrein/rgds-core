"""RomM covers and explicit, per-player battery save sync for installed games."""
import hashlib
import os
from pathlib import Path
import secrets
import tempfile
from urllib.parse import quote, urlsplit, unquote, urlencode

from fields import read_fields, write_fields
from library import game_key
from profiles import device_root, player_root

LIMIT = 16 << 20


def link_path(data, source, ident):
    return device_root(data) / 'network/romm' / source.id / (ident + '.ini')


def detail(source, path):
    entry = source.stat(path)
    ident = path.split('/')[0]
    row = source.json('/roms/' + ident)
    if (
        not isinstance(row, dict) or str(row.get('id')) != ident or row.get('fs_name') != entry.name
        or row.get('fs_size_bytes') != entry.size
    ):
        raise ValueError('RomM game changed. Refresh the platform.')
    return row


def read_bytes(response, limit):
    data = response.read(limit + 1)
    if not data or len(data) > limit or response.length:
        raise ValueError('Invalid or incomplete RomM file.')
    return data


def cover(data, source, rom, row):
    from scraper import image_to_bmp, ScraperError
    raw = row.get('path_cover_large') or row.get('path_cover_small')
    if not raw or not isinstance(raw, str):
        raise ValueError('No cover on RomM.')
    url = urlsplit(raw)
    path = unquote(url.path).lstrip('/')
    if (
        url.scheme or url.netloc or not path.startswith(('assets/', 'resources/')) or '..' in path.split('/')
        or '\\' in path
    ):
        raise ValueError('Expected a cover on this RomM server.')
    with source.request('/' + quote(path), asset=True) as response:
        image = read_bytes(response, 8 << 20)
    item = device_root(data) / 'library' / game_key(rom)
    try:
        image_to_bmp(image, item / 'box.bmp')
    except ScraperError as error:
        raise ValueError(str(error)) from None
    info = item / 'info.ini'
    write_fields(info, dict(read_fields(info), provider='RomM', provider_id=row['id'], sharp_checked=1))
    return 'RomM cover saved.'


def installed(data, source, path, rom, system):
    ident = path.split('/')[0]
    write_fields(link_path(data, source, ident), dict(path=path, rom=rom, system=system))
    if not (device_root(data) / 'library' / game_key(rom) / 'box.bmp').exists():
        cover(data, source, rom, detail(source, path))


def battery(player, rom, system):
    import dsiware
    if system == 'nds' and rom.suffix.lower() == '.nds' and not dsiware.kind(rom):
        folder = player / 'emulators/rgds-experimental/saves'
    elif system in ('gba', 'gb', 'gbc', 'nes', 'snes', 'md', 'sms', 'gg', 'n64', 'pce', 'ngp', 'wonderswan', 'vb'):
        folder = player / 'emulators/rgds-play/saves' / system
    else:
        raise ValueError('This game does not support single-file save sync.')
    return folder / (rom.stem + '.sav')


def remote_save(source, row, filename):
    saves = row.get('user_saves')
    if not isinstance(saves, list):
        raise ValueError('RomM did not return your saves.')
    matches = []
    for save in saves:
        if not isinstance(save, dict) or save.get('rom_id', row['id']) != row['id']:
            continue
        name = save.get('file_name') or save.get('fs_name')
        if name == filename and type(save.get('id')) is int:
            matches.append(save)
    if not matches:
        if saves:
            raise ValueError('No matching .sav on RomM. Check the save format.')
        return None
    latest = max(matches, key=lambda item: (str(item.get('updated_at') or item.get('created_at') or ''), item['id']))
    with source.request(f'/saves/{latest["id"]}/content') as response:
        data = read_bytes(response, LIMIT)
    if latest.get('file_size_bytes', len(data)) != len(data):
        raise ValueError('RomM save size mismatch.')
    return data


def upload(source, ident, name, data):
    boundary = secrets.token_hex(20)
    body = (
        f'--{boundary}\r\nContent-Disposition: form-data; name="saveFile"; filename="{name}"\r\n'
        'Content-Type: application/octet-stream\r\n\r\n'
    ).encode() + data + f'\r\n--{boundary}--\r\n'.encode()
    query = urlencode(dict(rom_id=ident, overwrite='false'))
    with source.request('/saves?' + query, body=body, content_type='multipart/form-data; boundary=' + boundary):
        pass


def atomic(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, pending = tempfile.mkstemp(dir=path.parent)
    try:
        with os.fdopen(fd, 'wb') as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(pending, path)
    finally:
        Path(pending).unlink(missing_ok=True)


def digest(data):
    return hashlib.sha256(data).hexdigest() if data is not None else ''


def local_bytes(save):
    if not save.exists():
        return None
    if not 0 < save.stat().st_size <= LIMIT:
        raise ValueError('Invalid local save size.')
    return save.read_bytes()


def run(data, player, source, path, mode):
    entry = source.stat(path)
    ident = path.split('/')[0]
    link = read_fields(link_path(data, source, ident))
    if not link:
        # Downloads made before cover and save support still have their exact destination in the queue.
        from transfers import Queue
        for job in reversed(Queue(data).read()['jobs']):
            if (
                job['source'] == source.id and job['path'] == path and job['to'] == 'library' and job['state'] == 'done'
                and job['system']
            ):
                link = dict(path=path, rom=job['placed'], system=job['system'])
                write_fields(link_path(data, source, ident), link)
                break
    rom = Path(link.get('rom', ''))
    if link.get('path') != path or not rom.is_file() or rom.stat().st_size != entry.size:
        raise ValueError('Add this game to the library first.')
    row = detail(source, path)
    if mode == 'cover':
        return cover(data, source, rom, row)
    save = battery(player, rom, link['system'])
    history = player / 'library' / game_key(rom) / 'romm' / source.id / ident
    state = history / 'sync.ini'
    previous = read_fields(state).get('sha256')
    local = local_bytes(save)
    name = Path(entry.name).stem + '.sav'
    remote = remote_save(source, row, name)
    if player_root(data) != player or local_bytes(save) != local:
        raise ValueError('Player or save changed. Try again.')
    if local is None and remote is None:
        raise ValueError('No in-game save yet.')
    if local and remote and len(local) != len(remote):
        raise ValueError('Save sizes differ. Check the format.')
    if local == remote:
        message = 'Saves already match.'
    else:
        if mode == 'sync':
            if local is None or (remote is not None and digest(local) == previous):
                mode = 'download'
            elif remote is None or digest(remote) == previous:
                mode = 'upload'
            else:
                raise ValueError('Saves differ. Choose handheld or RomM.')
        if mode == 'upload':
            if local is None:
                raise ValueError('No handheld save to upload.')
            if remote is not None:
                atomic(history / (digest(remote) + '.sav'), remote)
            upload(source, ident, name, local)
            message = 'Save uploaded to RomM.'
        else:
            if remote is None:
                raise ValueError('No RomM save to download.')
            if local is not None:
                atomic(history / (digest(local) + '.sav'), local)
            atomic(save, remote)
            local = remote
            message = 'RomM save downloaded. Start fresh.'
    write_fields(state, dict(sha256=digest(local)))
    return message
