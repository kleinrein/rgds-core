"""rgds-run's Nearby helper (src/runtime/nearby.hpp) against runtime/nearby.py: the in-memory assertions of
tests/test_nearby.py ported to C++ (tests/rgds_run_nearby_test.cpp), the text, command and crypto functions
compared byte for byte on many inputs, the two helpers befriending each other on loopback in both directions, and the
same scripted peer heard by each helper giving the same launcher events."""
import os
from pathlib import Path
import random
import select
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "runtime"))
import nearby
import nearby_crypto as crypto
import pictochat_net

BUILD = None


def setUpModule():
    global BUILD
    compiler = os.environ.get("CXX", "clang++")
    if not shutil.which(compiler) or not crypto.available():
        return
    BUILD = tempfile.mkdtemp(prefix="rgds-run-nearby-")
    for source, name in (("tests/rgds_run_nearby_main.cpp", "driver"), ("tests/rgds_run_nearby_test.cpp", "unit")):
        subprocess.run(
            [
                compiler, "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-Isrc/runtime", source, "-o",
                os.path.join(BUILD, name)
            ],
            cwd=ROOT,
            check=True
        )


def tearDownModule():
    if BUILD: shutil.rmtree(BUILD, ignore_errors=True)


def needs_build(test):
    return unittest.skipUnless(
        crypto.available() and shutil.which(os.environ.get("CXX", "clang++")), "needs a C++ compiler and OpenSSL 3"
    )(test)


def cpp_command():
    return [os.path.join(BUILD, "driver"), "nearby"]


def python_command():
    return [sys.executable, "-B", str(ROOT / "runtime/nearby.py")]


@needs_build
class UnitTests(unittest.TestCase):
    def test_ported_in_memory_assertions(self):
        run = subprocess.run([os.path.join(BUILD, "unit")], capture_output=True, text=True, timeout=120)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("OK 0", run.stdout)


