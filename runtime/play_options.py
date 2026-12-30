"""RG DS Play: the games it plays (every system but the DS) and each game's view settings.

Every launch path (the library, the game switcher, a restart) asks engine_for()
which engine a game needs, so a system is played the same way however it is
started. A game's view lives in library/<key>/play.ini: the launcher rewrites
game.ini with only the keys it knows.
"""
from pathlib import Path
import re
import shutil
import zipfile

from fields import read_fields, write_fields
from library import game_key
from profiles import device_root

PLAY_CORE = "rgds-play"
PORT_CORE = "portmaster"
DS_CORE = "rgds-experimental"  # DSCore, the only DS engine
# Game files by system; anything else is a DS game for DSCore.
SYSTEMS = {
    "gba": (".gba",),
    "gbc": (".gbc",),
    "gb": (".gb", ".sgb"),
    # libretro cores (RG DS OS only, /usr/lib/libretro): the player loads the core named in LIBRETRO_CORES
    "nes": (".nes", ".fds", ".unf", ".unif"),
    "snes": (".sfc", ".smc"),
    "md": (".md", ".gen", ".smd", ".32x"),  # .bin too, but only in an md folder: FOLDER_SYSTEMS
    "sms": (".sms",),
    "gg": (".gg",),
    # SG-1000 and SC-3000 cartridges: PicoDrive, on the Master System's shelf
    "sg": (".sg", ".sc"),
    # Mega-CD discs and Pico cartridges are a .cue or a plain .md: only their folders say so (FOLDER_SYSTEMS)
    "segacd": (),
    "pico": (),
    # ColecoVision (Gearcoleco) and Intellivision (FreeIntv); a plain .rom or .bin only in their own folders
    "coleco": (".col", ".cv"),
    "intellivision": (".int",),
    # MSX and MSX2 (blueMSX): cartridges and tapes by extension; a .rom or a .dsk only in an MSX folder
    "msx": (".mx1", ".mx2", ".cas"),
    # Amstrad CPC (Caprice32): tapes and Plus cartridges by extension; a .dsk or a .sna only in a CPC folder, as the
    # Spectrum's share those names
    "cpc": (".cdt", ".cpr"),
    # PC Engine / TurboGrafx-16 cards (Beetle PCE Fast); its CD-ROM discs only in their folders, as the Mega-CD's
    "pce": (".pce",),
    "pcecd": (),
    # Atari 2600 (Stella 2014); a plain .bin only in an Atari folder
    "atari": (".a26",),
    # Atari 7800 (ProSystem), Atari 5200 (a5200) and the Lynx (Handy); a plain .bin only in their own folders
    "atari7800": (".a78",),
    "atari5200": (".a52",),
    "lynx": (".lnx",),
    # The Bandai WonderSwan and WonderSwan Color (Beetle WonderSwan), Pocket Challenge V2 cartridges too; the Neo Geo
    # Pocket and Pocket Color (Beetle NeoPop)
    "wonderswan": (".ws", ".wsc", ".pc2"),
    "ngp": (".ngp", ".ngc", ".ngpc", ".npc"),
    # Virtual Boy (Beetle VB); a plain .bin only in a Virtual Boy folder
    "vb": (".vb", ".vboy"),
    # Commodore Amiga (PUAE): floppies, hard disks, WHDLoad archives and configurations; an .m3u in its folder
    "amiga": (".adf", ".adz", ".dms", ".ipf", ".hdf", ".hdz", ".lha", ".uae"),
    # MS-DOS (DOSBox Pure): a game is mostly a .zip of its folder, which only a DOS folder says; Pure's own .dosz
    # anywhere. In its folder also CD and floppy images and lists of them (FOLDER_EXTENSIONS).
    "dos": (".dosz",),
    # PICO-8 carts (fake-08): a .p8, or a .p8.png picture cart, which is a .png only in a PICO-8 folder
    "pico8": (".p8",),
    # PlayStation discs by their index files only (.bin is the data track, and ambiguous)
    "psx": (".cue", ".chd", ".pbp", ".m3u"),
    # Nintendo 64: big-endian .z64, byte-swapped .v64, little-endian .n64; the core reads all three
    "n64": (".z64", ".n64", ".v64"),
    # ZX Spectrum tapes, snapshots and disks (Fuse); a .tap in a C64 folder is a C64 tape: FOLDER_SYSTEMS
    "zx": (".tzx", ".tap", ".z80", ".sna", ".szx", ".dsk", ".trd", ".scl"),
    "zxnext": (".nex",),
    # Commodore 64 disks, tapes, cartridges and programs (VICE); .m3u lists the disks of a game on several
    "c64": (".d64", ".g64", ".d71", ".d81", ".t64", ".crt", ".prg", ".p00", ".x64"),
    # Nintendo 3DS: not a libretro core, Tanuki3DS from the OS image (emulators.tanuki_engine)
    "3ds": (".3ds", ".cci", ".cxi", ".3dsx"),
    # Nintendo Switch: Eden from the data partition (rgds-run switch_plan), no libretro core
    "switch": (".nro", ".nsp", ".xci"),
    # PlayStation Portable discs (PPSSPP); .pbp and .chd are the PlayStation's unless in a PSP folder: FOLDER_SYSTEMS
    "psp": (".iso", ".cso"),
    "ps2": (),  # Shared disc extensions belong to PS2 only in its folder.
    # Dreamcast discs (Flycast): .gdi and .cdi by extension; a .chd, .cue or .m3u only in a Dreamcast folder, as the
    # PlayStation reads those too
    "dc": (".gdi", ".cdi"),
    # Saturn discs (YabaSanshiro): every extension is another system's too, so only in a Saturn folder
    "saturn": (),
    # Game & Watch and other LCD games: MADrigal's simulators as gw-libretro packs them
    "gw": (".mgw",),
    # ScummVM: a game is a folder of files of any name, so only its folder says so: FOLDER_SYSTEMS
    "scummvm": (),
    # Arcade sets (mame2003-plus, built with only the two-monitor cabinets) are a .zip like any game in an archive,
    # so only their folder says so: FOLDER_SYSTEMS
    "arcade": (),
    # Flash games (Ruffle): a movie anywhere; a Flashpoint game pack is a .zip only in a Flash folder
    "flash": (".swf",),
    # RPG Maker 2000/2003 games (EasyRPG): a game is a folder, given to the core as its database (RPG_RT.ldb), which no
    # other system has; EasyRPG's own .easyrpg (a zipped game) anywhere. A plain .zip only in an EasyRPG folder.
    "easyrpg": (".ldb", ".easyrpg"),
    "mkxpz": (".mkxpz",),
}
# Folders that name a system for files whose extension cannot (Mega Drive dumps are mostly plain .bin, which a
# PlayStation data track also is): the games folders under /data/roms, with the names other frontends use.
FOLDER_SYSTEMS = {
    "md": "md",
    "genesis": "md",
    "megadrive": "md",
    "mega drive": "md",
    "c64": "c64",
    "commodore": "c64",
    "commodore 64": "c64",
    "3ds": "3ds",
    "switch": "switch",
    "nintendo switch": "switch",
    "psp": "psp",
    "ps2": "ps2",
    "dc": "dc",
    "dreamcast": "dc",
    "saturn": "saturn",
    "sega saturn": "saturn",
    "segasaturn": "saturn",
    "ss": "saturn",
    "scummvm": "scummvm",
    "easyrpg": "easyrpg",
    "mkxpz": "mkxpz",
    "rpgmaker": "easyrpg",
    "rpg maker": "easyrpg",
    "rpg2000": "easyrpg",
    "rpg2003": "easyrpg",
    "rpgmaker2000": "easyrpg",
    "rpgmaker2003": "easyrpg",
    "segacd": "segacd",
    "megacd": "segacd",
    "mega cd": "segacd",
    "mega-cd": "segacd",
    "sega cd": "segacd",
    "pico": "pico",
    "sega pico": "pico",
    "coleco": "coleco",
    "colecovision": "coleco",
    "intellivision": "intellivision",
    "intv": "intellivision",
    "msx": "msx",
    "msx1": "msx",
    "msx2": "msx",
    "cpc": "cpc",
    "amstrad": "cpc",
    "amstrad cpc": "cpc",
    "amstradcpc": "cpc",
    "pce": "pce",
    "pc engine": "pce",
    "pcengine": "pce",
    "tg16": "pce",
    "turbografx": "pce",
    "turbografx-16": "pce",
    "pcecd": "pcecd",
    "pce-cd": "pcecd",
    "pc engine cd": "pcecd",
    "tg16cd": "pcecd",
    "turbografx-cd": "pcecd",
    "atari": "atari",
    "atari2600": "atari",
    "atari 2600": "atari",
    "2600": "atari",
    "atari7800": "atari7800",
    "atari 7800": "atari7800",
    "7800": "atari7800",
    "atari5200": "atari5200",
    "atari 5200": "atari5200",
    "5200": "atari5200",
    "lynx": "lynx",
    "atarilynx": "lynx",
    "atari lynx": "lynx",
    "wonderswan": "wonderswan",
    "wonderswan color": "wonderswan",
    "wonderswancolor": "wonderswan",
    "ws": "wonderswan",
    "wsc": "wonderswan",
    "wswan": "wonderswan",
    "ngp": "ngp",
    "ngpc": "ngp",
    "neogeopocket": "ngp",
    "neo geo pocket": "ngp",
    "neo geo pocket color": "ngp",
    "neogeopocketcolor": "ngp",
    "vb": "vb",
    "virtualboy": "vb",
    "virtual boy": "vb",
    "amiga": "amiga",
    "dos": "dos",
    "msdos": "dos",
    "ms-dos": "dos",
    "pc": "dos",
    "dosbox": "dos",
    "pico8": "pico8",
    "pico-8": "pico8",
    "fake08": "pico8",
    "arcade": "arcade",
    "mame": "arcade",
    "mame2003": "arcade",
    "mame2003-plus": "arcade",
    "mame2003plus": "arcade",
    "fbneo": "arcade",
    "fba": "arcade",
    "finalburn": "arcade",
    "neogeo": "arcade",
    "cps1": "arcade",
    "cps2": "arcade",
    "cps3": "arcade",
    "flash": "flash",
    "adobe flash": "flash",
    "flashpoint": "flash",
    "swf": "flash",
    # Anbernic's stock firmware's Roms folders (migrate.STOCK_FOLDERS), on a second card played in place
    # (src/launcher/games_card.hpp); its PICO is PICO-8 (_folder_system)
    "fc": "nes",
    "sfc": "snes",
    "ps": "psx",
    "mdcd": "segacd",
    "sega32x": "md",
    "gg": "gg",
    "a2600": "atari",
    "a5200": "atari5200",
    "a7800": "atari7800",
    # and the other systems' names Bring over knows (migrate.FOLDERS)
    "famicom": "nes",
    "superfamicom": "snes",
    "mastersystem": "sms",
    "gamegear": "gg",
    "ps1": "psx",
    "playstation": "psx",
    "zxspectrum": "zx",
    "zxnext": "zxnext",
    "zxspectrumnext": "zxnext",
    "zx spectrum next": "zxnext",
    "pcenginecd": "pcecd",
    "wswanc": "wonderswan",
    "gameandwatch": "gw"
}
# The C64's tapes are .tap like the Spectrum's, and a C64 game on several disks is listed by an .m3u like a
# PlayStation disc set: in a C64 folder both are the C64's.
DISK_EXTENSIONS = (".d64", ".g64", ".d71", ".d81")
ANY_FILE = ("*",)
# The discs each CD add-on's core reads (PicoDrive; Beetle PCE Fast reads no .iso).
SEGACD_DISCS = (".cue", ".chd", ".m3u", ".iso")
PCECD_DISCS = (".cue", ".chd", ".m3u", ".ccd", ".toc")
FOLDER_EXTENSIONS = {
    "md": (".bin",),
    "c64": (".tap", ".m3u"),
    "3ds": (".cia",),  # anywhere else a .cia is DSiWare
    "psp": (".pbp", ".chd"),
    "ps2": (".iso", ".cso", ".isz", ".chd", ".cue", ".elf"),
    "dc": (".chd", ".cue", ".m3u"),
    "saturn": (".chd", ".cue", ".m3u", ".iso", ".ccd", ".mds"),
    "scummvm": ANY_FILE,
    "segacd": SEGACD_DISCS,
    "pico": (".md", ".bin", ".gen", ".smd"),
    "coleco": (".rom", ".bin"),
    "intellivision": (".rom", ".bin"),
    "msx": (".rom", ".dsk", ".m3u"),
    "cpc": (".dsk", ".sna", ".m3u"),
    "pcecd": PCECD_DISCS,
    "atari": (".bin",),
    "atari7800": (".bin",),
    "atari5200": (".bin",),
    "vb": (".bin",),
    "amiga": (".m3u",),
    # A zip first: a DOS game's folder may hold a .cue or an .iso that would make it a PlayStation or PSP game.
    "dos": (".zip", ".iso", ".cue", ".chd", ".ins", ".img", ".ima", ".vhd", ".m3u", ".m3u8"),
    "pico8": (".png",),
    "arcade": (".zip", ".7z"),
    # Flashpoint's game zips (content/<host>/...) and folders of a game's files zipped up
    "flash": (".zip", ".spl"),
    # a game's folder zipped up (EasyRPG reads the zip itself)
    "easyrpg": (".zip", ".ldb", ".easyrpg"),
    "mkxpz": (".zip", ".7z", ".mkxpz"),
}
# The sets of Nintendo's two-monitor cabinets, by their MAME 0.78 names: they play through mame2003-plus, built with only
# these boards (os/buildroot/package/libretro-mame2003-plus/two_monitors.py), whose frames play/profiles/arcade splits
# over the panels. Every other arcade set is FBNeo's (arcade_catalog).
ARCADE_SETS = (
    "punchout", "spnchout", "spnchotj", "armwrest", "vstennis", "wrecking", "balonfgt", "vsmahjng", "vsbball",
    "vsbballj", "vsbbalja", "iceclmrj"
)
ARCADE_CATALOG = Path(__file__).resolve().parent.parent / "assets/arcade/sets.tsv"
_arcade_catalog = None


