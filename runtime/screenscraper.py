"""ScreenScraper as an artwork source, for every system: covers, game information and extra pictures.

Optional and signed in: the player's own screenscraper.fr account (scraper.py login) plus this build's developer
credentials (scraper.credentials). One jeuInfos request per game answers the cover, the details and the pictures
together, which is why it is quicker than the public catalogs. A game ScreenScraper does not know, or a run that
reached the account's daily quota, falls back to the public catalogs (public_artwork.PublicClient), so turning it on
never loses a cover the public sources would have found.

Only the ROM's CRC32, size and file name are sent; ROM contents are never uploaded. The CRC of a zipped game comes
from the ZIP directory and big discs (PSP, 3DS, PlayStation) are matched by name and size, so nothing is unpacked or
read whole.
"""
import os
import re
import shutil
import tempfile
import time
import zipfile
import zlib
from pathlib import Path

import public_artwork as art
from game_info import GameInfo, clean_genre, release_text, rom_crc
from age_rating import minimum_age
from library import read_fields, write_fields
from scraper import Client, ScraperError, NotFound, image_to_bmp

# ScreenScraper's systemesListe ids for the launcher's systems.
SYSTEMS = {
    "md": 1,
    "sms": 2,
    "nes": 3,
    "snes": 4,
    "gb": 9,
    "gbc": 10,
    "gba": 12,
    "n64": 14,
    "nds": 15,
    "3ds": 17,
    "switch": 225,
    "gg": 21,
    "segacd": 20,
    "sg": 109,
    "pico": 250,
    "pico8": 234,
    "coleco": 48,
    "intellivision": 115,
    "msx": 113,
    "cpc": 65,
    "pce": 31,
    "pcecd": 114,
    "atari": 26,
    "atari7800": 41,
    "atari5200": 40,
    "lynx": 28,
    # One shelf each, two lists: public_artwork.rom_identity names a Color game's
    "wonderswan": 45,
    "wsc": 46,
    "ngp": 25,
    "ngpc": 82,
    "vb": 11,
    "amiga": 64,
    "dos": 135,
    "gw": 52,
    "arcade": 75,
    "psx": 57,
    "ps2": 58,
    "psp": 61,
    "dc": 23,
    "saturn": 22,
    "c64": 66,
    "zx": 76,
    "scummvm": 123
}
# Bigger than this is matched by name and size: a disc's CRC means reading all of it.
HASH_LIMIT = 64 * 1024**2
INDEX_FILES = (".cue", ".m3u", ".m3u8", ".ccd", ".toc", ".gdi", ".chd")
# Release words in No-Intro style names -> ScreenScraper regions.
NAME_REGIONS = (
    ("USA", "us"), ("Europe", "eu"), ("Japan", "jp"), ("World", "wor"), ("Germany", "de"), ("France", "fr"),
    ("Spain", "sp"), ("Italy", "it"), ("Korea", "kr"), ("Australia", "au"), ("Brazil", "br"), ("Netherlands", "nl"),
    ("Sweden", "se"), ("Norway", "no"), ("Denmark", "dk"), ("Finland", "fi"), ("China", "cn")
)
# The last letter of a DS/GBA/3DS game code -> region.
CODE_REGIONS = {
    "E": "us",
    "J": "jp",
    "P": "eu",
    "D": "de",
    "F": "fr",
    "I": "it",
    "S": "sp",
    "K": "kr",
    "H": "nl",
    "N": "no",
    "V": "eu",
    "U": "au"
}
FALLBACK_REGIONS = ("wor", "eu", "us", "ss", "jp")
# The age boards the launcher knows (age_rating.py), in the order one is preferred.
BOARDS = ("PEGI", "ESRB", "USK", "CERO")
# Errors after which this run stops asking ScreenScraper and uses the public catalogs for the rest.
STOPPING = (401, 403, 430, 431)
FAILURE_LIMIT = 5
PICTURE_MEDIA = {"snap": ("ss", "snap.bmp"), "title": ("sstitle", "title.bmp")}
# The largest manual measured was 16.5 MB (docs/MANUALS.md#limits); well beyond that is not worth the card.
MANUAL_LIMIT = 64 * 1024**2
# Manuals download by themselves, so they never take the last of the card, where the saves live too.
MANUAL_FREE_RESERVE = 1024**3
# No manual is fetched for these, whose games cannot show one, and nothing is remembered, so a build that reads them
# fetches theirs. DS is fetched ahead of its reading mode (the owner's choice, docs/MANUALS.md#how-it-works).
NO_MANUALS = ("3ds", "gw", "switch")