@needs_build
class VectorTests(unittest.TestCase):
    """The same inputs through both implementations."""
    def ask(self, lines):
        run = subprocess.run(
            [os.path.join(BUILD, "unit"), "vectors"],
            input="\n".join(lines) + "\n",
            capture_output=True,
            text=True,
            timeout=120
        )
        self.assertEqual(run.returncode, 0, run.stderr)
        return run.stdout.splitlines()

    @staticmethod
    def h(b):
        return b.hex() if b else "-"

    def test_text(self):
        rng = random.Random(11)
        pool = [chr(c) for c in range(0, 0x80)
                ] + ["\x85", "\xa0", " ", " ", " ", "　", "�", "å", "Ø", "é", "Ω", "Ж", "ß", "€", "😀", "\x9f", "\x7f"]
        texts = ["".join(rng.choice(pool) for _ in range(rng.randrange(0, 40))) for _ in range(800)]
        texts += ["a\tb\nc\x00d", "å" * 30, "  two  spaces ", " x　y ", ""]
        lines, expected = [], []
        for text in texts:
            limit = rng.choice((12, 16, 24, 64))
            lines.append("clean %02x %s" % (limit, self.h(text.encode())))
            expected.append(nearby.clean_text(text, limit).encode().hex())
        raws = [bytes(rng.randrange(256) for _ in range(rng.randrange(0, 30))) for _ in range(800)]
        raws += [t.encode() for t in texts[:300]]
        raws += [b"\xed\xa0\x80", b"\xc0\xaf", b"\xf4\x90\x80\x80", b"\xe0\x80\x80", b"ok\xe2\x82", b"\xf0\x9f\x98"]
        for raw in raws:
            limit = rng.choice((12, 24, 64))
            lines.append("read %02x %s" % (limit, self.h(raw)))
            text = nearby.read_text(raw, limit)
            expected.append("None" if text is None else text.encode().hex())
            lines.append("decode %s" % self.h(raw))
            expected.append(raw.decode("utf-8", "replace").encode().hex())
        names = ["".join(rng.choice("AbÅØÉÀΩΣАЖЁĀĹŽŸqz ") for _ in range(rng.randrange(1, 10))) for _ in range(300)]
        for name in names:
            lines.append("lower %s" % self.h(name.encode()))
            expected.append(name.lower().encode().hex())
        got = self.ask(lines)
        for line, want, have in zip(lines, expected, got):
            self.assertEqual(have, want, line)
        self.assertEqual(len(got), len(expected))

    def test_commands(self):
        rng = random.Random(5)
        key = "ab" * 32
        commands = [
            "ME\t3\t1\tOla", "ME\t+3\t 2 \tKari  x", "ME\tx\t1\ty", "ME\t3\t1", "STATUS\thome", "STATUS\taway",
            "STATUS\tchat\t2", "STATUS\tchat\t7", "STATUS\tchat\t-1", "STATUS\tgame\tnds\tMario Kart DS",
            "STATUS\tgame\tNDS!\tx", "STATUS\tgame\tSuperFamicomLong\tx", "STATUS\tgame\tnds\tMario\tAMCE-1A2B\t1",
            "STATUS\tgame\tnds\tMario\tAMCE-1A2B\t0", "STATUS\tgame\tnds\tMario\tx", "STATUS\thome\tx", "LOOK", "STOP",
            "QUIT", "LOOK\tx", "WAVE\t" + key, "WAVE\tzz", "WAVE\t" + key[:-2], "FORGET\t" + key, "YES\t" + key.upper(),
            "NO\t" + key,
            "PLAY\t%s\tinvite\tAMCE-1A2B\tMario Kart DS" % key,
            "PLAY\t%s\tsteal\tx\ty" % key,
            "PLAY\t%s\tyes\t\t" % key, "RM -RF", "", "\t"
        ]
        for _ in range(300):
            commands.append(
                "\t".join(
                    rng.choice(["ME", "STATUS", "game", "chat", "home", "1", "3", "x", key, "PLAY", "invite", "å"])
                    for _ in range(rng.randrange(1, 7))
                )
            )
        lines, expected = [], []
        for command in commands:
            lines.append("command %s" % self.h(command.encode()))
            parsed = nearby.parse_command(command)
            if parsed is None:
                expected.append("None")
                continue
            head = parsed[0]
            if head == "ME": text = "ME|%d|%d|%s" % parsed[1:]
            elif head == "STATUS": text = "STATUS|%s|%d|%s|%s|%s|%s" % (parsed[1:6] + ("1" if parsed[6] else "0",))
            elif head == "PLAY": text = "PLAY|%s|%s|%s|%s" % (parsed[1].hex(), parsed[2], parsed[3], parsed[4])
            elif len(parsed) == 2: text = "%s|%s" % (head, parsed[1].hex())
            else: text = head
            expected.append(text.encode().hex())
        got = self.ask(lines)
        for line, want, have in zip(lines, expected, got):
            self.assertEqual(
                have, want,
                bytes.fromhex(line.split(" ", 1)[1] if " " in line and line.split(" ", 1)[1] != "-" else "").decode()
            )
        self.assertEqual(len(got), len(expected))

    def test_crypto(self):
        rng = random.Random(3)
        lines, expected = [], []
        for _ in range(60):
            key, nonce = os.urandom(32), os.urandom(8)
            plain = os.urandom(rng.randrange(0, 300))
            lines.append("seal %s %s %s" % (key.hex(), nonce.hex(), self.h(plain)))
            sealed = crypto.seal(key, nonce, plain)
            expected.append(sealed.hex())
            lines.append("unseal %s %s %s" % (key.hex(), nonce.hex(), sealed.hex()))
            expected.append(plain.hex())
            a, b = os.urandom(32), os.urandom(rng.randrange(0, 70))
            lines.append("mac2 %s %s %s" % (key.hex(), a.hex(), self.h(b)))
            expected.append(crypto.mac(key, a, b).hex())
            lines.append("code %s %s" % (a.hex(), key.hex()))
            expected.append(nearby.code_for(a, key))
            secret, message = os.urandom(32), os.urandom(rng.randrange(1, 200))
            lines.append("pub %s" % secret.hex())
            expected.append(crypto.sign_public(secret).hex())
            lines.append("sign %s %s" % (secret.hex(), message.hex()))
            expected.append(crypto.sign(secret, message).hex())  # Ed25519 is deterministic
            other = os.urandom(32)
            lines.append("xpub %s" % secret.hex())
            expected.append(crypto.agree_public(secret).hex())
            lines.append("agree %s %s" % (secret.hex(), crypto.agree_public(other).hex()))
            expected.append(crypto.agree(secret, crypto.agree_public(other)).hex())
        self.assertEqual(self.ask(lines), expected)