def arcade_catalog():
    """Every arcade set a core here can start, by its short name: (title, parent, flags) as tools/arcade_sets.py
    wrote them (flags: b a board's BIOS, v vertical, x not working, m a two-monitor cabinet). Empty if missing."""
    global _arcade_catalog
    if _arcade_catalog is None:
        _arcade_catalog = {}
        try:
            for line in ARCADE_CATALOG.read_text(encoding="utf-8").splitlines():
                if line.startswith("#"): continue
                name, title, parent, flags = (line.split("\t") + ["", "", ""])[:4]
                _arcade_catalog[name] = (title, parent, flags)
        except OSError:
            pass
    return _arcade_catalog


# A disc in a Mega Drive folder is a Mega-CD one, in a PC Engine folder a CD-ROM one: they share those shelves.
FOLDER_DISCS = {"md": ("segacd", SEGACD_DISCS), "pce": ("pcecd", PCECD_DISCS)}
# The libretro core for a system, as RG DS OS installs it (os/buildroot/package/libretro-*).
LIBRETRO_CORES = {
    "nes": "fceumm",
    "snes": "snes9x",
    "md": "picodrive",
    "sms": "picodrive",
    "gg": "picodrive",
    "sg": "picodrive",
    "segacd": "picodrive",
    "pico": "picodrive",
    "coleco": "gearcoleco",
    "intellivision": "freeintv",
    "msx": "bluemsx",
    "cpc": "cap32",
    "pce": "mednafen_pce_fast",
    "pcecd": "mednafen_pce_fast",
    "atari": "stella2014",
    "atari7800": "prosystem",
    "atari5200": "a5200",
    "lynx": "handy",
    "wonderswan": "mednafen_wswan",
    "ngp": "mednafen_ngp",
    "vb": "mednafen_vb",
    "amiga": "puae",
    "dos": "dosbox_pure",
    "pico8": "fake08",
    "psx": "pcsx_rearmed",
    "n64": "mupen64plus_next",
    "zx": "fuse",
    "zxnext": "nexplay",
    "c64": "vice_x64",
    "psp": "ppsspp",
    "ps2": "play",
    "dc": "flycast",
    "saturn": "yabasanshiro",
    "gw": "gw",
    "scummvm": "scummvm",
    "arcade": "fbneo",  # but the two-monitor cabinets' sets: mame2003_plus (libretro_core)
    "flash": "ruffle",
    "easyrpg": "easyrpg",
    "mkxpz": "mkxp-z",
}
# A core's system folder when not the owner's BIOS folder: PPSSPP's assets come with the core and need no BIOS.
LIBRETRO_SYSTEM_DIRS = {"psp": "/usr/share/libretro", "scummvm": "/usr/share/libretro"}
LIBRETRO_DIR = Path("/usr/lib/libretro")
# Files a core needs in the BIOS folder that the image carries (blueMSX's free C-BIOS machines and its game databases,
# libretro-bluemsx), copied there before a game starts; the owner's own files of the same name are kept.
SYSTEM_FILES = {"msx": Path("/usr/share/libretro/bluemsx")}