def game_entry(path, system):
    """(file name, size, CRC32 or '') of the game itself: the one game file in a ZIP, a folder for ScummVM."""
    path = Path(path)
    if system == "scummvm": return path.parent.name, 0, ""
    if path.suffix.lower() == ".7z": return path.name, 0, ""  # its contents unreadable here: by name only
    if system == "dos" and path.suffix.lower() == ".zip": return path.name, path.stat().st_size, ""  # a zipped folder
    if path.suffix.lower() == ".zip":
        from play_options import SYSTEMS as SUFFIXES
        suffixes = {s for values in SUFFIXES.values() for s in values} | {".nds", ".dsi", ".srl", ".cia"}
        with zipfile.ZipFile(path) as archive:
            entries = [i for i in archive.infolist() if Path(i.filename).suffix.lower() in suffixes]
        if len(entries) != 1: raise NotFound("ZIP must contain one game.")
        entry = entries[0]
        return Path(entry.filename).name, entry.file_size, "%08X" % (entry.CRC & 0xffffffff)
    size = path.stat().st_size
    # A disc's index file (or its list) is a few hundred bytes naming the tracks: its CRC matches no game.
    if size > HASH_LIMIT or path.suffix.lower() in INDEX_FILES: return path.name, size, ""
    return path.name, size, rom_crc(path)


def regions(name, code=""):
    """ScreenScraper regions to try, the ROM's own first."""
    found = [region for word, region in NAME_REGIONS if re.search(r"\(([^)]*\b)?" + word + r"\b", name)]
    if code[-1:] in CODE_REGIONS: found.append(CODE_REGIONS[code[-1]])
    return tuple(dict.fromkeys(found + list(FALLBACK_REGIONS)))


def pick(entries, order, key="text"):
    """The value of the first entry in the preferred region, else the first one with a value."""
    if not isinstance(entries, list): return ""
    entries = [e for e in entries if isinstance(e, dict) and e.get(key)]
    for region in order:
        for entry in entries:
            if entry.get("region") == region: return str(entry[key]).strip()
    return str(entries[0][key]).strip() if entries else ""


def beside_names(rom):
    """The manuals a player can put beside a ROM, as RG DS Play looks for them (play/src/reader/manual.cpp,
    find_manuals; src/launcher/manual_mark.hpp). Keep the three in step."""
    rom = Path(rom)
    stems = [rom.stem] + ([rom.name] if rom.is_dir() else [])
    return [
        rom.parent / (stem + ext) for stem in stems for kind in (".pdf", ".cbz", ".manual")
        for ext in (kind, kind.upper())
    ]


def library_manuals(item):
    """Whatever the game's library folder already holds as its manual, in any spelling."""
    try:
        return [p for p in Path(item).iterdir() if p.name.lower() in ("manual.pdf", "manual.cbz", "manual")]
    except FileNotFoundError:
        return []


def file_crc(path):
    value = 0
    with open(path, "rb") as stream:
        while True:
            chunk = stream.read(1024 * 1024)
            if not chunk: return "%08X" % value
            value = zlib.crc32(chunk, value)


def downloaded_manual(item):
    """Whether the library's only manual is the file we saved, unchanged: manual.ini remembers its size and CRC.
    Anything else is the player's and is never replaced."""
    path = Path(item) / "manual.pdf"
    if library_manuals(item) != [path] or not path.is_file(): return False
    saved = read_fields(Path(item) / "manual.ini")
    return saved.get("size") == str(path.stat().st_size) and saved.get("crc") == file_crc(path)