def free_port():
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    probe.bind(("127.0.0.1", 0))
    port = probe.getsockname()[1]
    probe.close()
    return port


class Helper:
    """One helper process (C++ or Python) on loopback, its stdout collected line by line."""
    def __init__(self, command, folder, port, peers, chat_port=0):
        self.process = subprocess.Popen(
            command + [
                "--folder", folder, "--port",
                str(port), "--pictochat-port",
                str(chat_port), "--bind", "127.0.0.1", "--targets", ",".join("127.0.0.1:%d" % p for p in peers)
            ],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1
        )
        self.lines, self.partial, self.transcript = [], b"", []

    def command(self, line):
        self.process.stdin.write(line + "\n")
        self.process.stdin.flush()

    def pump(self, seconds):
        ready, _, _ = select.select([self.process.stdout.fileno()], [], [], seconds)
        if not ready: return True
        chunk = os.read(self.process.stdout.fileno(), 65536)
        if not chunk: return False
        self.partial += chunk
        while b"\n" in self.partial:
            line, self.partial = self.partial.split(b"\n", 1)
            line = line.decode("utf-8")
            self.lines.append(line)
            self.transcript.append(line)
        return True

    def wait_for(self, prefix, seconds=8.0):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            for line in self.lines:
                if line.startswith(prefix):
                    self.lines.remove(line)
                    return line
            if not self.pump(.1): break
        raise AssertionError("no %r; heard %r" % (prefix, self.lines))

    def close(self):
        try:
            self.command("QUIT")
        except (BrokenPipeError, ValueError, OSError):
            pass
        try:
            self.process.wait(5)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
        while self.pump(0):
            if not self.process.stdout or self.process.stdout.closed: break
            ready, _, _ = select.select([self.process.stdout.fileno()], [], [], 0)
            if not ready: break
        for stream in (self.process.stdin, self.process.stdout, self.process.stderr):
            stream.close()
        return self.process.returncode


@needs_build
class TwoHelpersTest(unittest.TestCase):
    """The flow of tests/test_nearby.py TwoHelpersTest, with every pairing of the two implementations."""
    def pair(self, first, second):
        with tempfile.TemporaryDirectory() as one, tempfile.TemporaryDirectory() as two:
            pa, pb = free_port(), free_port()
            a, b = Helper(first(), one, pa, [pb]), Helper(second(), two, pb, [pa])
            try:
                key_a = a.wait_for("READY").split("\t")[1]
                key_b = b.wait_for("READY").split("\t")[1]
                a.command("ME\t3\t1\tOla")
                b.command("ME\t9\t1\tKari")
                a.command("LOOK")
                # LOOK can reach b before it processes ME on stdin. Wait for the
                # updated identity in the next discovery reply.
                row = a.wait_for("FOUND\t" + key_b + "\t9\t").split("\t")
                self.assertEqual((row[2], row[4], row[5]), ("9", "-", "Kari"))
                a.command("YES\t" + key_b)
                asked = b.wait_for("ASKED\t").split("\t")
                self.assertEqual((asked[1], asked[3], asked[4]), (key_a, row[3], "Ola"))
                b.command("YES\t" + key_a)
                friend_a = a.wait_for("FRIEND\t").split("\t")
                friend_b = b.wait_for("FRIEND\t").split("\t")
                self.assertEqual((friend_a[1], friend_a[3], friend_a[4]), (key_b, "9", "Kari"))
                self.assertEqual((friend_b[1], friend_b[3], friend_b[4]), (key_a, "3", "Ola"))
                b.command("STATUS\tgame\tnds\tMario Kart DS\tAMCE-1A2B\t1")
                self.assertEqual(
                    a.wait_for("HERE\t%s\t9\tgame" % key_b),
                    "HERE\t%s\t9\tgame\t0\tnds\tKari\tMario Kart DS\tAMCE-1A2B\t1" % key_b
                )
                self.assertTrue(b.wait_for("HERE\t%s\t3\thome" % key_a))
                a.command("WAVE\t" + key_b)
                self.assertEqual(b.wait_for("WAVED"), "WAVED\t" + key_a)
                b.command("WAVE\t" + key_a)
                self.assertEqual(a.wait_for("WAVED"), "WAVED\t" + key_b)
                a.command("PLAY\t%s\tinvite\tAMCE-1A2B\tMario Kart DS" % key_b)
                self.assertEqual(b.wait_for("PLAY\t"), "PLAY\t%s\tinvite\tAMCE-1A2B\tMario Kart DS" % key_a)
                b.command("PLAY\t%s\tyes\tAMCE-1A2B\tMario Kart DS" % key_a)
                self.assertEqual(a.wait_for("PLAY\t"), "PLAY\t%s\tyes\tAMCE-1A2B\tMario Kart DS" % key_b)
                a.command("FORGET\t" + key_b)
                self.assertEqual(a.wait_for("GONE\t"), "GONE\t" + key_b)
            finally:
                self.assertEqual(a.close(), 0)
                self.assertEqual(b.close(), 0)

    def test_cpp_looks_python_answers(self):
        self.pair(cpp_command, python_command)

    def test_python_looks_cpp_answers(self):
        self.pair(python_command, cpp_command)

    def test_cpp_with_cpp(self):
        self.pair(cpp_command, cpp_command)

    def test_not_now_across_implementations(self):
        for first, second in ((cpp_command, python_command), (python_command, cpp_command)):
            with tempfile.TemporaryDirectory() as one, tempfile.TemporaryDirectory() as two:
                pa, pb = free_port(), free_port()
                a, b = Helper(first(), one, pa, [pb]), Helper(second(), two, pb, [pa])
                try:
                    a.wait_for("READY")
                    key_b = b.wait_for("READY").split("\t")[1]
                    a.command("LOOK")
                    a.wait_for("FOUND\t" + key_b)
                    a.command("YES\t" + key_b)
                    key_a = b.wait_for("ASKED\t").split("\t")[1]
                    b.command("NO\t" + key_a)
                    self.assertEqual(a.wait_for("DECLINED\t"), "DECLINED\t" + key_b)
                    while a.pump(.3):  # the lists said since; the last one marks Kari "not now"
                        if not a.lines: break
                        a.lines.clear()
                    last = [line for line in a.transcript if line.startswith("FOUND\t" + key_b)][-1]
                    self.assertEqual(last.split("\t")[4], "n")
                finally:
                    a.close()
                    b.close()