def provide_system_files(system, bios):
    """Copy what the image carries for system into the BIOS folder, file by file, leaving whatever is already there."""
    source = SYSTEM_FILES.get(system)
    if not source or not source.is_dir():
        return
    bios = Path(bios)
    for path in sorted(source.rglob("*")):
        target = bios / path.relative_to(source)
        try:
            if path.is_dir():
                target.mkdir(parents=True, exist_ok=True)
            elif not target.exists():
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(path, target)
        except OSError:
            pass  # a full or read-only card: the core says what it misses


MGBA_SYSTEMS = ("gba", "gbc", "gb")
# Systems whose core cannot save its state (gw-libretro runs Lua): no checkpoints, their scores are their own saves.
# Ruffle (Flash) has no save states: Flash games keep their own saves (SharedObjects). EasyRPG has none either until its
# states are written as the game's own save (docs/PLAY_CORES.md#easyrpg).
NO_CHECKPOINTS = ("zxnext", "gw", "scummvm", "flash", "easyrpg", "mkxpz", "switch")


def libretro_core(system, game=None):
    """The installed core library for a libretro system (and game: an arcade set picks its core), or None (not such a
    system, or not installed)."""
    name = LIBRETRO_CORES.get(system)
    if system == "arcade" and game is not None and Path(game).stem.lower() in ARCADE_SETS: name = "mame2003_plus"
    if not name: return None
    if system == "mkxpz":
        prototype = Path("/data/rgds/engines/mkxp-z") / (name + "_libretro.so")
        if prototype.is_file():
            return prototype
    path = LIBRETRO_DIR / (name + "_libretro.so")
    return path if path.is_file() else None