def text_of(value):
    return str(value.get("text", "")).strip() if isinstance(value, dict) else ""


def information(jeu, order):
    """({info.ini fields}, {LANGUAGE: synopsis}) from one jeuInfos game."""
    genres = []
    for genre in sorted(
        [g for g in jeu.get("genres") or [] if isinstance(g, dict)], key=lambda g: str(g.get("principale", "0")) != "1"
    ):
        names = [n for n in genre.get("noms") or [] if isinstance(n, dict)]
        english = next((n.get("text") for n in names if n.get("langue") == "en"), "")
        if english and english not in genres: genres.append(english)
    date = pick(jeu.get("dates"), order)
    year, month, day = (re.findall(r"\d+", date) + ["", "", ""])[:3]
    rating = ""
    ratings = {
        str(c.get("type", "")).upper(): str(c.get("text", "")).strip()
        for c in jeu.get("classifications") or [] if isinstance(c, dict)
    }
    for board in BOARDS:
        if minimum_age(board + " " + ratings.get(board, "")) is not None:
            rating = board + " " + ratings[board]
            break
    players = [int(n) for n in re.findall(r"\d+", text_of(jeu.get("joueurs")))]
    synopses = {}
    for entry in jeu.get("synopsis") or []:
        if not isinstance(entry, dict): continue
        language = str(entry.get("langue", "")).upper()
        if re.fullmatch(r"[A-Z]{2,3}", language) and str(entry.get("text", "")).strip():
            synopses.setdefault(language, str(entry["text"]).strip())
    fields = {
        "info_title": pick(jeu.get("noms"), order),
        "developer": text_of(jeu.get("developpeur")),
        "publisher": text_of(jeu.get("editeur")),
        # "Action" and "Action / Adventure" are two genres there: each word once.
        "genre": ", ".join(dict.fromkeys(clean_genre(", ".join(genres[:2])).split(", "))),
        "release": release_text(year, month, day),
        "rating": rating,
        "players": str(max(players)) if players else ""
    }
    return fields, synopses