@needs_build
class SameEventsTest(unittest.TestCase):
    """One scripted peer (runtime/nearby.py's Node, in this process) and a stranger talk to each helper in turn; with the
    same key file and friends list, both helpers must tell the launcher exactly the same lines."""

    PEER_SECRET, PEER_PRESENCE = b"\x01" * 32, b"\x02" * 32
    STRANGER_SECRET = b"\x03" * 32
    HELPER_KEY = bytes(range(64))

    def run_script(self, command):
        peer = nearby.Node(self.PEER_SECRET, self.PEER_PRESENCE)
        peer.me(9, 1, "Kari")
        stranger = nearby.Node(self.STRANGER_SECRET, os.urandom(32))
        stranger.me(5, 2, "Eve")
        helper_key = crypto.sign_public(self.HELPER_KEY[:32])
        peer.friends[helper_key] = nearby.Friend(helper_key, self.HELPER_KEY[32:], 3, "Ola")
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, "key").write_bytes(self.HELPER_KEY)
            Path(folder, "friends.tsv").write_text(
                "%s\t%s\t9\t2026-11-29\tKari\nbroken line\n" % (peer.key.hex(), peer.presence.hex())
            )
            peer_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            peer_sock.bind(("127.0.0.1", 0))
            stranger_sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            stranger_sock.bind(("127.0.0.1", 0))
            port, chat_port = free_port(), free_port()
            helper = Helper(command, folder, port, [peer_sock.getsockname()[1]], chat_port)
            to_helper, to_chat = ("127.0.0.1", port), ("127.0.0.1", chat_port)

            def peer_heard(prefix, seconds=6.0):
                deadline = time.monotonic() + seconds
                while time.monotonic() < deadline:
                    ready, _, _ = select.select([peer_sock], [], [], .1)
                    if not ready: continue
                    data, _address = peer_sock.recvfrom(4096)
                    for event in peer.receive(data, "helper", time.monotonic()):
                        if event.startswith(prefix): return event
                raise AssertionError("the peer heard no " + prefix)

            try:
                self.assertEqual(helper.wait_for("READY"), "READY\t" + helper_key.hex())
                helper.wait_for("ROOMS")
                helper.command("ME\t3\t1\tOla")
                helper.command("STATUS\tgame\tgba\tGolden Sun")
                self.assertEqual(
                    peer_heard("HERE\t%s\t3\tgame" % helper_key.hex()),
                    "HERE\t%s\t3\tgame\t0\tgba\tOla\tGolden Sun\t\t0" % helper_key.hex()
                )
                peer.status("chat", 2)
                peer_sock.sendto(peer.presence_packet(), to_helper)
                helper.wait_for("HERE")
                stranger_sock.sendto(stranger.public_packet(), to_helper)
                helper.wait_for("OTHERS\t1\t5\tEve")
                stranger_sock.sendto(stranger.presence_packet(), to_helper)  # a stranger's presence: counted, unread
                talker = pictochat_net.Node(sender=b"P" * 8)
                for packet in talker.join(1, 4, "Kari", 1.0):
                    peer_sock.sendto(packet, to_chat)
                helper.wait_for("ROOMS\t0\t1")
                for packet in peer.wave(helper_key, 1.0)[0]:
                    peer_sock.sendto(packet, to_helper)
                helper.wait_for("WAVED")
                for packet in peer.play(helper_key, "invite", "AMCE-1A2B", "Mario Kart DS", 1.0)[0]:
                    peer_sock.sendto(packet, to_helper)
                helper.wait_for("PLAY")
                for junk in (b"RGNB\x02\x01" + os.urandom(40), b"RGNB\x01\x01", os.urandom(100), b"x" * 900):
                    peer_sock.sendto(junk, to_helper)
                helper.command("WAVE\t" + peer.key.hex())
                self.assertEqual(peer_heard("WAVED"), "WAVED\t" + helper_key.hex())
                helper.command("PLAY\t%s\tyes\tAMCE-1A2B\tMario Kart DS" % peer.key.hex())
                self.assertEqual(peer_heard("PLAY"), "PLAY\t%s\tyes\tAMCE-1A2B\tMario Kart DS" % helper_key.hex())
                helper.command("STATUS\tbogus")
                helper.command("ME\t99\t2\t  Ola\tx")
                helper.command("FORGET\t" + peer.key.hex())
                helper.wait_for("GONE")
                peer_sock.sendto(peer.presence_packet(), to_helper)  # now a stranger
                helper.wait_for("OTHERS\t2")
            finally:
                self.assertEqual(helper.close(), 0)
                peer_sock.close()
                stranger_sock.close()
            return helper.transcript

    def test_the_same_lines(self):
        python_lines = self.run_script(python_command())
        cpp_lines = self.run_script(cpp_command())
        self.assertEqual(cpp_lines, python_lines)