FITS = ("sharp", "integer", "smooth", "4:3")
SECONDS = (
    "companion", "off", "swap", "info", "keyboard"
)  # info: the second screen's own quiet controls; keyboard: ZX and C64, the keyboard first
# A system's own screen when a game's shader is Default (assets/shaders/catalog.tsv): GBA screen
# (its LCD's colour and pixel gaps), Game Boy screen (the dot matrix), Game Boy Color screen (its
# faint grid). DS games use the default from Settings.
SYSTEM_SHADERS = {
    "gba": 30,
    "gb": 31,
    "gbc": 32,
    "3ds": 0,
    "psp": 0,
    "ps2": 0,
    "zxnext": 0,
    "gw": 0,
    "scummvm": 0,
    "easyrpg": 0,
    "mkxpz": 0,
    "switch": 0
}
# Shader groups made for one system's screen (the "... screens" families in
# src/platform/shader_catalog.hpp): offered, and used, only for that system's games.
DS_SCREENS = frozenset({4, 6, 8, 9, 11, 12, 14, 21, 22})
GBA_SCREENS = frozenset({29, 30, 33, 34})
GB_SCREENS = frozenset({31})
GBC_SCREENS = frozenset({32})
SCREENS = {"nds": DS_SCREENS, "gba": GBA_SCREENS, "gb": GB_SCREENS, "gbc": GBC_SCREENS}
ORIGINAL = frozenset({0, 1})
UNIVERSAL = ORIGINAL | {35, 36}  # LCD 3x and CRT Fast adapt to the game grid.
# Screen colours (play/src/ui/colour.hpp, play/src/ui/gb_palettes.hpp): the handheld an original Game
# Boy game is shown on, and how a Game Boy Color game's screen shows its colours. The first of each is
# the default. Indexes are the menu's play-color:<p>:<c>.
PALETTES = ("dmg", "pocket", "light", "color", "greys")
CORRECTIONS = ("gbc", "gbc-dim", "vivid")
# What the player can draw around the game: its own styles, each for the stock systems
# whose machines it looks like (play/src/ui/frame_styles.hpp, a test compares; comma
# separated, "" = every system), and picture frames the owner puts in userdata/frames/<system>/.
FRAMES = {
    "off": "",
    "dmg": "gb",
    "dmg-red": "gb",
    "dmg-yellow": "gb",
    "dmg-green": "gb",
    "dmg-blue": "gb",
    "dmg-black": "gb",
    "dmg-screen": "gb",
    "pocket-silver": "gb",
    "pocket-black": "gb",
    "pocket-yellow": "gb",
    "pocket-red": "gb",
    "pocket-green": "gb",
    "pocket-blue": "gb",
    "pocket-pink": "gb",
    "pocket-screen": "gb",
    "gbc-berry": "gbc",
    "gbc-grape": "gbc",
    "gbc-kiwi": "gbc",
    "gbc-dandelion": "gbc",
    "gbc-teal": "gbc",
    "gbc-atomic-purple": "gbc",
    "gbc-screen": "gbc",
    "indigo": "gba",
    "glacier": "gba",
    "black": "gba",
    "platinum": "gba",
    "arctic": "gba",
    "fuchsia": "gba",
    "spice": "gba",
    "sp-cobalt": "gba",
    "sp-onyx": "gba",
    "sp-platinum": "gba",
    "sp-cobalt-screen": "gba",
    "sp-onyx-screen": "gba",
    "sp-platinum-screen": "gba",
    "bar": "gba",
    "ngpc-silver": "ngp",
    "ngpc-black": "ngp",
    "wsc-white": "wonderswan",
    "wsc-blue": "wonderswan",
    "gg": "gg",
    "lynx": "lynx",
    "psp-black": "psp",
    "psp-white": "psp",
    "nes": "nes",
    "snes": "snes",
    "md": "md,segacd,pico",
    "sms": "sms,sg",
    "pce": "pce,pcecd",
    "neo": "neo",
    "psx": "psx",
    "n64": "n64",
    "saturn": "saturn",
    "dc": "dc",
    "atari": "atari",
    "atari7800": "atari7800",
    "atari5200": "atari5200",
    "coleco": "coleco",
    "intellivision": "intellivision",
    "msx": "msx",
    "cpc": "cpc",
    "zx": "zx",
    "c64": "c64",
    "amiga": "amiga",
    "pico8": "pico8",
    "vb": "vb",
    "arcade": "arcade",
    "mvs": "neo",
    "vectrex": "vectrex",
    "tv-grey": "nes,snes,md,segacd,pico,sms,sg,pce,pcecd,neo,psx,n64,saturn,dc,msx,cpc,zx,zxnext,c64,atari7800",
    "tv-wood": "nes,sms,sg,atari,atari5200,coleco,intellivision,pico",
    "monitor": "dos,msx,cpc,zx,zxnext,c64,amiga,scummvm,flash,easyrpg",
    "ctr-dark": "3ds",
    "ctr-cosmos": "3ds",
    "ctr-aqua": "3ds",
    "ctr-flame": "3ds",
    "ctr-pink": "3ds",
    "ctr-white": "3ds",
    "ctr-midnight": "3ds"
}