class ScreenScraperClient:
    """Covers from ScreenScraper with a public-catalog fallback; the same shape as PublicClient.artwork."""
    provider = "screenscraper"

    def __init__(self, client, public):
        self.client, self.public = client, public
        self.cache = public.cache  # GameInfo keeps its catalogs here
        self.stopped = ""  # why this run stopped asking ScreenScraper, if it did
        self.failures = 0  # games in a row it could not answer (busy, closed, unreadable)
        self.games = {}  # (rom, matching title) -> jeu or the NotFound it gave: the cover and the details share it

    def login(self):
        return self.client.login()

    def request(self, endpoint, params=None, media=False):
        return self.attempt(lambda: self.client.request(endpoint, params, media))

    def attempt(self, ask):
        for attempt in range(2):
            try:
                return ask()
            except NotFound:
                raise
            except ScraperError as error:
                code = getattr(error, "status", 0)
                if code in STOPPING:
                    self.stopped = str(error)
                    raise
                if code != 429 or attempt: raise
                time.sleep(3)  # too many requests at once for this account: once more, slower

    def game(self, rom, name_override=""):
        key = (str(rom), name_override.strip())
        if key not in self.games:
            if len(self.games) > 4: self.games.clear()  # one game at a time; a few kept for its pictures
            try:
                self.games[key] = self.lookup(rom, name_override.strip())
            except NotFound as missing:
                self.games[key] = missing
        found = self.games[key]
        if isinstance(found, NotFound): raise found
        return found

    def lookup(self, rom, override):
        system, name, code = art.rom_identity(rom)
        if system not in SYSTEMS: raise NotFound("ScreenScraper has no list for this system.")
        if override:
            # A matching title the player typed: ScreenScraper's search, best match first.
            found = self.request("jeuRecherche.php", {"systemeid": SYSTEMS[system], "recherche": override})
            games = found.get("jeux") if isinstance(found, dict) else None
            games = [g for g in games or [] if isinstance(g, dict) and str(g.get("id", "")).isdigit()]
            if not games: raise NotFound("ScreenScraper has no game by that title.")
            jeu = games[0]
            if not jeu.get("medias"):
                jeu = self.request("jeuInfos.php", {"systemeid": SYSTEMS[system], "gameid": jeu["id"]}).get("jeu")
        else:
            filename, size, crc = game_entry(rom, system)
            params = {"systemeid": SYSTEMS[system], "romtype": "dossier" if system == "scummvm" else "rom"}
            params["romnom"] = filename
            if size: params["romtaille"] = size
            if crc: params["crc"] = crc
            jeu = self.request("jeuInfos.php", params).get("jeu")
        if not isinstance(jeu, dict) or not str(jeu.get("id", "")).isdigit():
            raise NotFound("ScreenScraper has no match for this game.")
        jeu["_system"], jeu["_order"] = system, regions(name, code)
        return jeu

    @staticmethod
    def media_entry(jeu, kind, usable=lambda entry: True):
        """The entry of `kind` in the best region, or None."""
        entries = [m for m in jeu.get("medias") or [] if isinstance(m, dict) and m.get("type") == kind and usable(m)]
        if not entries: return None
        return next((m for r in jeu["_order"] for m in entries if m.get("region") == r), entries[0])

    @staticmethod
    def media_params(jeu, entry):
        kind, region = entry["type"], entry.get("region")
        return {
            "systemeid": SYSTEMS[jeu["_system"]],
            "jeuid": jeu["id"],
            "media": "%s(%s)" % (kind, region) if region else kind
        }

    def media(self, jeu, kind):
        """A picture of `kind` (box-2D, ss, sstitle) in the best region, at most 384 px."""
        entry = self.media_entry(jeu, kind)
        if not entry: raise NotFound("ScreenScraper has no picture of this kind for this game.")
        return self.request(
            "mediaJeu.php",
            dict(self.media_params(jeu, entry), maxwidth=384, maxheight=384, outputformat="png"),
            media=True
        )

    def manual(self, jeu, item):
        """The game's scanned manual, in the region its cover would come from, saved as the library's manual.pdf."""
        entry = self.media_entry(jeu, "manuel", lambda m: str(m.get("format") or "pdf").lower() == "pdf")
        if not entry: raise NotFound("ScreenScraper has no manual for this game.")
        size = str(entry.get("size") or "")
        size = int(size) if size.isdigit() else 0
        if size > MANUAL_LIMIT: raise NotFound("This game's manual is too large to download.")
        item = Path(item)
        item.mkdir(parents=True, exist_ok=True)
        if shutil.disk_usage(item).free < MANUAL_FREE_RESERVE + size:
            raise ScraperError("Not enough free space for the manual.")
        # A name the reader does not look for, until the whole file is on the card.
        fd, pending = tempfile.mkstemp(prefix=".pending-", suffix=".part", dir=item)
        try:
            with os.fdopen(fd, "wb") as stream:

                def ask():
                    stream.seek(0)
                    stream.truncate()
                    return self.client.download(
                        "mediaJeu.php", self.media_params(jeu, entry), stream, MANUAL_LIMIT, self.public.cancelled, size
                    )

                received = self.attempt(ask)
                stream.flush()
                os.fsync(stream.fileno())
            crc = file_crc(pending)
            # Asked again: a download takes long enough for the player to have put their own there.
            if library_manuals(item) and not downloaded_manual(item): return
            os.replace(pending, item / "manual.pdf")
            write_fields(
                item / "manual.ini", {
                    "source": "ScreenScraper",
                    "region": entry.get("region", ""),
                    "size": received,
                    "crc": crc
                }
            )
        finally:
            Path(pending).unlink(missing_ok=True)

    def artwork(self, rom, name_override=""):
        # Whether ScreenScraper itself answered "no such game": a cover the public catalogs then lack is only
        # remembered as unmatched (scraper.scrape) when both sources really said no.
        self.unsure = bool(self.stopped)
        if not self.stopped:
            try:
                jeu = self.game(rom, name_override)
                raw = self.media(jeu, "box-2D")
                self.failures = 0
                return raw, {
                    "provider": "ScreenScraper",
                    "provider_id": str(jeu["id"]),
                    "artwork_title": pick(jeu.get("noms"), jeu["_order"]),
                    "artwork_match": "title" if name_override.strip() else "rom"
                }
            except NotFound:
                self.failures = 0
            except ScraperError as error:
                # Busy or closed for this game: the public catalogs answer it. Several in a row mean the service is
                # down, and the rest of the run does not wait for it.
                self.unsure = True
                self.failures += 1
                if self.failures >= FAILURE_LIMIT and not self.stopped: self.stopped = str(error)
        return self.public.artwork(rom, name_override)