@needs_build
class ProcessTests(unittest.TestCase):
    def test_no_folder_is_a_usage_error_and_eof_ends_it(self):
        run = subprocess.run(cpp_command(), capture_output=True, text=True, timeout=10)
        self.assertEqual(run.returncode, 2)
        with tempfile.TemporaryDirectory() as folder:
            run = subprocess.run(
                cpp_command() + [
                    "--folder", folder, "--port",
                    str(free_port()), "--pictochat-port", "0", "--bind", "127.0.0.1", "--targets",
                    "127.0.0.1:%d" % free_port()
                ],
                input="",
                capture_output=True,
                text=True,
                timeout=10
            )
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertTrue(run.stdout.startswith("READY\t"))
            self.assertEqual(len(Path(folder, "key").read_bytes()), 64)
            self.assertEqual(os.stat(Path(folder, "key")).st_mode & 0o777, 0o600)

    def test_idle_cpu_is_near_zero(self):
        with tempfile.TemporaryDirectory() as folder:
            helper = Helper(cpp_command(), folder, free_port(), [free_port()])
            try:
                helper.wait_for("READY")
                before = time.process_time()
                start = os.times()
                time.sleep(3)
                helper.pump(0)
                pid = helper.process.pid
                cpu = subprocess.run(["ps", "-o", "time=", "-p", str(pid)], capture_output=True, text=True).stdout
                minutes, _, seconds = cpu.strip().partition(":")
                used = float(minutes or 0) * 60 + float(seconds or 0)
                self.assertLess(used, 0.5, cpu)
                del before, start
            finally:
                helper.close()


if __name__ == "__main__":
    unittest.main()