def _system_of_name(name):
    if Path(name).name.lower() == "app.ini": return "apps"  # an app's manifest (docs/APPS.md)
    suffix = Path(name).suffix.lower()
    if suffix == ".sh": return "ports"  # a PortMaster port's script
    if suffix in (".apk", ".apks", ".xapk", ".apkm"): return "android"  # runtime/android_apk.py
    return next((system for system, suffixes in SYSTEMS.items() if suffix in suffixes), None)


def _folder_system(folder):
    """The system a games folder's name stands for: the stock firmware's Roms/PICO holds PICO-8 carts, ours (roms/pico)
    the Sega Pico. FAT keeps the spelling, and the stock layout is told apart by it, as migrate.layout does."""
    if folder.name.lower() == "pico" and folder.parent.name == "Roms": return "pico8"
    return FOLDER_SYSTEMS.get(folder.name.lower())


def _system_of_folder(rom, name):
    """The system whose games folder holds rom, when name's extension is one that folder claims (a plain .bin)."""
    suffix = Path(name).suffix.lower()
    for folder in rom.parents:
        system = _folder_system(folder)
        if system in FOLDER_DISCS and suffix in FOLDER_DISCS[system][1]:
            return FOLDER_DISCS[system][0]
        if system and (FOLDER_EXTENSIONS.get(system) == ANY_FILE or suffix in FOLDER_EXTENSIONS.get(system, ())):
            return system
    return None


