"""Nearby in the preview launcher, beside a second helper ("Kari") on loopback: the two are already friends, Kari
plays a game, and the launcher's report shows her nearby, doing that; Kari's wave reaches the launcher, and the
launcher's helper hears it. Befriending both ways: picked by Kari (the request card), and picking her from the
Control Center's Nearby sheet."""
import datetime
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(os.environ.get("RGDS_TEST_LAUNCHER", ROOT / "build/host/rgds-launcher"))
sys.path.insert(0, str(ROOT / "runtime"))
sys.path.insert(0, str(ROOT / "tests"))
import ctr_fixture
import nearby_crypto as crypto
from test_nearby import Helper, free_port


def identity(folder):
    folder.mkdir(parents=True, exist_ok=True)
    raw = os.urandom(64)
    (folder / "key").write_bytes(raw)
    os.chmod(folder / "key", 0o600)
    return crypto.sign_public(raw[:32]), raw[32:]


@unittest.skipUnless(BINARY.exists() and crypto.available(), "Build host launcher first; needs OpenSSL 3")
class NearbyUITests(unittest.TestCase):
    def setUp(self):
        self.root = Path(tempfile.mkdtemp(prefix="rgnb"))
        self.addCleanup(shutil.rmtree, self.root, True)
        self.data = self.root / "data"
        self.state = self.root / "state.txt"
        self.state.write_text('1 0 0 ""\n')
        (self.root / "roms").mkdir()
        mine, my_presence = identity(self.data / "nearby")
        kari, kari_presence = identity(self.root / "kari")
        (self.data /
         "nearby/friends.tsv").write_text("%s\t%s\t9\t2026-11-29\tKari\n" % (kari.hex(), kari_presence.hex()))
        (self.root / "kari/friends.tsv").write_text("%s\t%s\t3\t2026-11-29\tOla\n" % (mine.hex(), my_presence.hex()))
        self.mine, self.kari = mine, kari

    def test_a_friend_playing_shows_up_and_her_wave_arrives(self):
        port, kari_port = free_port(), free_port()
        kari = Helper(str(self.root / "kari"), kari_port, port)
        self.addCleanup(kari.close)
        kari.wait_for("READY")
        kari.command("ME\t9\t1\tKari")
        kari.command("STATUS\tgame\tgba\tGolden Sun")
        (self.root / "input.txt").write_text("100 key down\n")
        launcher = subprocess.Popen(
            [
                str(BINARY), "--preview", "--data",
                str(self.data), "--preferences",
                str(self.root / "preferences.ini"), "--state",
                str(self.state), "--input-script",
                str(self.root / "input.txt"), "--cache-report",
                str(self.root / "report.json"), "--rom-dir",
                str(self.root / "roms"), "--seconds", "9"
            ],
            cwd=ROOT,
            env=dict(
                os.environ,
                SDL_VIDEODRIVER="dummy",
                SDL_AUDIODRIVER="dummy",
                RGDS_NEARBY_ARGS="--port %d --pictochat-port 0 --bind 127.0.0.1 --targets 127.0.0.1:%d" %
                (port, kari_port)
            ),
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True
        )
        # The launcher's helper finds Kari: Kari hears it too, and waves.
        here = kari.wait_for("HERE\t" + self.mine.hex(), 20)
        self.assertIn("\thome\t", here)
        kari.command("WAVE\t" + self.mine.hex())
        output, _ = launcher.communicate(timeout=80)
        self.assertEqual(launcher.returncode, 0, output)
        report = json.loads((self.root / "report.json").read_text())["nearby"]
        self.assertEqual(report["running"], 1, report)
        self.assertEqual(report["visibility"], 1, report)  # on, for friends, by default
        self.assertEqual((report["here"], report["friends"], report["doing"]), (1, 1, "game"), report)

    def launch(self, port, kari_port, script, seconds, extra=()):
        (self.root / "input.txt").write_text(script)
        return subprocess.Popen(
            [
                str(BINARY), "--preview", "--home", "--data",
                str(self.data), "--preferences",
                str(self.root / "preferences.ini"), "--state",
                str(self.state), "--input-script",
                str(self.root / "input.txt"), "--cache-report",
                str(self.root / "report.json"), "--rom-dir",
                str(self.root / "roms"), "--seconds",
                str(seconds), *extra
            ],
            cwd=ROOT,
            env=dict(
                os.environ,
                SDL_VIDEODRIVER="dummy",
                SDL_AUDIODRIVER="dummy",
                RGDS_NEARBY_ARGS="--port %d --pictochat-port 0 --bind 127.0.0.1 --targets 127.0.0.1:%d" %
                (port, kari_port)
            ),
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True
        )

    def strangers(self):
        (self.data / "nearby/friends.tsv").unlink()
        (self.root / "kari/friends.tsv").unlink()
        port, kari_port = free_port(), free_port()
        kari = Helper(str(self.root / "kari"), kari_port, port)
        self.addCleanup(kari.close)
        kari.wait_for("READY")
        kari.command("ME\t9\t1\tKari")
        return kari, port, kari_port

    def finish(self, launcher):
        output, _ = launcher.communicate(timeout=80)
        self.assertEqual(launcher.returncode, 0, output)
        report = json.loads((self.root / "report.json").read_text())["nearby"]
        saved = (self.data / "nearby/friends.tsv").read_text().split("\t")
        self.assertEqual((saved[0], saved[4].strip()), (self.kari.hex(), "Kari"), report)
        self.assertEqual(report["friends"], 1, report)
        return report

    def kid_request(self, permission):
        from test_profile_lock import stored_pin
        kari, port, kari_port = self.strangers()
        folder = self.data / "profiles/p1"
        folder.mkdir(parents=True)
        (self.data / "nearby").rename(folder / "nearby")
        (folder.parent / "active").write_text("p1\n")
        (folder.parent / "index.ini").write_text("schema=1\nowner_pin=" + stored_pin("1234") + "\n")
        (folder / "profile.ini").write_text("schema=1\nname=Ola\nrestricted=1\nwireless=1\n" + permission)
        launcher = self.launch(port, kari_port, "6500 key Return\n", 10)
        kari.command("LOOK")
        kari.wait_for("FOUND\t" + self.mine.hex(), 12)
        kari.command("YES\t" + self.mine.hex())
        output, _ = launcher.communicate(timeout=30)
        self.assertEqual(launcher.returncode, 0, output)
        return json.loads((self.root / "report.json").read_text())

    def test_child_needs_owner_pin_to_accept_by_default(self):
        report = self.kid_request("")
        self.assertEqual((report["page"], report["nearby"]["friends"]), (54, 0))

    def test_child_can_accept_without_unlocking_settings(self):
        report = self.kid_request("add_friends_without_pin=1\n")
        self.assertEqual(report["nearby"]["friends"], 1, report["nearby"])
        self.assertFalse(report["settings_unlocked"])

    def test_kari_picks_us_and_one_press_on_the_request_card_makes_friends(self):
        """Kari looks and picks this handheld, which was only on Home: its Nearby sheet comes down by itself with
        "Kari wants to be friends", Befriend in focus. One A."""
        kari, port, kari_port = self.strangers()
        launcher = self.launch(port, kari_port, "6500 key Return\n", 10)
        kari.command("LOOK")
        row = kari.wait_for("FOUND\t" + self.mine.hex(), 12).split("\t")
        self.assertEqual(row[4], "-")
        kari.command("YES\t" + self.mine.hex())
        made = kari.wait_for("FRIEND\t" + self.mine.hex(), 12)
        self.assertTrue(made)
        report = self.finish(launcher)
        self.assertEqual(report["sheet"], 1, report)  # the sheet stays: Kari is in it, now as a friend

    def test_we_pick_kari_from_the_nearby_sheet(self):
        """The Nearby tile opens the sheet, which looks; Kari (only on her Home) answers and is listed; Down, A asks
        her; her yes makes us friends."""
        kari, port, kari_port = self.strangers()
        # n opens the shade; the Nearby tile is the third in the second row of toggles.
        launcher = self.launch(port, kari_port, "300 key n\n800 click 270 200\n4000 key Down\n4300 key Return\n", 10)
        asked = kari.wait_for("ASKED\t" + self.mine.hex(), 15).split("\t")
        self.assertEqual(len(asked[3]), 4)
        kari.command("YES\t" + self.mine.hex())
        kari.wait_for("FRIEND\t" + self.mine.hex(), 12)
        report = self.finish(launcher)
        self.assertEqual((report["sheet"], report["looking"]), (1, 1), report)

    def test_join_starts_the_same_game_with_local_wireless_on(self):
        """Kari plays Mario Kart DS with local wireless on and waits for a partner. Our copy has another file name;
        Join on her row in the Nearby sheet finds it by its header and starts it in a session, for this launch only."""
        kari, port, kari_port = self.friend_with_mario_kart()
        kari.command("STATUS\tgame\tnds\tMario Kart DS\tAMCE-1A2B\t1")
        # n opens the shade, the Nearby tile opens the sheet; Kari is its first row, with Join.
        launcher = self.launch(port, kari_port, "300 key n\n800 click 270 200\n4500 key Down\n4800 key Return\n", 9)
        self.started_together(launcher, linked=False)

    def friend_with_mario_kart(self):
        """Friends already (setUp), and Mario Kart DS in our library under another file name."""
        header = bytearray(0x200)
        header[0:12] = b"MARIOKARTDS\0"
        header[0x0C:0x10] = b"AMCE"
        header[0x15E:0x160] = (0x1A2B).to_bytes(2, "little")
        (self.root / "roms/Mario Kart DS (USA).nds").write_bytes(bytes(header))
        port, kari_port = free_port(), free_port()
        kari = Helper(str(self.root / "kari"), kari_port, port)
        self.addCleanup(kari.close)
        kari.wait_for("READY")
        kari.command("ME\t9\t1\tKari")
        return kari, port, kari_port

    def started_together(self, launcher, linked=True, first_game="Mario Kart DS (USA)"):
        output, _ = launcher.communicate(timeout=80)
        self.assertEqual(launcher.returncode, 0, output)
        report = json.loads((self.root / "report.json").read_text())
        self.assertEqual((report["status"], report["first_game"]), ("PREVIEW: DSCore SELECTED", first_game))
        ticket = (self.data / "session/play-together.ini").read_text()
        self.assertIn("Mario Kart DS (USA).nds", ticket)  # this launch only: no lasting setting
        self.assertEqual("\nfriend=" in ticket, linked, ticket)  # an invite has a direct link, a Join does not
        if linked:
            card = (self.data / "nearby/stamps.tsv").read_text().split("\t")
            self.assertEqual((card[0], card[3].strip()), (self.kari.hex(), "AMCE-1A2B"))
        self.assertFalse([p for p in self.data.rglob("ds-input.ini") if "wireless=1" in p.read_text()])

    def test_kari_asks_us_to_play_and_one_press_starts_it(self):
        kari, port, kari_port = self.friend_with_mario_kart()
        launcher = self.launch(port, kari_port, "6000 key Return\n", 9)
        kari.wait_for("HERE\t" + self.mine.hex(), 20)
        kari.command("PLAY\t%s\tinvite\tAMCE-1A2B\tMario Kart DS" % self.mine.hex())
        self.assertEqual(kari.wait_for("PLAY\t", 12), "PLAY\t%s\tyes\tAMCE-1A2B\tMario Kart DS" % self.mine.hex())
        self.started_together(launcher)

    def test_3ds_invite_uses_local_cartridge_and_friend_for_one_launch(self):
        kari, port, kari_port = self.friend_with_mario_kart()
        (self.root / "ui.ini").write_text("schema=1\nshow_systems=1\n")
        folder = self.root / "3ds"
        folder.mkdir()
        header = bytearray(512)
        header[256:260] = b"NCSD"
        header[264:272] = (0x0004000000030700).to_bytes(8, "little")
        rom = folder / "Different name.cci"
        rom.write_bytes(header)
        launcher = self.launch(port, kari_port, "6000 key Return\n", 9, ["--system-dir", f"3ds={folder}"])
        kari.wait_for("HERE\t" + self.mine.hex(), 20)
        kari.command(f"PLAY\t{self.mine.hex()}\tinvite\tCTR00030700\tMario Kart 7")
        answer = kari.wait_for("PLAY\t", 12)
        output, _ = launcher.communicate(timeout=80)
        self.assertEqual(launcher.returncode, 0, output)
        self.assertEqual(answer, f"PLAY\t{self.mine.hex()}\tyes\tCTR00030700\tMario Kart 7")
        ticket = (self.data / "session/play-together.ini").read_text().splitlines()
        self.assertIn(f"rom={rom.resolve()}", ticket)
        self.assertIn(f"friend={self.kari.hex()}", ticket)

    def test_3ds_play_picker_invites_only_supported_game(self):
        kari, port, kari_port = self.friend_with_mario_kart()
        (self.root / "roms/Mario Kart DS (USA).nds").unlink()
        (self.root / "ui.ini").write_text("schema=1\nshow_systems=1\n")
        folder = self.root / "3ds"
        folder.mkdir()
        for name, low in [("A different game", 0x54000), ("NSMB2", 0x7af00)]:
            header = bytearray(512)
            header[256:260] = b"NCSD"
            header[264:272] = (0x4000000000000 | low).to_bytes(8, "little")
            (folder / f"{name}.cci").write_bytes(header)
        script = "300 key n\n800 click 270 200\n4500 key Down\n4800 key Return\n5600 key Return\n"
        launcher = self.launch(port, kari_port, script, 10, ["--system-dir", f"3ds={folder}"])
        invite = kari.wait_for("PLAY\t", 15)
        self.assertEqual(invite, f"PLAY\t{self.mine.hex()}\tinvite\tCTR0007AF00\tNSMB2")
        kari.command(f"PLAY\t{self.mine.hex()}\tyes\tCTR0007AF00\tNSMB2")
        output, _ = launcher.communicate(timeout=80)
        self.assertEqual(launcher.returncode, 0, output)
        ticket = (self.data / "session/play-together.ini").read_text().splitlines()
        self.assertIn(f"rom={(folder / 'NSMB2.cci').resolve()}", ticket)
        self.assertIn(f"friend={self.kari.hex()}", ticket)

    def three_ds_library(self, features, **games):
        """3DS games beside an engine that says it can do `features`. games: name=title id."""
        (self.root / "roms/Mario Kart DS (USA).nds").unlink()
        (self.root / "ui.ini").write_text("schema=1\nshow_systems=1\n")
        engine = self.root / "engine"
        engine.mkdir()
        (engine / "run.sh").touch()
        (engine / "features").write_text("".join(f"{name} 1\n" for name in features))
        folder = self.root / "3ds"
        folder.mkdir()
        for name, title in games.items():
            (folder / f"{name}.cci").write_bytes(ctr_fixture.cartridge(title, services=("nwm::UDS",)))
        setting = patch.dict(
            os.environ, RGDS_3DS_ENGINE=str(engine), RGDS_3DS_CONTENT_ROOT=str(self.root / "no-device-games")
        )
        setting.start()
        self.addCleanup(setting.stop)
        return folder

    def first_invite(self, *presses, **library):
        kari, port, kari_port = self.friend_with_mario_kart()
        folder = self.three_ds_library(**library)
        script = "300 key n\n800 click 270 200\n4500 key Down\n4800 key Return\n"
        script += "".join(f"{5600 + 200 * n} key {key}\n" for n, key in enumerate((*presses, "Return")))
        launcher = self.launch(port, kari_port, script, 9, ["--system-dir", f"3ds={folder}"])
        try:
            return kari.wait_for("PLAY\t", 15).split("\t")[2:]
        finally:
            launcher.communicate(timeout=80)

    def test_3ds_games_nobody_has_tried_come_last(self):
        games = dict(Animals=0x0004000000054000, Karts=ctr_fixture.MK7)
        anything = ("content", "wireless-any")
        self.assertEqual(self.first_invite(features=anything, **games), ["invite", "CTR00030700", "Karts"])

    def test_3ds_games_nobody_has_tried_can_be_chosen(self):
        games = dict(Animals=0x0004000000054000, Karts=ctr_fixture.MK7)
        anything = ("content", "wireless-any")
        self.assertEqual(self.first_invite("Down", features=anything, **games), ["invite", "CTR00054000", "Animals"])

    def test_a_3ds_game_played_together_before_is_no_longer_last(self):
        (self.data / "nearby/played.tsv").write_text("CTR00054000\t1797900000\n")
        games = dict(Animals=0x0004000000054000, Karts=ctr_fixture.MK7)
        anything = ("content", "wireless-any")
        self.assertEqual(self.first_invite(features=anything, **games), ["invite", "CTR00054000", "Animals"])

    def test_3ds_games_nobody_has_tried_need_an_engine_that_allows_them(self):
        games = dict(Animals=0x0004000000054000, Karts=ctr_fixture.MK7)
        # Down stays on the only game there is
        self.assertEqual(self.first_invite("Down", features=("content",), **games), ["invite", "CTR00030700", "Karts"])

    def test_3ds_update_is_part_of_the_game_two_players_share(self):
        """With an update on, our game is another version than Kari's: her invite is answered missing. Ours names it."""
        kari, port, kari_port = self.friend_with_mario_kart()
        folder = self.three_ds_library(("content",), Karts=ctr_fixture.MK7)
        (folder / "updates").mkdir()
        (folder / "updates/update.cia").write_bytes(ctr_fixture.cia(ctr_fixture.update_of(ctr_fixture.MK7), 1040))
        script = "8000 key n\n8500 click 270 200\n10500 key Down\n10800 key Return\n11600 key Return\n"
        launcher = self.launch(port, kari_port, script, 15, ["--system-dir", f"3ds={folder}"])
        kari.wait_for("HERE\t" + self.mine.hex(), 20)
        kari.command(f"PLAY\t{self.mine.hex()}\tinvite\tCTR00030700\tMario Kart 7")
        self.assertEqual(kari.wait_for("PLAY\t", 12), f"PLAY\t{self.mine.hex()}\tmissing\tCTR00030700\tCTR00030700")
        self.assertEqual(kari.wait_for("PLAY\t", 15), f"PLAY\t{self.mine.hex()}\tinvite\tCTR00030700-0410\tKarts")
        # her handheld has the game with another update, and says so
        kari.command(f"PLAY\t{self.mine.hex()}\tmissing\tCTR00030700-0410\tCTR00030700")
        output, _ = launcher.communicate(timeout=80)
        self.assertEqual(launcher.returncode, 0, output)
        said = [note["text"] for note in json.loads((self.root / "report.json").read_text())["toasts"]]
        self.assertIn("Kari has another version of the game. Both need the same update.", said)

    def test_a_game_we_do_not_have_is_answered_missing(self):
        kari, port, kari_port = self.friend_with_mario_kart()
        launcher = self.launch(port, kari_port, "", 7)
        kari.wait_for("HERE\t" + self.mine.hex(), 20)
        kari.command("PLAY\t%s\tinvite\tASME-0001\tSuper Mario 64 DS" % self.mine.hex())
        self.assertEqual(
            kari.wait_for("PLAY\t", 12), "PLAY\t%s\tmissing\tASME-0001\tSuper Mario 64 DS" % self.mine.hex()
        )
        launcher.communicate(timeout=80)

    def direct_pair(self, invite="", accept="", seconds=10):
        other = self.root / "other"
        other.mkdir()
        (other / "roms").mkdir()
        (other / "state.txt").write_text(self.state.read_text())
        (other / "data").mkdir()
        shutil.copytree(self.root / "kari", other / "data/nearby")
        start = "300 key n\n800 click 270 200\n1500 key y\n"
        left = self.root
        with patch.dict(os.environ, RGDS_DIRECT_AIR=str(left / "air")):
            a = self.launch(free_port(), free_port(), start + "3000 key Return\n" + invite, seconds)
            self.root, self.data, self.state = other, other / "data", other / "state.txt"
            b = self.launch(free_port(), free_port(), start + "4300 key Return\n" + accept, seconds)
        self.root, self.data, self.state = left, left / "data", left / "state.txt"
        for process, folder in ((a, left), (b, other)):
            out, _ = process.communicate(timeout=45)
            self.assertEqual(process.returncode, 0, out)
            yield folder, json.loads((folder / "report.json").read_text())

    def test_direct_bluetooth_two_friends_without_a_shared_lan(self):
        for _, report in self.direct_pair():
            self.assertEqual(report["nearby"]["here"], 1, report["nearby"])

    def test_befriend_then_open_chat_without_a_second_invite(self):
        (self.data / "nearby/friends.tsv").unlink()
        (self.root / "kari/friends.tsv").unlink()
        pair = self.direct_pair("7800 key Down\n8050 key Return\n12000 key y\n", "9700 key Return\n12500 key y\n", 15)
        for folder, report in pair:
            friend = self.kari if folder == self.root else self.mine
            self.assertTrue((folder / "data/nearby/friends.tsv").read_text().startswith(friend.hex()))
            self.assertEqual(report["nearby"]["friends"], 1)
            self.assertEqual(report["chat_open"], 1)

    def test_stamp_on_arrival_and_open_album_with_x(self):
        kari, port, kari_port = self.friend_with_mario_kart()
        launcher = self.launch(port, kari_port, "300 key n\n800 click 270 200\n4000 key x\n", 6)
        kari.wait_for("HERE\t" + self.mine.hex(), 12)
        report = self.finish(launcher)
        self.assertEqual((report["album"], report["cards"], report["looking"]), (1, 1, 0), report)
        stamps = (self.data / "nearby/stamps.tsv").read_text()
        self.assertEqual(stamps, f"{self.kari.hex()}\t{datetime.date.today()}\t1\t\n")

    def test_pocket_confirmation_alone_never_starts_a_walk(self):
        air = self.root / "air"
        with patch.dict(os.environ, RGDS_PREVIEW_BLUETOOTH="1", RGDS_POCKET_AIR=str(air)):
            launcher = self.launch(
                free_port(), free_port(), "300 key n\n800 click 270 200\n1700 key x\n2100 key y\n", 4
            )
        report = self.finish(launcher)
        self.assertEqual((report["album"], report["pocket"], report["met"]), (1, 0, 0))
        self.assertFalse(air.exists())

    def test_bluetooth_walk_without_wifi_then_stop_and_reopen(self):
        air = self.root / "air"
        kari = subprocess.Popen(
            [
                sys.executable, "-B",
                str(ROOT / "runtime/pocket.py"), "--folder",
                str(self.root / "kari"), "--run",
                str(self.root / "kari-run"), "--preview-air",
                str(air)
            ],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True
        )
        open_album = "300 key n\n800 click 270 200\n1700 key x\n"
        try:
            with patch.dict(os.environ, RGDS_PREVIEW_BLUETOOTH="1", RGDS_POCKET_AIR=str(air)):
                launcher = self.launch(
                    free_port(), free_port(), open_album + "2100 click 354 126\n2600 key Return\n12600 key y\n", 14
                )
            report = self.finish(launcher)
        finally:
            said, _ = kari.communicate("QUIT\n", timeout=5)
        self.assertIn("MET\t" + self.mine.hex(), said.splitlines())
        self.assertEqual((report["here"], report["pocket"], report["met"], report["cards"]), (0, 0, 1, 1), report)
        self.assertEqual(list(air.glob("*.adv")), [])
        stamps = self.data / "nearby/stamps.tsv"
        self.assertEqual(stamps.read_text(), f"{self.kari.hex()}\t{datetime.date.today()}\t1\t\n")
        with patch.dict(os.environ, RGDS_PREVIEW_BLUETOOTH="1", RGDS_POCKET_AIR=str(air)):
            report = self.finish(self.launch(free_port(), free_port(), open_album, 3))
        self.assertEqual((report["pocket"], report["met"], report["cards"]), (0, 0, 1))

    def test_nearby_off_keeps_existing_card_private_and_unmodified(self):
        (self.data / "nearby/settings.ini").write_text("visibility=0\n")
        stamps = self.data / "nearby/stamps.tsv"
        previous = f"{self.kari.hex()}\t2025-01-01\t2\tAMCE-1A2B\n"
        stamps.write_text(previous)
        kari, port, kari_port = self.friend_with_mario_kart()
        launcher = self.launch(port, kari_port, "300 key n\n800 click 270 200\n1600 key x\n", 3)
        report = self.finish(launcher)
        self.assertEqual((report["running"], report["visibility"], report["album"]), (0, 0, 0), report)
        self.assertEqual(stamps.read_text(), previous)

    def test_looking_for_new_friends_does_not_create_stamp_cards(self):
        kari, port, kari_port = self.strangers()
        launcher = self.launch(port, kari_port, "300 key n\n800 click 270 200\n3500 key x\n", 6)
        kari.command("LOOK")
        kari.wait_for("FOUND\t" + self.mine.hex(), 12)
        output, _ = launcher.communicate(timeout=80)
        self.assertEqual(launcher.returncode, 0, output)
        report = json.loads((self.root / "report.json").read_text())["nearby"]
        self.assertEqual((report["friends"], report["album"], report["cards"]), (0, 0, 0), report)
        self.assertFalse((self.data / "nearby/stamps.tsv").exists())

    def test_rematch_from_stamp_card_invites_only_the_chosen_game(self):
        kari, port, kari_port = self.friend_with_mario_kart()
        header = bytearray(0x200)
        header[0x0c:0x10] = b"ASME"
        (self.root / "roms/A different game.nds").write_bytes(header)
        stamps = self.data / "nearby/stamps.tsv"
        yesterday = datetime.date.today() - datetime.timedelta(days=1)
        stamps.write_text(f"{self.kari.hex()}\t{yesterday}\t3\tAMCE-1A2B\n")
        launcher = self.launch(
            port, kari_port, "300 key n\n800 click 270 200\n4000 click 420 126\n4600 key Return\n5400 key Return\n", 8
        )
        self.assertEqual(kari.wait_for("PLAY\t", 15), f"PLAY\t{self.mine.hex()}\tinvite\tAMCE-1A2B\tMario Kart DS")
        kari.command(f"PLAY\t{self.mine.hex()}\tyes\tAMCE-1A2B\tMario Kart DS")
        self.started_together(launcher, first_game="A different game")
        self.assertEqual(stamps.read_text(), f"{self.kari.hex()}\t{datetime.date.today()}\t4\tAMCE-1A2B\n")

    def test_we_ask_kari_from_her_row_and_her_yes_starts_it(self):
        kari, port, kari_port = self.friend_with_mario_kart()
        # The Nearby tile; Down to Kari's row, A on Play, A on the one game in the list.
        launcher = self.launch(
            port, kari_port, "300 key n\n800 click 270 200\n4500 key Down\n4800 key Return\n5600 key Return\n", 10
        )
        invite = kari.wait_for("PLAY\t", 15)
        self.assertEqual(invite, "PLAY\t%s\tinvite\tAMCE-1A2B\tMario Kart DS" % self.mine.hex())
        kari.command("PLAY\t%s\tyes\tAMCE-1A2B\tMario Kart DS" % self.mine.hex())
        self.started_together(launcher)


if __name__ == "__main__":
    unittest.main()