class ScreenScraperInfo(GameInfo):
    """Game information and extra pictures from the game ScreenScraper already found for the cover."""
    def __init__(self, screenscraper, kinds):
        super().__init__(screenscraper.public, kinds)
        self.ss = screenscraper
        self.pending_gametdb = None

    def prepare(self, roms, data_item, force=False):
        # GameTDB answers the DS and 3DS games ScreenScraper does not know (or cannot answer today). Read only
        # when one of them first needs it: most runs never open the database.
        self.pending_gametdb = (roms, data_item, force)

    def gametdb(self):
        if self.pending_gametdb is None: return
        pending, self.pending_gametdb = self.pending_gametdb, None
        super().prepare(*pending)

    def supports(self, system):
        return system in SYSTEMS or super().supports(system)

    def needs_manual(self, rom, item, force):
        """Fetched only where it would be the one the reader opens: not over a manual beside the ROM or one of the
        player's own in the library. Fetch artwork on one game (force) renews our own download."""
        from play_options import system_of
        system = system_of(rom)
        if system not in SYSTEMS or system in NO_MANUALS: return False
        if any(path.exists() for path in beside_names(rom)): return False
        if library_manuals(item): return force and downloaded_manual(item)
        return force or read_fields(item / "info-status.ini").get("manual") != "missing"

    def manual(self, item, rom):
        self.ss.manual(self.jeu(rom, item), item)

    def process(self, rom, item, force=False):
        self.item = item  # its matching title picks the same game the cover used
        return super().process(rom, item, force)

    def jeu(self, rom, item):
        # Stopped (quota, closed account) is not "ScreenScraper has nothing": an error, so the game is asked again
        # on the next run instead of being saved as missing.
        if self.ss.stopped: raise ScraperError(self.ss.stopped)
        return self.ss.game(rom, read_fields(item / "artwork.ini").get("match_title", ""))

    @staticmethod
    def fallback(error, ask):
        """The public sources' answer; when ScreenScraper only failed, their "not found" stays a retryable error."""
        try:
            return ask()
        except NotFound:
            if isinstance(error, NotFound): raise
            raise error from None

    def information(self, rom, system, code):
        try:
            jeu = self.jeu(rom, self.item)
        except (NotFound, ScraperError) as error:
            if system in ("nds", "3ds"): self.gametdb()
            elif not super().supports(system): raise
            return self.fallback(error, lambda: super(ScreenScraperInfo, self).information(rom, system, code))
        fields, synopses = information(jeu, jeu["_order"])
        if not any(fields.values()) and not synopses: raise NotFound("ScreenScraper has no details for this game.")
        return fields, synopses, "ScreenScraper"

    def picture(self, item, kind, rom, system, name, code):
        try:
            raw = self.ss.media(self.jeu(rom, item), PICTURE_MEDIA[kind][0])
        except NotFound as error:
            if not super().supports(system): raise
            return self.fallback(
                error, lambda: super(ScreenScraperInfo, self).picture(item, kind, rom, system, name, code)
            )
        except ScraperError as error:
            if not self.ss.stopped or not super().supports(system): raise
            return self.fallback(
                error, lambda: super(ScreenScraperInfo, self).picture(item, kind, rom, system, name, code)
            )
        image_to_bmp(raw, item / PICTURE_MEDIA[kind][1])


def open_client(auth, public):
    """Signed in and paced to the account's own request rate."""
    client = ScreenScraperClient(Client(auth), public)
    client.login()
    return client