# The archives a game may be packed in. RG DS Play unpacks them for the libretro cores (unpack_game) and mGBA reads
# both itself; a DS game in a .7z is unpacked by the player too (emulators.resolve_rom).
ARCHIVES = (".zip", ".7z")


def _system_of_games_folder(rom):
    """The system whose games folder (/data/roms/n64, rgds/games/gb) holds rom, by the folder's own name."""
    for folder in Path(rom).parents:
        name = folder.name.lower()
        if name == "nds": return "nds"
        if _folder_system(folder) == "pico8": return "pico8"
        if name in SYSTEMS: return name
        if name in FOLDER_SYSTEMS: return FOLDER_SYSTEMS[name]
    return None


def system_of(rom):
    """'gba', 'gbc', 'gb', 'md', ..., or 'nds'. A .zip is the system of the game inside it; a .7z, whose names
    Python cannot read, and a zip of nothing known go by the system folder they are in."""
    rom = Path(rom)
    if rom.name.lower() == "app.ini": return "apps"  # even inside a folder that takes any file (scummvm)
    system = _system_of_folder(rom, rom.name) or _system_of_name(rom.name)
    if system:
        return system
    if rom.suffix.lower() == ".zip":
        try:
            with zipfile.ZipFile(rom) as archive:
                # A disc's sheet before its tracks: a zipped Mega-CD disc in a Mega Drive folder starts with a .bin.
                sheets = (".m3u", ".cue", ".ccd", ".toc", ".chd")
                for name in sorted(archive.namelist(), key=lambda name: Path(name).suffix.lower() not in sheets):
                    system = _system_of_folder(rom, name) or _system_of_name(name)
                    if system and system != "apps":  # a zipped app is installed (apps.py), not played
                        return system
        except (OSError, zipfile.BadZipFile):
            pass
    if rom.suffix.lower() in ARCHIVES:
        return _system_of_games_folder(rom) or "nds"
    return "nds"


