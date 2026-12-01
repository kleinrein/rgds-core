"""Pocket Native: 3DS games recompiled ahead of time to ARM64 (docs/POCKET_NATIVE_PLAN.md).

The 3DS shelf keeps Tanuki3DS as its engine. A game the owner has built with Pocket Native's kit (on a PC, or its
Android app, from their own dump) plays that build instead, unless the game's options say Tanuki3DS. A build is the
kit's game folder, `games/<title id>/` with `title.so` in it, found beside the 3DS games:

    roms/3ds/Pocket Native/pocket-native/games/0004000000030700/title.so   (the kit's folder, copied as it is)
    roms/3ds/pocket-native/games/0004000000030700/title.so
    roms/3ds/games/0004000000030700/title.so

The game itself is always the one on the shelf (the kit's own game.3ds copy may be deleted). Nothing game-derived is
shipped: no builds, no shader lists. The engine (`pocket-native`, our fork's frontend) lives in the OS image, or on
the data partition for a development build, and speaks the shared game menu's files (frontend/src/rgds.rs there).
"""
import os
from pathlib import Path

from fields import read_fields

ENGINES = (Path('/data/rgds/engines/pocket-native'), Path('/usr/share/rgds/engines/pocket-native'))
# where a build may sit, under the folder of the 3DS games (or the one above it)
BUILD_FOLDERS = ('Pocket Native/pocket-native/games', 'pocket-native/games', 'games')
# game.ini's engine_3ds: the per-game choice the launcher's Game options page writes
AUTO, TANUKI, NATIVE = -1, 0, 1
CHOICES = (AUTO, TANUKI, NATIVE)


def engine(engines=None):
    """The engine folder to run, or None when this handheld has none."""
    return next((folder for folder in engines or ENGINES if (folder / 'pocket-native').is_file()), None)


def title_id(rom):
    """The 3DS title id of a game file, as the kit names its folder (16 upper-case hex digits), or None.

    A card image (NCSD, .3ds/.cci) has it as its media id at 0x108, a lone program (NCCH, .cxi) as its program id at
    0x118; both are little-endian."""
    try:
        with open(rom, 'rb') as stream:
            head = stream.read(0x200)
    except OSError:
        return None
    if len(head) < 0x200: return None
    if head[0x100:0x104] == b'NCSD': at = 0x108
    elif head[0x100:0x104] == b'NCCH': at = 0x118
    else: return None
    value = int.from_bytes(head[at:at + 8], 'little')
    return '%016X' % value if value else None


def build_for(rom, title=None):
    """The folder of the game's Pocket Native build (its title.so inside), or None."""
    title = title or title_id(rom)
    if not title: return None
    rom = Path(rom)
    for root in (rom.parent, rom.parent.parent):
        for folder in BUILD_FOLDERS:
            build = root / folder / title
            if (build / 'title.so').is_file(): return build
    return None


def choice(player, identity):
    """The game's choice of engine: AUTO (Pocket Native when it has a build), TANUKI or NATIVE."""
    from library import game_key
    value = read_fields(Path(player) / 'library' / game_key(identity) / 'game.ini').get('engine_3ds', '').strip()
    try:
        value = int(value)
    except ValueError:
        return AUTO
    return value if value in CHOICES else AUTO


def touch_place(device):
    """The bus place of a touch screen's event device (fe5e0000.i2c), as Pocket Native tells its bottom one, or ''."""
    if not device: return ''
    try:
        place = Path(os.path.realpath('/sys/class/input/%s/device' % Path(device).name))
    except OSError:
        return ''
    return next((part for part in place.parts if part.endswith('.i2c')), '')


def native_plan(data, rom, identity=None, engine_folder=None, prepare=True, env=None):
    """The launch plan for a 3DS game that plays its Pocket Native build, or None for Tanuki3DS.

    data is userdata, rom the game on the shelf. Raises ValueError when the game asks for Pocket Native and cannot
    have it (no build, or no engine)."""
    from profiles import device_root, player_root
    identity = Path(identity or rom)
    player = player_root(data)
    wanted = choice(player, identity)
    if wanted == TANUKI: return None
    title = title_id(rom)
    build = build_for(rom, title) or (build_for(identity, title) if identity != Path(rom) else None)
    engine_folder = engine_folder or engine()
    if build is None or engine_folder is None:
        if wanted == NATIVE:
            raise ValueError(
                'This game has no Pocket Native build here. Build it with the Pocket Native kit and copy it to the '
                '3DS folder, or choose Tanuki3DS in its options.' if build is
                None else 'Pocket Native is not installed on this handheld. Choose Tanuki3DS in the game\'s options.'
            )
        return None
    # the game's saves and settings are the player's; the GPU's built programs are the handheld's
    saves = player / 'emulators/pocket-native' / title
    cache = device_root(player) / 'cache/pocket-native'
    config = player / 'emulators/pocket-native/config'
    if prepare:
        for folder in (saves, cache, config):
            folder.mkdir(parents=True, exist_ok=True)
    env = dict(env if env is not None else os.environ)
    for key in ('XDG_DATA_HOME', 'SDL_VIDEODRIVER', 'SDL_RENDER_DRIVER', 'SDL_KMSDRM_FIRST', 'LD_PRELOAD'):
        env.pop(key, None)
    env.update(
        ZAKURO_FAST='1',
        ZAKURO_KMS='1',
        ZAKURO_DATA=str(saves),
        ZAKURO_RECOMPILED=str(build / 'title.so'),
        ZAKURO_SHADER_MANIFEST=str(saves / 'shaders.txt'),
        ZAKURO_VERTEX_LIST=str(build / 'vertex/vertex.txt'),
        POCKET_NATIVE_TITLES=str(engine_folder / 'titles'),
        # the handheld's power mode decides the clocks, not the engine's own Power setting
        POCKET_NATIVE_POWER=str(engine_folder / 'power.sh'),
        POCKET_NATIVE_CONFIG=str(config),
        XDG_CACHE_HOME=str(cache),
        HOME=str(saves),
        MESA_SHADER_CACHE_MAX_SIZE='1G',
        # the shared game menu: Home, the switcher, captures; no checkpoints (the games save themselves)
        RGDS_CORE='rgds-play',
        RGDS_ENGINE_3DS='pocket-native',
        RGDS_CONTROL_FILE=str(Path(data) / 'session/emulator.control'),
        RGDS_AUTOSAVE='0',
        RGDS_NO_CHECKPOINTS='1',
        RGDS_SHARED_MENU='1',
        RGDS_MENU_LIVE='1',
    )
    place = touch_place(env.get('RGDS_TOUCH_DEV'))
    if place: env['ZAKURO_TOUCH_BOTTOM'] = place
    if (build / 'drops.txt').is_file():
        env['ZAKURO_DROP_DRAWS'] = (build / 'drops.txt').read_text().strip()
    return {
        'command': ['nice', '-n', '-5', str(engine_folder / 'pocket-native'),
                    str(rom)],
        # the build's sysdata (system font, Mii parts) is read from beside it
        'cwd': str(build),
        'env': env,
        'engine_3ds': 'pocket-native',
    }


def save_folders(player, rom):
    """The folders holding a Pocket Native game's own saves, for the save history (save_guard)."""
    title = title_id(rom)
    if not title: return []
    return [Path(player) / 'emulators/pocket-native' / title]
