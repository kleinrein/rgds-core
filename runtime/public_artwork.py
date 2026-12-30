"""Credential-free cover providers for every system. No ROM bytes are uploaded."""
import re
import time
import unicodedata
import urllib.error
import urllib.parse
import urllib.request
import zipfile
from html.parser import HTMLParser
from pathlib import Path

# Imported lazily by scraper so startup/indexing never loads network catalogs.
from scraper import ScraperError, NotFound

PROVIDERS = ("auto", "gametdb", "libretro")
# Libretro's box-art catalogue and No-Intro serials, per system (GameTDB is DS only).
CATALOGS = {
    "nds": "Nintendo - Nintendo DS",
    "gba": "Nintendo - Game Boy Advance",
    "gbc": "Nintendo - Game Boy Color",
    "gb": "Nintendo - Game Boy",
    "nes": "Nintendo - Nintendo Entertainment System",
    "snes": "Nintendo - Super Nintendo Entertainment System",
    "n64": "Nintendo - Nintendo 64",
    "md": "Sega - Mega Drive - Genesis",
    "sms": "Sega - Master System - Mark III",
    "gg": "Sega - Game Gear",
    "sg": "Sega - SG-1000",
    "segacd": "Sega - Mega-CD - Sega CD",
    "pico": "Sega - PICO",
    "coleco": "Coleco - ColecoVision",
    "intellivision": "Mattel - Intellivision",
    "msx": "Microsoft - MSX",
    "cpc": "Amstrad - CPC",
    "pce": "NEC - PC Engine - TurboGrafx 16",
    "pcecd": "NEC - PC Engine CD - TurboGrafx-CD",
    "atari": "Atari - 2600",
    "atari7800": "Atari - 7800",
    "atari5200": "Atari - 5200",
    "lynx": "Atari - Lynx",
    # The WonderSwan's and the Neo Geo Pocket's shelves hold both machines' games; a Color one is in the Color's
    # lists (COLOUR_LISTS)
    "wonderswan": "Bandai - WonderSwan",
    "wsc": "Bandai - WonderSwan Color",
    "ngp": "SNK - Neo Geo Pocket",
    "ngpc": "SNK - Neo Geo Pocket Color",
    "vb": "Nintendo - Virtual Boy",
    "arcade": "MAME",
    "amiga": "Commodore - Amiga",
    "dos": "DOS",
    "psx": "Sony - PlayStation",
    "zx": "Sinclair - ZX Spectrum",
    "c64": "Commodore - 64",
    "3ds": "Nintendo - Nintendo 3DS",
    "psp": "Sony - PlayStation Portable",
    "dc": "Sega - Dreamcast",
    "saturn": "Sega - Saturn",
    "scummvm": "ScummVM"
}


def libretro_base(system):
    return "https://thumbnails.libretro.com/" + urllib.parse.quote(CATALOGS[system]) + "/Named_Boxarts/"


def serials_url(system):
    return "https://raw.githubusercontent.com/libretro/libretro-database/master/metadat/no-intro/" + urllib.parse.quote(
        CATALOGS[system]
    ) + ".dat"


def serials_file(system):
    """The cache name of a system's No-Intro list. Game codes (names_for_code) and CRC names (game_info) both read
    it: one file, downloaded once a week."""
    return ("ds" if system == "nds" else system) + "-serials.dat"


LIBRETRO = libretro_base("nds")
SERIALS = serials_url("nds")
HOSTS = {"thumbnails.libretro.com", "art.gametdb.com", "www.gametdb.com", "raw.githubusercontent.com"}
# Only release tags are discarded. Parenthetical words can be part of a title.
TAGS = re.compile(
    r"\((?:USA|Europe|Japan|World|Australia|Canada|France|Germany|Italy|Spain|Korea|China|Taiwan|Norway|Denmark|Sweden|Netherlands|United Kingdom|Scandinavia|Russia|Rev \d+|v\d+(?:\.\d+)*[a-z]?|Beta[^)]*|Demo[^)]*|Proto[^)]*|NDSi Enhanced|[A-Z][a-z](?:,[A-Z][a-z])*)\)",
    re.I
)


def display_title(name):
    name = TAGS.sub("", re.sub(r"\[[^]]*\]", "", name))
    name = re.sub(r"^\d{4}\s*[-.]\s*", "", name).strip()
    if name.endswith(", The"): name = "The " + name[:-5]
    return " ".join(name.split())