def disk_order(names):
    """A C64 game's disks in the order it wants them: the one that loads it first, then the rest by name. A second
    copy of a disk ("[Side A_REM]" beside "[Side A_ESI]", the same side from another group) only gets in the way."""
    kept = {}
    for name in sorted(names, key=str.lower):
        kept.setdefault(re.sub(r"_[^_\]]+\]", "]", name).lower(), name)
    return sorted(kept.values(), key=lambda name: not re.search(r"\b(load|boot)", name, re.I))


def unpacked_disks(rom, data):
    """A C64 game zipped on several disks as an .m3u in the cache: VICE takes a zip's disks by name and boots the
    first, usually not the one that loads the game. Anything else comes back as it is."""
    rom = Path(rom)
    if rom.suffix.lower() != ".zip" or system_of(rom) != "c64":
        return rom
    try:
        with zipfile.ZipFile(rom) as archive:
            disks = {
                Path(item.filename.replace("\\", "/")).name: item
                for item in archive.infolist()
                if not item.is_dir() and Path(item.filename).suffix.lower() in DISK_EXTENSIONS
            }
            if len(disks) < 2:
                return rom
            order = disk_order(disks)
            folder = Path(data) / "cache" / "disks" / game_key(rom)
            folder.mkdir(parents=True, exist_ok=True)
            for name in order:
                target = folder / name
                # Kept once there: the game writes its high scores to its disk.
                if not target.is_file() or target.stat().st_size != disks[name].file_size:
                    pending = target.with_name(target.name + ".tmp")
                    pending.write_bytes(archive.read(disks[name]))
                    pending.replace(target)
        listing = folder / (rom.stem + ".m3u")
        listing.write_text("".join(name + "\n" for name in order))
        return listing
    except (OSError, zipfile.BadZipFile):
        return rom


def shader_fits(rom, shader):
    """Universal presets fit every game; a system's screens fit only its games; the other looks DS, 3DS and PSP games
    (drawn for sharp modern screens, not another handheld's)."""
    system = system_of(rom)
    if shader in UNIVERSAL or shader in SCREENS.get(system, ()): return True
    return system in ("nds", "3ds", "psp") and not any(shader in screens for screens in SCREENS.values())


def shader_for(rom, own, default, system_choice=-1):
    """The shader rom plays with: its own choice (-1 for Default), else its system's default
    (System defaults, system_choice), else the system's own screen, else the default from Settings;
    never another system's screen (then Off)."""
    if own >= 0 and shader_fits(rom, own): return own
    if system_choice >= 0 and shader_fits(rom, system_choice): return system_choice
    chosen = SYSTEM_SHADERS.get(system_of(rom), default)
    return chosen if shader_fits(rom, chosen) else 0


def engine_for(rom, chosen=None):
    """The engine to run rom with: PortMaster for ports and apps, RG DS Play for other systems, DSCore for DS games.

    chosen (a stored engine choice) no longer matters: DSCore is the only DS engine."""
    system = system_of(rom)
    return PORT_CORE if system in ("ports", "apps", "android") else PLAY_CORE if system != "nds" else DS_CORE


def _path(data, rom):
    return Path(data) / "library" / game_key(rom) / "play.ini"


def frames_folder(data, rom):
    """Where the owner's picture frames for this game's system live."""
    return device_root(data) / "frames" / system_of(rom)


def frame_fits(data, system, frame):
    """A built-in style for the system, or a picture frame (frame.png) in the system's folder."""
    systems = FRAMES.get(frame)
    if systems is not None and (systems == "" or system in systems.split(",")): return True
    if not frame or len(frame) > 64 or "/" in frame or frame.startswith("."): return False
    return (device_root(data) / "frames" / system / (frame + ".png")).is_file()


