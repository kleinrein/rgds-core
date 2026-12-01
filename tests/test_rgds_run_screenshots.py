"""`rgds-run screenshots` (src/runtime/helpers_screenshots.hpp, png.hpp) against runtime/screenshots.py.

Each case builds the same fixture twice at the same path, runs the Python script on one and rgds-run on the other, and
compares what is left: every file's bytes (PNG and BMP included: the same zlib at the same level writes the same
bytes), stdout, stderr and the exit code. A picture's name holds the second it was saved, so names and file contents
are compared with that stamp masked. Decoded PNG pixels are compared too, with the Python decoder.
"""
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "runtime"))
import screenshots  # noqa: E402
from library import game_key  # noqa: E402

DRIVER = r'''
#include "helpers.hpp"
int main(int argc, char** argv) {
    auto result = rgds::run::helpers::main(argc, argv);
    if (!result) { std::cerr << "not a helper" << std::endl; return 2; }
    return *result;
}
'''
STAMP = re.compile(rb"\d{8}-\d{6}(-\d+)?")
STAMP_TEXT = re.compile(STAMP.pattern.decode())


def build_driver(folder):
    source = Path(folder) / "driver.cpp"
    source.write_text(DRIVER)
    binary = Path(folder) / "rgds-run"
    flags = ["-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "src/runtime")]
    if sys.platform != "darwin": flags.append("-ldl")
    subprocess.run([os.environ.get("CXX", "clang++"), *flags, str(source), "-o", str(binary)], check=True)
    return binary


def bmp(path, width, height, pixel, bits=24, top_down=False, masks=None):
    """An SDL-style capture: 24-bit BGR or 32-bit (BI_BITFIELDS with `masks`), bottom-up unless top_down."""
    step = bits // 8
    stride = (width * step + 3) & ~3
    rows = []
    for y in range(height):
        line = bytearray()
        for x in range(width):
            r, g, b = pixel(x, y)
            if bits == 24: line += bytes((b, g, r))
            elif masks:  # place each channel where its mask says
                word = 0
                for value, mask in zip((r, g, b), masks):
                    word |= value << {0xff: 0, 0xff00: 8, 0xff0000: 16, 0xff000000: 24}[mask]
                line += struct.pack("<I", word)
            else:
                line += bytes((b, g, r, 255))
        rows.append(bytes(line) + b"\0" * (stride - len(line)))
    if not top_down: rows.reverse()
    extra = struct.pack("<III", *masks) if masks else b""
    offset = 54 + len(extra)
    body = b"".join(rows)
    head = struct.pack("<2sIHHI", b"BM", offset + len(body), 0, 0, offset)
    head += struct.pack(
        "<IiiHHIIiiII", 40, width, -height if top_down else height, 1, bits, 3 if masks else 0, len(body), 0, 0, 0, 0
    )
    Path(path).write_bytes(head + extra + body)


def filtered_png(width, height, pixel, alpha=False):
    """A PNG with every filter type (0-4) in turn, so the decoder's unfiltering is exercised."""
    step = 4 if alpha else 3
    rows = [bytes(v for x in range(width) for v in (*pixel(x, y), 200)[:step]) for y in range(height)]
    raw, previous = bytearray(), bytes(width * step)
    for y, row in enumerate(rows):
        kind = y % 5
        out = bytearray()
        for x in range(len(row)):
            a = row[x - step] if x >= step else 0
            b = previous[x]
            c = previous[x - step] if x >= step else 0
            if kind == 0: f = 0
            elif kind == 1: f = a
            elif kind == 2: f = b
            elif kind == 3: f = (a + b) // 2
            else:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                f = a if pa <= pb and pa <= pc else b if pb <= pc else c
            out.append((row[x] - f) & 255)
        raw += bytes((kind,)) + out
        previous = row

    def chunk(kind, payload):
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))

    header = struct.pack(">IIBBBBB", width, height, 8, 6 if alpha else 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(bytes(raw)
                                                                                        )) + chunk(b"IEND", b"")