def serial_index(raw):
    result = {}
    for block in re.findall(r'^game \(\s*$(.*?)^\)', raw, re.M | re.S):
        name = re.search(r'^\s*name "([^"\n]+)"', block, re.M)
        # 3DS lists give the whole product code: CTR-P-AMKP
        code = re.search(r'^\s*serial "(?:CTR-[A-Z]-)?([A-Z0-9]{4})"', block, re.M)
        if name and code:
            result.setdefault(code[1], []).append(name[1])
    if not result: raise ScraperError("The artwork title catalog was unreadable.")
    return result


def allowed(url):
    parts = urllib.parse.urlsplit(url)
    return parts.scheme == "https" and parts.hostname in HOSTS and parts.port in (None, 443) and not parts.username


class PublicRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, request, fp, code, message, headers, newurl):
        if not allowed(newurl) or urllib.parse.urlsplit(request.full_url
                                                        ).hostname != urllib.parse.urlsplit(newurl).hostname:
            raise ScraperError("Artwork service returned an unexpected redirect.")
        return super().redirect_request(request, fp, code, message, headers, newurl)


def rom_details(path):
    path = Path(path)
    # A .7z's contents are unreadable here (no 7z reader in Python): its file name names the game.
    if path.suffix.lower() == ".7z": return path.stem, ""
    import dsiware  # a DSiWare .cia's game code is in the game inside it
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path) as archive:
            entries = [i for i in archive.infolist() if Path(i.filename).suffix.lower() in dsiware.SUFFIXES]
            if len(entries) != 1 or entries[0].file_size > 1024**3:
                raise NotFound("ZIP must contain one DS game.")
            name = Path(entries[0].filename).stem
    else:
        name = path.stem
    try:
        header = dsiware.read_header(path, 16) or b""
    except dsiware.Unreadable:
        header = b""
    code = header[12:16].decode("ascii", errors="replace")
    return name, code if re.fullmatch(r"[A-Z0-9]{4}", code) and code not in ("####", "0000") else ""


def ctr_code(header):
    """A 3DS game's code from its product code, CTR-P-AMKP: in the first partition of a card image, or a lone CXI."""
    for base in (0x4000, 0):
        if header[base + 0x100:base + 0x104] == b"NCCH":
            serial = header[base + 0x150:base + 0x160].split(b"\0")[0].decode("ascii", errors="replace")
            found = re.fullmatch(r"CTR-[A-Z]-([A-Z0-9]{4})", serial)
            return found[1] if found else ""
    return ""


# A Color cartridge on a shelf shared with the first machine, by its extension: its own cover, information and
# ScreenScraper lists.
COLOUR_LISTS = {("wonderswan", ".wsc"): "wsc", ("ngp", ".ngc"): "ngpc", ("ngp", ".ngpc"): "ngpc"}


def rom_identity(path):
    """(system, name, game code). Other systems' codes: the GBA header's at 0xAC, the 3DS's product code; GB has none."""
    from play_options import SYSTEMS, system_of
    system = system_of(path)
    if system == "nds":
        return (system,) + rom_details(path)
    path = Path(path)
    if system == "scummvm": return system, path.parent.name, ""  # a game is its folder
    # An EasyRPG game is its folder too (its database is RPG_RT.ldb in every game), or a zip named as the game.
    if system == "easyrpg":
        return system, (path.parent.name if path.suffix.lower() == ".ldb" else path.stem), ""
    if path.suffix.lower() == ".7z": return system, path.stem, ""  # by its name, as rom_details
    # A DOS game is a zip of its folder (.exe, .com, data): nothing in it says which game, the file name does.
    if system == "dos" and path.suffix.lower() == ".zip": return system, path.stem, ""
    # A Flash game is a movie or a Flashpoint pack of web files: its name is the file's.
    if system == "flash": return system, path.stem, ""
    if system == "switch":
        from switch_game import title
        return system, title(path) or path.stem, ""
    if path.suffix.lower() == ".zip":
        with zipfile.ZipFile(path) as archive:
            entries = [
                i for i in archive.infolist()
                if any(Path(i.filename).suffix.lower() in suffixes for suffixes in SYSTEMS.values())
            ]
            if len(entries) != 1 or entries[0].file_size > 64 * 1024**2: raise NotFound("ZIP must contain one game.")
            with archive.open(entries[0]) as stream:
                header = stream.read(0xB0)
            name = Path(entries[0].filename).stem
            system = COLOUR_LISTS.get((system, Path(entries[0].filename).suffix.lower()), system)
    else:
        with path.open("rb") as stream:
            if system == "3ds" and path.suffix.lower() == ".cia":  # the program comes after its tickets
                import ctr_content
                stream.seek(ctr_content.game_ncch(path)[0])
            header = stream.read(0x4200 if system == "3ds" else 0xB0)
        name = path.stem
        system = COLOUR_LISTS.get((system, path.suffix.lower()), system)
    if system == "3ds": return system, name, ctr_code(header)
    code = header[0xAC:0xB0].decode("ascii", errors="replace") if system == "gba" else ""
    return system, name, code if re.fullmatch(r"[A-Z0-9]{4}", code) else ""


