"""ScreenScraper as an artwork source: one lookup per game, details and pictures, public fallback, sign-in."""
import errno
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "runtime"))
import library
import scraper
import screenscraper

JEU = {
    "id": "3",
    "noms": [{
        "region": "ss",
        "text": "Sonic"
    }, {
        "region": "eu",
        "text": "Sonic the Hedgehog"
    }],
    "editeur": {
        "text": "SEGA"
    },
    "developpeur": {
        "text": "Sonic Team"
    },
    "joueurs": {
        "text": "1-2"
    },
    "dates": [{
        "region": "us",
        "text": "1991-06-23"
    }, {
        "region": "eu",
        "text": "1991-06-21"
    }],
    "classifications": [{
        "type": "SS",
        "text": "3"
    }, {
        "type": "PEGI",
        "text": "3"
    }],
    "genres": [
        {
            "principale": "1",
            "noms": [{
                "langue": "fr",
                "text": "Plates-formes"
            }, {
                "langue": "en",
                "text": "Platform"
            }]
        }
    ],
    "synopsis": [{
        "langue": "en",
        "text": "Fast."
    }, {
        "langue": "fr",
        "text": "Rapide."
    }],
    "medias": [
        {
            "type": "box-2D",
            "region": "us"
        }, {
            "type": "box-2D",
            "region": "eu"
        }, {
            "type": "ss",
            "region": "wor"
        }, {
            "type": "sstitle",
            "region": "eu"
        }
    ]
}


class FakeClient(scraper.Client):
    def __init__(self, games=None, failure=None):
        super().__init__({})
        self.games, self.failure, self.calls = games if games is not None else {}, failure, []

    def request(self, endpoint, params=None, media=False):
        self.calls.append((endpoint, dict(params or {})))
        if self.failure and endpoint == "jeuInfos.php":
            error = scraper.ScraperError("Your daily ScreenScraper quota has been reached.")
            error.status = self.failure
            raise error
        if endpoint == "jeuInfos.php":
            if params.get("romnom") not in self.games: raise scraper.NotFound("No matching game found.")
            return {"jeu": json.loads(json.dumps(self.games[params["romnom"]]))}
        if endpoint == "mediaJeu.php": return b"PNG " + params["media"].encode()
        if endpoint == "jeuRecherche.php": return {"jeux": []}
        raise AssertionError(endpoint)


class FakePublic:
    def __init__(self, cache=None):
        self.cache, self.asked = cache, []

    def cancelled(self):
        return False

    def artwork(self, rom, name_override=""):
        self.asked.append(Path(rom).name)
        return b"PNG public", {"provider": "Libretro", "artwork_title": Path(rom).stem}


def save_picture(raw, path):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(raw)


class ScreenScraperTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.games = self.root / "games/md"
        self.games.mkdir(parents=True)
        for target in ("scraper.image_to_bmp", "screenscraper.image_to_bmp"):
            patcher = patch(target, save_picture)
            patcher.start()
            self.addCleanup(patcher.stop)

    def rom(self, name, content=b"MEGA DRIVE GAME"):
        path = self.games / name
        path.write_bytes(content)
        return path

    def test_zipped_game_is_matched_by_its_directory_crc_without_unpacking(self):
        content = b"SEGA" * 1000
        raw = self.rom("Sonic the Hedgehog (Europe).md", content)
        archive = self.games / "Sonic.zip"
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as output:
            output.writestr("Sonic the Hedgehog (Europe).md", content)
        crc = "%08X" % zlib.crc32(content)
        self.assertEqual(screenscraper.game_entry(raw, "md"), (raw.name, len(content), crc))
        self.assertEqual(screenscraper.game_entry(archive, "md"), (raw.name, len(content), crc))
        with patch.object(screenscraper, "HASH_LIMIT", 10):
            self.assertEqual(screenscraper.game_entry(raw, "md"), (raw.name, len(content), ""))

    def test_cover_details_and_pictures_come_from_one_lookup(self):
        rom = self.rom("Sonic the Hedgehog (Europe).md")
        fake = FakeClient({rom.name: JEU})
        client = screenscraper.ScreenScraperClient(fake, FakePublic())
        extras = screenscraper.ScreenScraperInfo(client, ("info", "snap", "title"))
        data = self.root / "data"
        scraper.scrape(data, client, [rom], extras=extras)
        self.assertEqual([c[0] for c in fake.calls].count("jeuInfos.php"), 1)
        lookup = next(c[1] for c in fake.calls if c[0] == "jeuInfos.php")
        self.assertEqual((lookup["systemeid"], lookup["romnom"]), (1, rom.name))
        self.assertEqual(lookup["crc"], "%08X" % zlib.crc32(b"MEGA DRIVE GAME"))
        item = data / "library" / library.game_key(rom)
        # The European release: the ROM's own region comes first.
        self.assertEqual((item / "box.bmp").read_bytes(), b"PNG box-2D(eu)")
        self.assertEqual((item / "snap.bmp").read_bytes(), b"PNG ss(wor)")
        self.assertEqual((item / "title.bmp").read_bytes(), b"PNG sstitle(eu)")
        info = library.read_fields(item / "info.ini")
        self.assertEqual(info["provider"], "ScreenScraper")
        self.assertEqual(info["info_provider"], "ScreenScraper")
        self.assertEqual(info["info_title"], "Sonic the Hedgehog")
        self.assertEqual((info["publisher"], info["developer"], info["genre"]), ("SEGA", "Sonic Team", "Platform"))
        self.assertEqual((info["release"], info["rating"], info["players"]), ("1991-06-21", "PEGI 3", "2"))
        self.assertNotIn("title", info)  # the launcher's own title is never replaced
        self.assertEqual((item / "synopsis.EN.txt").read_text(), "Fast.\n")
        self.assertEqual((item / "synopsis.FR.txt").read_text(), "Rapide.\n")

    def test_a_genre_word_is_listed_once(self):
        jeu = dict(
            JEU,
            genres=[
                {
                    "noms": [{
                        "langue": "en",
                        "text": "Action"
                    }]
                }, {
                    "noms": [{
                        "langue": "en",
                        "text": "Action / Adventure"
                    }]
                }
            ]
        )
        self.assertEqual(screenscraper.information(jeu, ("eu",))[0]["genre"], "Action, Adventure")

    def test_unknown_game_falls_back_to_the_public_catalogs(self):
        rom = self.rom("Homebrew.md")
        public = FakePublic()
        client = screenscraper.ScreenScraperClient(FakeClient(), public)
        scraper.scrape(self.root / "data", client, [rom])
        item = self.root / "data/library" / library.game_key(rom)
        self.assertEqual((item / "box.bmp").read_bytes(), b"PNG public")
        self.assertEqual(public.asked, [rom.name])

    def test_a_reached_quota_stops_asking_and_the_public_catalogs_finish(self):
        roms = [self.rom("A.md"), self.rom("B.md")]
        fake, public = FakeClient(failure=430), FakePublic()
        client = screenscraper.ScreenScraperClient(fake, public)
        scraper.scrape(self.root / "data", client, roms)
        self.assertEqual([c[0] for c in fake.calls], ["jeuInfos.php"])
        self.assertEqual(public.asked, ["A.md", "B.md"])
        status = library.read_fields(self.root / "data/scraper/status.ini")
        self.assertEqual(status["state"], "done")
        self.assertIn("quota", status["message"])

    def test_a_busy_service_falls_back_per_game_and_stops_after_a_run_of_failures(self):
        roms = [self.rom("G%d.md" % i) for i in range(7)]
        fake, public = FakeClient(failure=503), FakePublic()
        client = screenscraper.ScreenScraperClient(fake, public)
        scraper.scrape(self.root / "data", client, roms)
        self.assertEqual(len(public.asked), 7)  # every game still got its public cover
        self.assertEqual([c[0] for c in fake.calls].count("jeuInfos.php"), screenscraper.FAILURE_LIMIT)
        self.assertTrue(client.stopped)

    def test_a_stopped_service_leaves_details_and_pictures_to_ask_again(self):
        # Quota reached mid-run: what ScreenScraper never answered is an error, not "this game has none".
        import game_info
        rom = self.rom("Sonic the Hedgehog (Europe).md")
        client = screenscraper.ScreenScraperClient(FakeClient({rom.name: JEU}), FakePublic())
        client.stopped = "Your daily ScreenScraper quota has been reached."
        extras = screenscraper.ScreenScraperInfo(client, ("info", "snap", "title"))
        item = self.root / "data/library" / library.game_key(rom)
        item.mkdir(parents=True)
        with patch.object(game_info.GameInfo, "supports", lambda self, system: False):
            outcome = extras.process(rom, item)
            self.assertTrue(all(value.startswith("error") for value in outcome.values()), outcome)
            status = library.read_fields(item / "info-status.ini")
            self.assertFalse({"info", "snap", "title"} & set(status), status)
            self.assertTrue(all(extras.needs(item, kind, False) for kind in ("info", "snap", "title")))

    def ds_rom(self, name, code):
        folder = self.root / "games/nds"
        folder.mkdir(parents=True, exist_ok=True)
        path = folder / name
        path.write_bytes(b"\0" * 12 + code.encode() + b"\0" * 500)
        return path

    def test_a_ds_game_screenscraper_lacks_gets_gametdb_details_read_once(self):
        import game_info
        roms = [self.ds_rom("Mario.nds", "ASME"), self.ds_rom("Other.nds", "AXXE")]
        record = {
            "titles": {
                "EN": "Super Mario 64 DS"
            },
            "developer": "Nintendo",
            "publisher": "Nintendo",
            "genre": "Platform",
            "release": "2004-11-21",
            "rating": "",
            "players": "4",
            "online": "",
            "features": "",
            "languages": "EN",
            "region": "NTSC-U",
            "synopses": {}
        }
        opened = []

        def prepare(self, roms, data_item, force=False):
            opened.append(len(roms))
            self.records = {"ASME": record}

        client = screenscraper.ScreenScraperClient(FakeClient(), FakePublic())
        extras = screenscraper.ScreenScraperInfo(client, ("info",))
        with patch.object(game_info.GameInfo, "prepare", prepare):
            scraper.scrape(self.root / "data", client, roms, extras=extras)
        self.assertEqual(opened, [2])
        info = library.read_fields(self.root / "data/library" / library.game_key(roms[0]) / "info.ini")
        self.assertEqual((info["info_provider"], info["info_title"]), ("GameTDB", "Super Mario 64 DS"))
        other = library.read_fields(self.root / "data/library" / library.game_key(roms[1]) / "info-status.ini")
        self.assertEqual(other["info"], "missing")  # neither source has it

    def test_a_cover_no_source_has_is_not_asked_again_for_a_week(self):
        class Nowhere(FakePublic):
            def artwork(self, rom, name_override=""):
                self.asked.append(Path(rom).name)
                raise scraper.NotFound("No cover in the public catalogs.")

        rom = self.rom("Homebrew.md")
        fake, public = FakeClient(), Nowhere()
        client = screenscraper.ScreenScraperClient(fake, public)
        data = self.root / "data"
        item = data / "library" / library.game_key(rom)
        scraper.scrape(data, client, [rom])
        scraper.scrape(data, client, [rom])
        self.assertEqual(public.asked, [rom.name])
        self.assertEqual(len(fake.calls), 1)
        status = library.read_fields(data / "scraper/status.ini")
        self.assertEqual((status["missing"], status["state"]), ("1", "done"))
        self.assertEqual(library.read_fields(item / "artwork-status.ini")["state"], "missing")
        # A matching title asks again at once, and so does a week later.
        library.write_fields(item / "artwork.ini", {"match_title": "Homebrew Deluxe"})
        scraper.scrape(data, client, [rom])
        self.assertEqual(len(public.asked), 2)
        later = scraper.time.time() + scraper.UNMATCHED_RETRY + 1
        with patch.object(scraper.time, "time", return_value=later):
            scraper.scrape(data, client, [rom])
        self.assertEqual(len(public.asked), 3)

    def test_an_unmatched_cover_is_asked_again_when_screenscraper_was_only_busy(self):
        class Nowhere(FakePublic):
            def artwork(self, rom, name_override=""):
                self.asked.append(Path(rom).name)
                raise scraper.NotFound("No cover in the public catalogs.")

        rom = self.rom("Homebrew.md")
        public = Nowhere()
        client = screenscraper.ScreenScraperClient(FakeClient(failure=503), public)
        scraper.scrape(self.root / "data", client, [rom])
        scraper.scrape(self.root / "data", client, [rom])
        self.assertEqual(public.asked, [rom.name, rom.name])

    def test_a_zipped_dos_game_is_matched_by_its_file_name(self):
        folder = self.games / "DOS"
        folder.mkdir()
        archive = folder / "Doom (1993).zip"
        with zipfile.ZipFile(archive, "w") as z:
            z.writestr("DOOM/DOOM.EXE", b"x")
        name, size, crc = screenscraper.game_entry(archive, "dos")
        self.assertEqual((name, crc), ("Doom (1993).zip", ""))
        self.assertEqual(size, archive.stat().st_size)
        import public_artwork
        self.assertEqual(public_artwork.rom_identity(archive), ("dos", "Doom (1993)", ""))

    def test_a_disc_index_file_is_matched_by_name_and_size_not_its_own_crc(self):
        cue = self.rom("Crash (USA).cue", b'FILE "Crash.bin" BINARY')
        self.assertEqual(screenscraper.game_entry(cue, "psx"), (cue.name, cue.stat().st_size, ""))

    def test_a_ps2_disc_is_asked_for_in_the_ps2_list_and_takes_its_title(self):
        folder = self.root / "games/ps2"
        folder.mkdir()
        rom = folder / "Grand Theft Auto - Vice City (USA) (v4.00).iso"
        rom.write_bytes(bytes(0x200))
        title = "Grand Theft Auto: Vice City"
        fake = FakeClient({rom.name: dict(JEU, noms=[{"region": "us", "text": title}])})
        _, meta = screenscraper.ScreenScraperClient(fake, FakePublic()).artwork(rom)
        self.assertEqual((fake.calls[0][1]["systemeid"], fake.calls[0][1]["romnom"]), (58, rom.name))
        self.assertEqual((meta["provider"], meta["artwork_title"]), ("ScreenScraper", title))

    def test_odd_entries_in_a_reply_do_not_break_the_details(self):
        jeu = dict(JEU, genres=["x", None], classifications=["x", {"type": "PEGI", "text": "3"}], synopsis=[7])
        fields, synopses = screenscraper.information(jeu, ("eu",))
        self.assertEqual((fields["rating"], synopses), ("PEGI 3", {}))

    def test_a_system_without_catalog_lists_is_missing_once(self):
        import game_info
        calls = []

        class Public:
            cache = None

            def catalog(self, name, url, parse):
                calls.append(name)
                raise scraper.NotFound("none")

        info = game_info.GameInfo(Public(), ("info",))
        for _ in range(3):
            with self.assertRaises(scraper.NotFound):
                info.information(self.rom("A.dsk"), "cpc", "")
        self.assertEqual(len(calls), len(set(calls)))

    def test_a_matching_title_searches_by_name(self):
        rom = self.rom("sonic1.md")
        fake = FakeClient()
        fake.request = lambda endpoint, params=None, media=False: (
            fake.calls.append((endpoint, params)) or
            ({
                "jeux": [dict(JEU)]
            } if endpoint == "jeuRecherche.php" else b"PNG " + params["media"].encode())
        )
        client = screenscraper.ScreenScraperClient(fake, FakePublic())
        raw, meta = client.artwork(rom, "Sonic the Hedgehog")
        self.assertEqual(fake.calls[0], ("jeuRecherche.php", {"systemeid": 1, "recherche": "Sonic the Hedgehog"}))
        self.assertEqual((meta["provider"], meta["artwork_match"]), ("ScreenScraper", "title"))

    def test_login_keeps_the_account_private_and_the_name_visible(self):
        data, private = self.root / "data", self.root / "private"
        environment = {"SCREENSCRAPER_DEVID": "app", "SCREENSCRAPER_DEVPASSWORD": "APP-SECRET"}
        arguments = ["scraper.py", "login", "--data", str(data), "--private-dir", str(private)]
        stdin = io.StringIO('{"ssid": "player", "sspassword": "USER-SECRET"}')
        with patch.dict(os.environ, environment), patch.object(sys, "argv", arguments), \
                patch.object(sys, "stdin", stdin), \
                patch.object(scraper.Client, "login", return_value={"id": "player"}):
            self.assertEqual(scraper.main(), 0)
        account = private / "screenscraper-account.json"
        self.assertEqual(account.stat().st_mode & 0o777, 0o600)
        self.assertEqual(json.loads(account.read_text())["sspassword"], "USER-SECRET")
        self.assertEqual(library.read_fields(data / "scraper/account.ini"), {"user": "player"})
        self.assertNotIn("USER-SECRET", (data / "scraper/status.ini").read_text())
        with patch.object(sys, "argv", ["scraper.py", "logout", "--data", str(data), "--private-dir", str(private)]):
            self.assertEqual(scraper.main(), 0)
        self.assertFalse(account.exists())
        self.assertFalse((data / "scraper/account.ini").exists())

    def test_a_refused_login_stores_nothing(self):
        data, private = self.root / "data", self.root / "private"
        environment = {"SCREENSCRAPER_DEVID": "app", "SCREENSCRAPER_DEVPASSWORD": "APP-SECRET"}
        arguments = ["scraper.py", "login", "--data", str(data), "--private-dir", str(private)]
        refused = scraper.ScraperError("Check your ScreenScraper login.")
        with patch.dict(os.environ, environment), patch.object(sys, "argv", arguments), \
                patch.object(sys, "stdin", io.StringIO('{"ssid": "player", "sspassword": "wrong"}')), \
                patch.object(scraper.Client, "login", side_effect=refused):
            self.assertEqual(scraper.main(), 1)
        self.assertFalse((private / "screenscraper-account.json").exists())
        self.assertIn("Check your ScreenScraper login.", (data / "scraper/status.ini").read_text())