def gradient(x, y):
    return (x * 7 + y) & 255, (y * 3) & 255, (x ^ y) & 255


def tree(folder):
    """Every file under folder: masked relative name -> masked bytes."""
    result = {}
    for path in sorted(Path(folder).rglob("*")):
        if path.is_file():
            name = STAMP.sub(b"STAMP", str(path.relative_to(folder)).encode()).decode()
            data = path.read_bytes()
            if path.suffix in (".tsv", ".ini"): data = STAMP.sub(b"STAMP", data)
            result[name] = data
    return result


class ScreenshotsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory(prefix="rgss-build")
        cls.binary = build_driver(cls.build.name)

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="rgss")
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.work = self.base / "work"
        self.env = dict(os.environ, RGDS_HELPERS_NO_PYTHON="1", TZ="Europe/Oslo")

    def both(self, fixture, args, outputs=("work",)):
        """Run Python then C++ on fresh copies of the same fixture at the same path; returns the two results."""
        results = []
        for runner in ("python", "cc"):
            if self.work.exists(): shutil.rmtree(self.work)
            self.work.mkdir()
            fixture(self.work)
            command = ["python3", "-B", str(ROOT / "runtime/screenshots.py")
                       ] if runner == "python" else [str(self.binary), "screenshots"]
            r = subprocess.run(
                command + [str(a) for a in args], capture_output=True, text=True, env=self.env, cwd=self.base
            )
            results.append((r.returncode, STAMP_TEXT.sub("STAMP", r.stdout), r.stderr, tree(self.work)))
            shutil.rmtree(self.base / runner, ignore_errors=True)
            shutil.move(str(self.work), str(self.base / runner))
        return results

    def assertSame(self, results):
        (py_code, py_out, py_err, py_tree), (cc_code, cc_out, cc_err, cc_tree) = results
        self.assertNotIn("would run Python", cc_err)
        self.assertEqual(py_code, cc_code, (py_err, cc_err))
        self.assertEqual(py_out, cc_out)
        self.assertEqual(py_err.strip(), cc_err.strip())
        self.assertEqual(sorted(py_tree), sorted(cc_tree))
        for name in py_tree:
            self.assertEqual(py_tree[name], cc_tree[name], name)
        return py_tree

    def captures(self, w):
        bmp(w / "top.bmp", 256, 192, gradient)
        bmp(w / "bottom.bmp", 256, 192, lambda x, y: (y, x, 128), bits=32, top_down=True)
        (w / "data").mkdir()

    def test_save_both_screens_png_thumbnail_and_index(self):
        args = [
            "save", "--data", self.work / "data", "--top", self.work / "top.bmp", "--bottom", self.work / "bottom.bmp",
            "--key", "abc", "--title", "Game\tTitle", "--system", "nds", "--rom", "/roms/x.nds"
        ]
        files = self.assertSame(self.both(self.captures, args))
        pngs = [n for n in files if n.endswith(".png")]
        self.assertEqual(len(pngs), 1)
        picture = screenshots.decode_png(files[pngs[0]])
        self.assertEqual((picture.width, picture.height), (256, 384))

    def test_screens_setting_and_choice(self):
        def fixture(w):
            self.captures(w)
            (w / "data/screenshots").mkdir(parents=True)
            (w / "data/screenshots/settings.ini").write_text("other=1\nscreens=top\n")

        for extra in ([], ["--screens", "bottom"]):
            args = [
                "save", "--data", self.work / "data", "--top", self.work / "top.bmp", "--bottom",
                self.work / "bottom.bmp", *extra
            ]
            self.assertSame(self.both(fixture, args))
        self.assertSame(self.both(fixture, ["screens", "--data", self.work / "data", "--value", "both"]))
        self.assertSame(self.both(fixture, ["screens", "--data", self.work / "data"]))

    def test_combined_windows_split_and_lone_panels(self):
        cases = [
            lambda w: bmp(w / "c.bmp", 512, 192, gradient),  # side by side
            lambda w: bmp(w / "c.bmp", 256, 384, gradient, bits=32, top_down=True, masks=(0xff0000, 0xff00, 0xff)
                          ),  # stacked, bitfields
            lambda w: bmp(w / "c.bmp", 333, 250, gradient),  # neither: one picture, odd sizes (long column period)
        ]
        for make in cases:

            def fixture(w, make=make):
                make(w)
                (w / "data").mkdir()

            self.assertSame(
                self.both(fixture, ["save", "--data", self.work / "data", "--combined", self.work / "c.bmp"])
            )
        only_bottom = lambda w: (bmp(w / "b.bmp", 320, 240, gradient), (w / "data").mkdir())
        self.assertSame(self.both(only_bottom, ["save", "--data", self.work / "data", "--bottom", self.work / "b.bmp"]))

    def test_errors_match(self):
        def fixture(w):
            (w / "data").mkdir()
            (w / "bad.bmp").write_bytes(b"BM" + b"\0" * 60)

        self.assertSame(self.both(fixture, ["save", "--data", self.work / "data"]))  # nothing captured
        self.assertSame(self.both(fixture, ["save", "--data", self.work / "data", "--top", self.work / "bad.bmp"]))
        self.assertSame(self.both(fixture, ["delete", "--data", self.work / "data", "--path", "/etc/hosts"]))

    def album(self, w):
        """Pictures in three folders (one the launcher's), names colliding across folders, a hidden file."""
        data = w / "data"
        for key, names, title in (
            ("k1", ["20261101-101010", "20261102-090000"], "One"), ("launcher", ["20261101-101010"], ""),
            ("k2", ["20261201-000000-2"], "Two\tTabs")
        ):
            folder = data / "screenshots" / key
            folder.mkdir(parents=True)
            if title: (folder / "album.ini").write_text(f"title={title}\nsystem=gba\n")
            for name in names:
                picture = screenshots.Picture(64, 96, bytes((i * 5) & 255 for i in range(64 * 96 * 3)))
                (folder / (name + ".png")).write_bytes(screenshots.encode_png(picture))
                (folder / (name + ".thumb.bmp")).write_bytes(b"thumb")
            (folder / ".hidden.png").write_bytes(b"x")
        (data / "library/k1").mkdir(parents=True)
        (data / "library/k1/box.bmp").write_bytes(b"old art")
        filtered = data / "screenshots/k2/20261201-000001.png"
        filtered.write_bytes(filtered_png(300, 500, gradient, alpha=True))

    def test_index_matches(self):
        self.assertSame(self.both(self.album, ["index", "--data", self.work / "data"]))
        self.assertSame(self.both(self.album, ["index", "--data", self.work / "data", "--out", self.work / "x.tsv"]))

    def test_delete_keeps_a_folder_until_its_last_picture(self):
        for name in ("k1/20261101-101010.png", "launcher/20261101-101010.png"):
            self.assertSame(
                self.both(
                    self.album,
                    ["delete", "--data", self.work / "data", "--path", self.work / "data/screenshots" / name]
                )
            )

    def test_view_and_cover(self):
        for name in ("k1/20261102-090000.png", "k2/20261201-000001.png"):
            path = self.work / "data/screenshots" / name
            self.assertSame(
                self.both(
                    self.album, [
                        "view", "--data", self.work / "data", "--path", path, "--top", self.work / "top.bmp",
                        "--bottom", self.work / "bottom.bmp"
                    ]
                )
            )
            self.assertSame(self.both(self.album, ["cover", "--data", self.work / "data", "--path", path]))
        self.assertSame(
            self.both(
                self.album, [
                    "cover", "--data", self.work / "data", "--path",
                    self.work / "data/screenshots/launcher/20261101-101010.png"
                ]
            )
        )

    def test_decoder_reads_every_filter(self):
        png_path = self.base / "f.png"
        out = self.base / "out"
        for alpha in (False, True):
            png_path.write_bytes(filtered_png(123, 77, gradient, alpha))
            data = self.base / "data"
            folder = data / "screenshots/k"
            folder.mkdir(parents=True, exist_ok=True)
            shutil.copy(png_path, folder / "p.png")
            r = subprocess.run(
                [
                    str(self.binary), "screenshots", "view", "--data",
                    str(data), "--path",
                    str(folder / "p.png"), "--top",
                    str(out), "--bottom",
                    str(self.base / "none.bmp")
                ],
                env=self.env,
                capture_output=True,
                text=True
            )
            self.assertEqual(r.returncode, 0, r.stderr)
            got = screenshots.read_bmp(out)
            want = screenshots.decode_png(png_path.read_bytes())
            self.assertEqual((got.width, got.height, got.rgb), (want.width, want.height, want.rgb))

    def test_game_shot_is_the_supervisors_save(self):
        rom = "/roms/Mario Kart DS (Europe) (En,Fr).nds"

        def fixture(w):
            self.captures(w)
            bmp(w / "combined.bmp", 512, 192, gradient)

        def python_job(w):
            code = (
                "import sys\nfrom pathlib import Path\nsys.path.insert(0, sys.argv[1])\n"
                "import screenshots\nfrom library import game_key\n"
                "data, top, bottom, rom, core = sys.argv[2:7]\n"
                "saved = screenshots.save(Path(data), Path(top), Path(bottom), None, key=game_key(Path(rom)),"
                " title=screenshots.title_for(Path(rom)), system=core, rom=Path(rom))\n"
                "screenshots.write_index(Path(data))\nprint('RGDS screenshot: ' + str(saved))\n"
                "Path(top).unlink(); Path(bottom).unlink()\n"
            )
            return subprocess.run(
                [
                    "python3", "-B", "-c", code,
                    str(ROOT / "runtime"),
                    str(w / "data"),
                    str(w / "top.bmp"),
                    str(w / "bottom.bmp"), rom, "rgds-experimental"
                ],
                capture_output=True,
                text=True,
                env=self.env
            )

        results = []
        for runner in ("python", "cc"):
            if self.work.exists(): shutil.rmtree(self.work)
            self.work.mkdir()
            fixture(self.work)
            r = python_job(self.work) if runner == "python" else subprocess.run(
                [
                    str(self.binary), "screenshots", "game-shot",
                    str(self.work / "data"),
                    str(self.work / "top.bmp"),
                    str(self.work / "bottom.bmp"), "", rom, "rgds-experimental", "1"
                ],
                capture_output=True,
                text=True,
                env=self.env
            )
            results.append((r.returncode, STAMP_TEXT.sub("STAMP", r.stdout), r.stderr, tree(self.work)))
            shutil.rmtree(self.base / runner, ignore_errors=True)
            shutil.move(str(self.work), str(self.base / runner))
        files = self.assertSame(results)
        self.assertNotIn("top.bmp", files)
        self.assertIn("data/screenshots/" + game_key(Path(rom)) + "/album.ini", files)
        # A failed save says so on stderr, exits 3 and still removes the captures.
        self.work.mkdir()
        (self.work / "data").mkdir()
        bad = self.work / "top.bmp"
        bad.write_bytes(b"not a bmp")
        r = subprocess.run(
            [
                str(self.binary), "screenshots", "game-shot",
                str(self.work / "data"),
                str(bad), "", "", rom, "rgds-play", "1"
            ],
            capture_output=True,
            text=True,
            env=self.env
        )
        self.assertEqual(r.returncode, 3)
        self.assertIn("RGDS screenshot: Invalid capture", r.stderr)
        self.assertFalse(bad.exists())

    def test_unknown_arguments_go_to_python(self):
        r = subprocess.run(
            [str(self.binary), "screenshots", "frobnicate", "--data", "x"],
            capture_output=True,
            text=True,
            env=self.env
        )
        self.assertEqual(r.returncode, 99)
        self.assertIn("would run Python", r.stderr)


if __name__ == "__main__":
    unittest.main()