def title_key(name):
    name = display_title(name).translate(str.maketrans({"ø": "o", "Ø": "O", "æ": "ae", "Æ": "Ae", "œ": "oe"}))
    return "".join(c for c in unicodedata.normalize("NFKD", name).casefold() if c.isalnum())


class CoverIndex(HTMLParser):
    def __init__(self):
        super().__init__()
        self.names = []

    def handle_starttag(self, tag, attrs):
        href = dict(attrs).get("href", "")
        name = urllib.parse.unquote(href)
        if tag == "a" and name.endswith(".png") and "/" not in name and "\\" not in name:
            self.names.append(name[:-4])


# After a host fails twice in a row it is left alone this long; a second outage in one run gives it up for the run.
OUTAGE_PAUSE = 60
OUTAGE_STRIKES = 2


class PublicClient:
    def __init__(self, provider="auto", opener=None, cache=None, cancelled=None):
        if provider not in PROVIDERS[:3]: raise ScraperError("Unknown public artwork provider.")
        self.provider = provider
        self.opener = opener or urllib.request.build_opener(PublicRedirect()).open
        self.next_request = 0.0
        self.index = None  # the DS catalogue
        self.serials = None
        self.indexes, self.serial_sets = {}, {}  # other systems
        self.cache = Path(cache) if cache else None
        self.cancelled = cancelled or (lambda: False)
        self.unavailable = {}

    def fetch(self, url, limit=8 * 1024 * 1024):
        if not allowed(url): raise ScraperError("Unrecognized artwork address.")
        host = urllib.parse.urlsplit(url).hostname
        until, strikes = self.unavailable.get(host, (0.0, 0))
        if until > time.monotonic():
            # The first outage is waited out: a Wi-Fi blip is a pause, not a run of games saved as errors.
            # A host that fails again is down for this run, and the rest of the games do not wait for it.
            if strikes >= OUTAGE_STRIKES:
                raise ScraperError("Artwork service temporarily unavailable. Retry missing artwork later.")
            for _ in range(max(0, int((until - time.monotonic()) / 0.25)) + 1):
                if self.cancelled(): raise KeyboardInterrupt()
                time.sleep(0.25)
        for attempt in range(2):
            if self.cancelled(): raise KeyboardInterrupt()
            delay = self.next_request - time.monotonic()
            if delay > 0: time.sleep(delay)
            if self.cancelled(): raise KeyboardInterrupt()
            try:
                request = urllib.request.Request(url, headers={"User-Agent": "RGDS/0.0.1 (personal artwork cache)"})
                with self.opener(request, timeout=12) as response:
                    if not allowed(response.geturl()) or host != urllib.parse.urlsplit(response.geturl()).hostname:
                        raise ScraperError("Artwork service returned an unexpected redirect.")
                    content = response.read(limit + 1)
                if len(content) > limit: raise ScraperError("Artwork response exceeds the size limit.")
                self.unavailable.pop(host, None)
                return content
            except urllib.error.HTTPError as error:
                try:
                    error.close()
                except (AttributeError, KeyError, OSError):
                    pass  # an error without a body (fp=None)
                if error.code == 404:
                    self.unavailable.pop(host, None)  # it answered
                    raise NotFound("No matching cover found.") from None
                retryable = error.code in (408, 429, 500, 502, 503, 504)
                if not retryable or attempt:
                    self.unavailable[host] = (time.monotonic() + OUTAGE_PAUSE, strikes + 1)
                    raise ScraperError(
                        "Artwork service unavailable (HTTP %d). Retry missing artwork later." % error.code
                    ) from None
            except (urllib.error.URLError, TimeoutError, OSError):
                if attempt:
                    self.unavailable[host] = (time.monotonic() + OUTAGE_PAUSE, strikes + 1)
                    raise ScraperError("Could not reach artwork service. Check Wi-Fi.") from None
            finally:
                self.next_request = time.monotonic() + (1.0 if attempt == 0 else 0.5)
        raise ScraperError("Artwork service unavailable.")

    def catalog(self, filename, url, parse):
        path = self.cache / filename if self.cache else None
        saved = None
        if path:
            try:
                saved = path.read_bytes()
                if len(saved) > 8 * 1024 * 1024: saved = None
                elif time.time() - path.stat().st_mtime < 7 * 86400: return parse(saved.decode("utf-8-sig"))
            except (OSError, UnicodeError, ScraperError):
                saved = None
        try:
            raw = self.fetch(url)
            value = parse(raw.decode("utf-8-sig"))
        except NotFound:
            raise NotFound("The catalog has no list for this system.") from None  # gone, not down: no stale copy
        except (ScraperError, UnicodeError):
            if saved:
                try:
                    return parse(saved.decode("utf-8-sig"))
                except (UnicodeError, ScraperError):
                    pass
            raise ScraperError("The artwork catalog is unavailable. Retry missing artwork later.") from None
        if path:
            try:
                path.parent.mkdir(parents=True, exist_ok=True)
                pending = path.with_suffix(".pending")
                pending.write_bytes(raw)
                pending.replace(path)
            except OSError:
                pass  # A catalog cache is optional; the cover still works.
        return value

    def names_for_code(self, code, system="nds"):
        if not code: return []
        if system != "nds":
            if system not in self.serial_sets:
                self.serial_sets[system] = self.catalog(serials_file(system), serials_url(system), serial_index)
            return self.serial_sets[system].get(code, [])
        if self.serials is None: self.serials = self.catalog(serials_file("nds"), SERIALS, serial_index)
        return self.serials.get(code, [])

    def gametdb(self, name, code):
        if not code: raise NotFound("This ROM has no retail game code.")
        region = {
            "E": "US",
            "J": "JA",
            "D": "DE",
            "F": "FR",
            "I": "IT",
            "S": "ES",
            "K": "KO",
            "N": "NO",
            "H": "NL",
            "V": "SE"
        }.get(code[-1], "EN")
        for language in dict.fromkeys((region, "EN", "US", "JA", *(("DK", "SE") if code[-1] == "N" else ()))):
            url = "https://art.gametdb.com/ds/coverS/%s/%s.png" % (language, code)
            try:
                raw = self.fetch(url)
                return raw, {"provider": "GameTDB", "provider_id": code, "artwork_url": url}
            except NotFound:
                pass
        raise NotFound("No matching GameTDB cover found.")

    def gametdb_3ds(self, code):
        """GameTDB's 3DS cover for an exact game code: the flat front, 400 px wide."""
        if not code: raise NotFound("This ROM has no retail game code.")
        region = {
            "E": "US",
            "J": "JA",
            "D": "DE",
            "F": "FR",
            "I": "IT",
            "S": "ES",
            "K": "KO",
            "H": "NL",
            "Z": "ZH"
        }.get(code[-1], "EN")
        for language in dict.fromkeys((region, "EN", "US", "JA")):
            for kind, extension in (("coverM", "jpg"), ("box", "png")):
                url = "https://art.gametdb.com/3ds/%s/%s/%s.%s" % (kind, language, code, extension)
                try:
                    raw = self.fetch(url)
                except NotFound:
                    continue
                meta = {"provider": "GameTDB", "provider_id": code, "artwork_url": url, "artwork_match": "game_code"}
                try:
                    names = self.names_for_code(code, "3ds")
                except ScraperError:
                    names = []  # the picture is what was asked for
                if names: meta["artwork_title"] = display_title(names[0])
                return raw, meta
        raise NotFound("No matching GameTDB cover found.")

    def libretro(self, name, code, system="nds"):
        base = LIBRETRO if system == "nds" else libretro_base(system)
        exact = re.sub(r'[&*/:`<>?\\|]', '_', name)
        url = base + urllib.parse.quote(exact, safe="") + ".png"
        matched_by = "filename"
        try:
            raw = self.fetch(url)
        except NotFound:

            def parse(raw):
                parser = CoverIndex()
                parser.feed(raw)
                if not parser.names: raise ScraperError("The artwork catalog was unreadable.")
                return parser.names

            if system == "nds":
                if self.index is None: self.index = self.catalog("ds-covers.html", LIBRETRO, parse)
                index = self.index
            else:
                if system not in self.indexes:
                    self.indexes[system] = self.catalog(system + "-covers.html", base, parse)
                index = self.indexes[system]
            matches = [candidate for candidate in index if title_key(candidate) == title_key(name)]
            if not matches:
                # An exact header serial recovers renamed/localized dumps. No
                # approximate title/substring guesses that can cross sequels.
                names = self.names_for_code(code, system)
                keys = {title_key(candidate) for candidate in names}
                matches = [candidate for candidate in index if title_key(candidate) in keys]
                matched_by = "game_code"
            if not matches:
                raise NotFound("No cover in the public catalogs. Try a matching title in Game options > Artwork.")
            preferred = {
                "E": "USA",
                "J": "Japan",
                "K": "Korea",
                "N": "Norway",
                "D": "Germany",
                "F": "France"
            }.get(code[-1:] or "", "Europe")
            regional = [candidate for candidate in matches if "(" + preferred in candidate]
            choices = regional or matches
            exact_region = [candidate for candidate in choices if candidate == name]
            selected = exact_region[0] if exact_region else sorted(choices, key=lambda x: ("(Rev " in x, len(x), x))[0]
            # Different localized titles sharing a serial need the filename to
            # disambiguate. A provider must not silently choose another game.
            if len({title_key(candidate) for candidate in choices}) > 1:
                raise NotFound(
                    "More than one title matches this game code. Set the matching title in Game options > Artwork."
                )
            url = base + urllib.parse.quote(selected, safe="") + ".png"
            raw = self.fetch(url)
            exact = selected
        return raw, {
            "provider": "Libretro",
            "provider_id": exact,
            "artwork_url": url,
            "artwork_match": matched_by,
            "artwork_title": display_title(exact)
        }

    def artwork(self, rom, name_override=""):
        system, name, code = rom_identity(rom)
        if system == "gw":
            # No catalogue to ask: the simulator holds a scan of the machine itself.
            from gw_art import cover
            raw = cover(rom)
            if not raw: raise NotFound("This simulator holds no picture of its machine.")
            return raw, {"provider": "Simulator", "artwork_title": name}
        if system == "switch":
            # No public catalogue; homebrew carries its own picture (a game from the shop: ScreenScraper).
            from switch_game import picture
            raw = picture(rom)
            if not raw: raise NotFound("There is no public cover catalog for this system.")
            return raw, {"provider": "Homebrew", "artwork_title": name}
        if system == "flash":
            # Flashpoint's own logo (or a screenshot), copied beside the shelf by the import (flashpoint.py).
            from flashpoint import image
            raw = image(rom, "logo") or image(rom, "screenshot")
            if not raw: raise NotFound("This game came without Flashpoint's pictures.")
            return raw, {"provider": "Flashpoint", "artwork_title": name}
        if system != "nds":
            if system not in CATALOGS: raise NotFound("There is no public cover catalog for this system.")
            if system == "3ds" and code and not name_override.strip():
                # File names say little here (mk7.cci); the game code is exact.
                try:
                    return self.gametdb_3ds(code)
                except NotFound:
                    pass
            # Other systems: Libretro's catalogue for that system (GameTDB has DS covers only).
            return self.libretro(name_override.strip() or name, "" if name_override.strip() else code, system)
        name, code = rom_details(rom)
        # An explicit matching title intentionally overrides header identity for
        # hacks/homebrew or a correction. It never renames the ROM or save path.
        if name_override.strip(): return self.libretro(name_override.strip(), "")
        if self.provider == "gametdb": return self.gametdb(name, code)
        if self.provider == "libretro": return self.libretro(name, code)
        # Automatic prefers Libretro's box art (512 px, stored at 384) for the
        # large cover screen; GameTDB's coverS is 128x115. GameTDB's exact
        # game-code match remains the fallback for titles Libretro lacks.
        error = None
        try:
            return self.libretro(name, code)
        except ScraperError as failure:
            error = failure
        try:
            return self.gametdb(name, code)
        except NotFound:
            if error and not isinstance(error, NotFound): raise error
            raise