PDF = b"%PDF-1.4\n" + b"scan " * 40000 + b"%%EOF\n"
MANUALS = [{"type": "manuel", "region": r, "format": "pdf"} for r in ("us", "eu", "jp")]
MANUAL_JEU = dict(JEU, medias=JEU["medias"] + MANUALS)


class ManualClient(FakeClient):
    """Downloads answer with `body`; the requests are kept with the others."""
    def __init__(self, games=None, body=PDF, failure=None):
        super().__init__(games)
        self.body, self.download_failure = body, failure

    def download(self, endpoint, params, stream, limit, cancelled=None, size=0):
        self.calls.append((endpoint, dict(params)))
        if self.download_failure: raise self.download_failure
        stream.write(self.body)
        return len(self.body)

    def asked(self):
        return [c[1]["media"] for c in self.calls if str(c[1].get("media", "")).startswith("manuel")]


class ManualTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.games = self.root / "games/md"
        self.games.mkdir(parents=True)
        self.data = self.root / "data"
        for target in ("scraper.image_to_bmp", "screenscraper.image_to_bmp"):
            patcher = patch(target, save_picture)
            patcher.start()
            self.addCleanup(patcher.stop)
        # Whatever room this computer happens to have.
        patcher = patch.object(screenscraper, "MANUAL_FREE_RESERVE", 0)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.rom = self.games / "Sonic the Hedgehog (Europe).md"
        self.rom.write_bytes(b"MEGA DRIVE GAME")
        self.item = self.data / "library" / library.game_key(self.rom)

    def run_scrape(self, fake=None, force=False, kinds=("manual",), rom=None):
        rom = rom or self.rom
        fake = fake or ManualClient({rom.name: MANUAL_JEU})
        client = screenscraper.ScreenScraperClient(fake, FakePublic())
        extras = screenscraper.ScreenScraperInfo(client, kinds)
        scraper.scrape(self.data, client, [rom], force=force, extras=extras)
        return fake

    def status(self):
        return library.read_fields(self.item / "info-status.ini").get("manual")

    def leftovers(self):
        return sorted(p.name for p in self.item.glob(".pending-*"))

    def test_the_manual_of_the_roms_region_is_saved_in_the_library_and_the_rom_folder_stays_clean(self):
        fake = self.run_scrape()
        self.assertEqual(fake.asked(), ["manuel(eu)"])
        request = next(c[1] for c in fake.calls if c[1].get("media") == "manuel(eu)")
        self.assertEqual(request, {"systemeid": 1, "jeuid": "3", "media": "manuel(eu)"})  # no picture size or format
        self.assertEqual((self.item / "manual.pdf").read_bytes(), PDF)
        self.assertEqual([p.name for p in self.games.iterdir()], [self.rom.name])
        self.assertEqual((self.status(), self.leftovers()), ("ok", []))
        self.assertEqual(
            library.read_fields(self.item / "manual.ini"), {
                "source": "ScreenScraper",
                "region": "eu",
                "size": str(len(PDF)),
                "crc": "%08X" % zlib.crc32(PDF)
            }
        )
        self.assertEqual(self.run_scrape().asked(), [])  # already there

    def test_a_deleted_download_is_fetched_again(self):
        self.run_scrape()
        (self.item / "manual.pdf").unlink()
        self.assertEqual(self.run_scrape().asked(), ["manuel(eu)"])

    def test_a_players_manual_is_never_replaced(self):
        self.item.mkdir(parents=True)
        for name in ("manual.pdf", "Manual.PDF", "manual.cbz", "manual"):
            with self.subTest(name):
                own = self.item / name
                own.mkdir() if name == "manual" else own.write_bytes(b"mine")
                for force in (False, True):
                    self.assertEqual(self.run_scrape(force=force).asked(), [])
                if name != "manual":
                    self.assertEqual(own.read_bytes(), b"mine")
                    own.unlink()
                else:
                    own.rmdir()

    def test_a_manual_beside_the_rom_stops_the_download(self):
        for name in (self.rom.stem + ".pdf", self.rom.stem + ".cbz", self.rom.stem + ".manual"):
            with self.subTest(name):
                (self.games / name).write_bytes(b"mine")
                self.assertEqual(self.run_scrape(force=True).asked(), [])
                self.assertFalse((self.item / "manual.pdf").exists())
                (self.games / name).unlink()

    def test_fetching_one_game_again_renews_only_our_own_download(self):
        self.run_scrape()
        newer = PDF.replace(b"scan", b"page")
        self.run_scrape(ManualClient({self.rom.name: MANUAL_JEU}, newer), force=True)
        self.assertEqual((self.item / "manual.pdf").read_bytes(), newer)
        own = newer.replace(b"page", b"mine")  # the same size, the player's file over ours
        (self.item / "manual.pdf").write_bytes(own)
        self.assertEqual(self.run_scrape(force=True).asked(), [])
        self.assertEqual((self.item / "manual.pdf").read_bytes(), own)

    def test_a_manual_put_there_during_the_download_wins(self):
        item = self.item

        class Racing(ManualClient):
            def download(self, *args, **kwargs):
                (item / "manual.cbz").write_bytes(b"mine")
                return super().download(*args, **kwargs)

        self.run_scrape(Racing({self.rom.name: MANUAL_JEU}))
        self.assertEqual(sorted(p.name for p in item.glob("manual*")), ["manual.cbz"])
        self.assertEqual(self.leftovers(), [])

    def test_a_game_without_a_manual_is_not_asked_again_until_forced(self):
        self.run_scrape(ManualClient({self.rom.name: JEU}))
        self.assertEqual(self.status(), "missing")
        self.assertEqual(self.run_scrape().calls, [])  # not even the game: the cover is there too
        self.assertEqual(self.run_scrape(force=True).asked(), ["manuel(eu)"])

    def test_a_failed_download_leaves_nothing_and_is_tried_again(self):
        broken = ManualClient({self.rom.name: MANUAL_JEU}, failure=scraper.ScraperError("cut short"))
        self.run_scrape(broken)
        self.assertEqual((self.status(), self.leftovers()), (None, []))
        self.assertFalse((self.item / "manual.pdf").exists())
        self.assertEqual(self.run_scrape().asked(), ["manuel(eu)"])

    def test_the_daily_quota_stops_the_run_and_saves_no_miss(self):
        failure = scraper.ScraperError("Your daily ScreenScraper quota has been reached.")
        failure.status = 430
        other = self.games / "Streets of Rage (Europe).md"
        other.write_bytes(b"OTHER")
        fake = ManualClient({self.rom.name: MANUAL_JEU, other.name: MANUAL_JEU}, failure=failure)
        client = screenscraper.ScreenScraperClient(fake, FakePublic())
        scraper.scrape(
            self.data, client, [self.rom, other], extras=screenscraper.ScreenScraperInfo(client, ("manual",))
        )
        self.assertEqual(len(fake.asked()), 1)
        self.assertTrue(client.stopped)
        for rom in (self.rom, other):
            status = library.read_fields(self.data / "library" / library.game_key(rom) / "info-status.ini")
            self.assertNotIn("manual", status)

    def test_an_oversized_manual_is_not_requested(self):
        big = dict(JEU, medias=[dict(MANUALS[0], size=str(screenscraper.MANUAL_LIMIT + 1))])
        self.assertEqual(self.run_scrape(ManualClient({self.rom.name: big})).asked(), [])
        self.assertEqual(self.status(), "missing")

    def test_a_ds_game_gets_its_manual(self):
        (self.root / "games/nds").mkdir()
        rom = self.root / "games/nds/Game (Europe).nds"
        rom.write_bytes(bytes(0x200))
        fake = self.run_scrape(ManualClient({rom.name: MANUAL_JEU}), rom=rom)
        self.assertEqual(fake.asked(), ["manuel(eu)"])
        self.assertEqual(fake.calls[-1][1]["systemeid"], 15)
        self.assertEqual((self.data / "library" / library.game_key(rom) / "manual.pdf").read_bytes(), PDF)

    def test_a_nearly_full_card_gets_no_manual_and_no_miss(self):
        with patch.object(screenscraper, "MANUAL_FREE_RESERVE", 1024**6):
            self.assertEqual(self.run_scrape().asked(), [])
        self.assertIsNone(self.status())
        self.assertEqual(self.run_scrape().asked(), ["manuel(eu)"])

    def test_screenscraper_runs_fetch_manuals_without_being_asked(self):
        runs = []
        arguments = [
            "scraper.py", "scrape", "--data",
            str(self.data), "--private-dir",
            str(self.root / "private"), "--rom",
            str(self.rom)
        ]
        environment = {"SCREENSCRAPER_DEVID": "app", "SCREENSCRAPER_DEVPASSWORD": "secret"}
        self.data.joinpath("scraper").mkdir(parents=True)
        (self.root / "private").mkdir()
        (self.root / "private/screenscraper-account.json").write_text('{"ssid": "a", "sspassword": "b"}')
        client = screenscraper.ScreenScraperClient(FakeClient(), FakePublic())
        with patch.dict(os.environ, environment), patch.object(screenscraper, "open_client", return_value=client), \
                patch.object(scraper, "scrape", lambda data, client, roms, force, extras: runs.append(extras)):
            for provider, extra in (
                ("screenscraper", []), ("screenscraper", ["--extras",
                                                          "info,title"]), ("auto", []), ("auto", ["--extras", "info"])
            ):
                with patch.object(sys, "argv", arguments + ["--provider", provider] + extra):
                    self.assertEqual(scraper.main(), 0)
        self.assertEqual(
            [extras and extras.kinds for extras in runs], [("manual",), ("info", "title", "manual"), None, ("info",)]
        )

    def test_systems_without_a_reader_get_no_manual_and_no_miss(self):
        for folder, name in (("gw", "Fire.mgw"), ("3ds", "Game.3ds")):
            with self.subTest(folder):
                (self.root / "games" / folder).mkdir()
                rom = self.root / "games" / folder / name
                rom.write_bytes(bytes(0x200))
                fake = self.run_scrape(ManualClient({name: MANUAL_JEU}), rom=rom)
                self.assertEqual(fake.asked(), [])
                item = self.data / "library" / library.game_key(rom)
                self.assertNotIn("manual", library.read_fields(item / "info-status.ini"))

    def test_the_public_catalogs_have_no_manuals(self):
        import game_info
        extras = game_info.GameInfo(FakePublic(), ("manual",))
        self.assertEqual(extras.process(self.rom, self.item), {"manual": "cached"})
        self.assertIsNone(self.status())

    def test_manuals_are_only_fetched_when_asked_for(self):
        self.assertEqual(self.run_scrape(kinds=()).asked(), [])
        import game_info
        self.assertEqual(game_info.parse_kinds("manual,info"), ("info", "manual"))


