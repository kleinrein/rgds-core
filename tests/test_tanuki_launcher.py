import subprocess
import tempfile
import unittest
from pathlib import Path


class TanukiLauncherTest(unittest.TestCase):
    def test_donkey_kong_driver_thread(self):
        source = Path(__file__).resolve().parents[1] / "tools/tanuki3ds/run.sh"
        game = "Donkey Kong Country Returns 3D (Europe).cci"
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            launcher = folder / "run.sh"
            launcher.write_text(source.read_text().replace("/proc/device-tree/model", "./model"))
            engine = folder / "ctremu"
            engine.write_text('#!/bin/sh\necho "${mesa_glthread-unset}"\n')
            engine.chmod(0o755)

            def setting(name=game, model="Anbernic RG DS", scale="2", **extra):
                (folder / "model").write_bytes(model.encode() + b"\0")
                return subprocess.check_output(
                    ["sh", str(launcher), name], cwd=folder, text=True,
                    env={"PATH": "/usr/bin:/bin", "RGDS_3DS_SCALE": scale, **extra},
                ).strip()

            self.assertEqual(setting(), "unset")
            self.assertEqual(setting(model="Anbernic RG DS Plus"), "true")
            self.assertEqual(setting(scale="1"), "true")
            self.assertEqual(setting(name=f"{game}/other.3ds"), "true")
            self.assertEqual(setting(RGDS_KEEP_RIGHT_EYE="1"), "true")
            self.assertEqual(setting(MESA_STOCK="1"), "true")
            self.assertEqual(setting(mesa_glthread="true"), "true")
