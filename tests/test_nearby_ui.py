"""Nearby in the preview launcher, beside a second helper ("Kari") on loopback: the two are already friends, Kari
plays a game, and the launcher's report shows her nearby, doing that; Kari's wave reaches the launcher, and the
launcher's helper hears it."""
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = Path(os.environ.get("RGDS_TEST_LAUNCHER", ROOT / "build/host/rgds-launcher"))
sys.path.insert(0, str(ROOT / "runtime"))
sys.path.insert(0, str(ROOT / "tests"))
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
        (self.data / "nearby/friends.tsv").write_text(
            "%s\t%s\t9\t2026-11-29\tKari\n" % (kari.hex(), kari_presence.hex())
        )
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


if __name__ == "__main__":
    unittest.main()