class Reply(io.BytesIO):
    def __init__(self, body, headers=None, url=scraper.API + "mediaJeu.php"):
        super().__init__(body)
        self.headers, self.url = headers or {}, url

    def geturl(self):
        return self.url


class DownloadTests(unittest.TestCase):
    def download(self, body, headers=None, limit=64 * 1024**2, cancelled=None, size=0):
        client = scraper.Client({}, opener=lambda request, timeout: Reply(body, headers))
        client.interval = 0
        stream = io.BytesIO()
        return client.download("mediaJeu.php", {}, stream, limit, cancelled, size), stream.getvalue()

    def test_a_manual_larger_than_the_reply_limit_arrives_whole(self):
        body = b"%PDF-1.4\n" + bytes(scraper.RESPONSE_LIMIT + 100)
        self.assertEqual(self.download(body, {"Content-Length": str(len(body))}), (len(body), body))

    def test_what_is_not_a_whole_small_enough_pdf_is_refused(self):
        body = b"%PDF-1.4\n" + bytes(200000)
        for reply, options, error in (
            (b"NOMEDIA", {}, scraper.NotFound),
            (b"<html>busy</html>", {}, scraper.ScraperError),
            (body, {
                "headers": {
                    "Content-Length": str(len(body) + 1)
                }
            }, scraper.ScraperError),
            (body, {
                "size": len(body) + 1
            }, scraper.ScraperError),
            (body, {
                "headers": {
                    "Content-Length": str(len(body))
                },
                "limit": 1000
            }, scraper.NotFound),
            (body, {
                "limit": 100000
            }, scraper.NotFound),  # no length announced
        ):
            with self.subTest(reply[:10], **{k: str(v) for k, v in options.items()}):
                with self.assertRaises(error) as raised:
                    self.download(reply, **options)
                self.assertIs(type(raised.exception), error)

    def test_stopping_ends_a_download_between_pieces(self):
        with self.assertRaises(KeyboardInterrupt):
            self.download(b"%PDF-1.4\n" + bytes(300000), cancelled=lambda: True)

    def test_a_full_card_is_not_reported_as_a_network_failure(self):
        class Full(io.BytesIO):
            def write(self, data):
                raise OSError(errno.ENOSPC, "full")

        client = scraper.Client({}, opener=lambda request, timeout: Reply(b"%PDF-1.4\n" + bytes(10)))
        with self.assertRaises(OSError) as raised:
            client.download("mediaJeu.php", {}, Full(), 1000)
        self.assertEqual(raised.exception.errno, errno.ENOSPC)

    def test_lookups_keep_the_small_reply_limit(self):
        client = scraper.Client({}, opener=lambda request, timeout: Reply(bytes(scraper.RESPONSE_LIMIT + 1)))
        with self.assertRaisesRegex(scraper.ScraperError, "size limit"):
            client.request("jeuInfos.php")


if __name__ == "__main__":
    unittest.main()