def frame_known(data, rom, frame):
    return frame_fits(data, system_of(rom), frame)


# What a system's games share until a game says otherwise: userdata/system-defaults/<system>.ini
# (Settings > Library > System defaults). The same keys as a game's play.ini, plus `filter` (a shader id).
# A game's own play.ini holds a key only where the game differs from this.
BUILT_IN = {"fit": "sharp", "second": "companion", "frame": "off", "palette": PALETTES[0], "colour": CORRECTIONS[0]}
# Match the canonical values in src/platform/tanuki_scale.hpp.
SCALES = (1, 1.25, 1.5, 1.75, 2, 2.25, 2.5, 2.75, 3)
DEFAULT_SCALE = "auto"
SCALE_VALUES = {"auto": "auto", **{str(value): value for value in SCALES}}  # what play.ini may hold


def defaults_path(data, system):
    return Path(data) / "system-defaults" / (system + ".ini")


def system_defaults(data, system):
    """The system's own defaults, only the keys that are set and valid (see BUILT_IN for the rest)."""
    fields = read_fields(defaults_path(data, system))
    chosen = {}
    if fields.get("fit") in FITS: chosen["fit"] = fields["fit"]
    if fields.get("second") in SECONDS: chosen["second"] = fields["second"]
    if fields.get("frame") and frame_fits(data, system, fields["frame"]): chosen["frame"] = fields["frame"]
    if fields.get("palette") in PALETTES: chosen["palette"] = fields["palette"]
    if fields.get("colour") in CORRECTIONS: chosen["colour"] = fields["colour"]
    filter_text = fields.get("filter", "").strip()
    if filter_text.isdigit(): chosen["filter"] = int(filter_text)
    return chosen


def view_defaults(data, system):
    """The view a game of `system` has when its play.ini says nothing."""
    return {**BUILT_IN, **{key: value for key, value in system_defaults(data, system).items() if key in BUILT_IN}}


def view(data, rom):
    fields = read_fields(_path(data, rom))
    system = system_of(rom)
    shown = view_defaults(data, system)
    if fields.get("fit") in FITS: shown["fit"] = fields["fit"]
    if fields.get("second") in SECONDS: shown["second"] = fields["second"]
    if fields.get("frame") and frame_fits(data, system, fields["frame"]): shown["frame"] = fields["frame"]
    if fields.get("palette") in PALETTES: shown["palette"] = fields["palette"]
    if fields.get("colour") in CORRECTIONS: shown["colour"] = fields["colour"]
    scale = fields.get("scale", "").strip()
    shown["scale"] = SCALE_VALUES.get(scale, DEFAULT_SCALE)
    return shown


def save_scale(data, rom, scale):
    """The 3D resolution as a factor or "auto" (the menu's play-scale:<n>). The default is written too: what it is may
    change, the player's choice does not."""
    if scale not in SCALE_VALUES.values(): raise ValueError("unknown scale %r" % (scale,))
    path = _path(data, rom)
    fields = read_fields(path)
    fields["schema"] = 1
    fields["scale"] = str(scale)
    path.parent.mkdir(parents=True, exist_ok=True)
    write_fields(path, fields)


def _keep_differences(data, rom, fields, **chosen):
    """Store a game's key only where it differs from its system's default: picking the default again means
    following it."""
    base = view_defaults(data, system_of(rom))
    fields["schema"] = 1
    for key, value in chosen.items():
        if value == base[key]: fields.pop(key, None)
        else: fields[key] = value


def save_view(data, rom, fit, second, frame="off"):
    """fit and second as indexes, frame by name (the menu's play-graphics:<fit>:<second>:<frame>)."""
    path = _path(data, rom)
    fields = read_fields(path)
    _keep_differences(data, rom, fields, fit=FITS[fit], second=SECONDS[second], frame=frame)
    path.parent.mkdir(parents=True, exist_ok=True)
    write_fields(path, fields)


def save_colour(data, rom, palette, correction):
    """palette and correction as indexes (the menu's play-color:<palette>:<correction>)."""
    path = _path(data, rom)
    fields = read_fields(path)
    _keep_differences(data, rom, fields, palette=PALETTES[palette], colour=CORRECTIONS[correction])
    path.parent.mkdir(parents=True, exist_ok=True)
    write_fields(path, fields)
