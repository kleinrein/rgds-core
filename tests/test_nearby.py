"""Nearby's helper (runtime/nearby.py): who sees what, befriending, waves, hostile packets, and two real
processes on loopback."""
import os
from pathlib import Path
import select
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


def node(name="Ola", colour=3, friends=()):
    n = nearby.Node(os.urandom(32), os.urandom(32), friends)
    n.me(colour, 1, name)
    return n


def befriend(a, b):
    """Makes a and b friends in memory, the way the befriend window would."""
    a.friends[b.key] = nearby.Friend(b.key, b.presence, b.colour, b.name)
    b.friends[a.key] = nearby.Friend(a.key, a.presence, a.colour, a.name)


def deliver(packets, to, source, now):
    """Datagrams (plain, or (datagram, address) aimed at one handheld) heard by `to`, and what `to` answers."""
    heard, answers = [], []
    for packet in packets:
        heard += to.receive(packet[0] if isinstance(packet, tuple) else packet, source, now)
    answers, to.outbox = to.outbox, []
    return heard, answers


def exchange(a, b, now, rounds=1):
    """One tick each, every datagram heard by the other (answers too); the events each heard."""
    heard_a, heard_b = [], []
    for _ in range(rounds):
        out_a, ev_a = a.tick(now)
        out_b, ev_b = b.tick(now)
        heard_a += ev_a
        heard_b += ev_b
        got, back = deliver(out_a, b, "a", now)
        heard_b += got
        heard_a += deliver(back, a, "b", now)[0]
        got, back = deliver(out_b, a, "b", now)
        heard_a += got
        heard_b += deliver(back, b, "a", now)[0]
        now += 1.0
    return heard_a, heard_b


def found(events):
    """The last FOUND list in events, as (key hex, colour, code, state, name) rows."""
    last = [e for e in events if e == "FOUND" or e.startswith("FOUND\t")]
    if not last: return None
    parts = last[-1].split("\t")[1:]
    return [tuple(parts[i:i + 5]) for i in range(0, len(parts), 5)]


@unittest.skipUnless(crypto.available(), "needs OpenSSL 3")
class CryptoTests(unittest.TestCase):
    def test_rfc8032_vector_and_rejections(self):
        secret = bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
        public = crypto.sign_public(secret)
        self.assertEqual(public.hex(), "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
        signature = crypto.sign(secret, b"")
        self.assertEqual(
            signature.hex(), "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
            "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"
        )
        self.assertTrue(crypto.verify(public, signature, b""))
        self.assertFalse(crypto.verify(public, signature, b"x"))
        self.assertFalse(crypto.verify(public[:31], signature, b""))
        self.assertFalse(crypto.verify(public, signature[:63], b""))

    def test_agreement_and_seal(self):
        a, b = os.urandom(32), os.urandom(32)
        self.assertEqual(crypto.agree(a, crypto.agree_public(b)), crypto.agree(b, crypto.agree_public(a)))
        self.assertIsNone(crypto.agree(a, b"\0" * 32))  # a low-order point gives no secret
        key = os.urandom(32)
        sealed = crypto.seal(key, b"n" * 8, b"hello" * 20)
        self.assertEqual(crypto.unseal(key, b"n" * 8, sealed), b"hello" * 20)
        self.assertIsNone(crypto.unseal(key, b"m" * 8, sealed))
        self.assertIsNone(crypto.unseal(os.urandom(32), b"n" * 8, sealed))
        broken = bytearray(sealed)
        broken[3] ^= 1
        self.assertIsNone(crypto.unseal(key, b"n" * 8, bytes(broken)))


@unittest.skipUnless(crypto.available(), "needs OpenSSL 3")
class PresenceTests(unittest.TestCase):
    def test_friends_see_name_and_what_they_do(self):
        a, b = node("Ola", 3), node("Kari", 9)
        befriend(a, b)
        a.status("game", 0, "nds", "Mario Kart DS")
        _heard_a, heard_b = exchange(a, b, 1.0)
        self.assertIn("HERE\t%s\t3\tgame\t0\tnds\tOla\tMario Kart DS\t\t0" % a.key.hex(), heard_b)
        # nothing new: nothing said
        _heard_a, heard_b = exchange(a, b, 10.0)
        self.assertFalse([e for e in heard_b if e.startswith("HERE")])
        a.status("chat", 2)
        _heard_a, heard_b = exchange(a, b, 20.0)
        self.assertIn("HERE\t%s\t3\tchat\t2\t\tOla\t\t\t0" % a.key.hex(), heard_b)
        # Local wireless on: the game's identity and "together", so Kari can Join; junk ids are dropped.
        a.status("game", 0, "nds", "Mario Kart DS", "AMCE-1A2B", True)
        _heard_a, heard_b = exchange(a, b, 30.0)
        self.assertIn("HERE\t%s\t3\tgame\t0\tnds\tOla\tMario Kart DS\tAMCE-1A2B\t1" % a.key.hex(), heard_b)
        a.status("game", 0, "nds", "Mario Kart DS", "amce\t!", True)
        self.assertEqual((a.game, a.together), ("", False))

    def test_a_friend_who_stops_answering_is_gone(self):
        a, b = node(), node("Kari")
        befriend(a, b)
        exchange(a, b, 1.0)
        _out, events = b.tick(1.0 + nearby.GONE_AFTER + 5)
        self.assertIn("GONE\t" + a.key.hex(), events)

    def test_strangers_are_only_counted_and_cannot_read_or_follow(self):
        a, stranger = node("Ola"), node("Eve")
        a.status("game", 0, "gba", "Golden Sun")
        out, _ = a.tick(1.0)
        events = []
        for packet in out:
            events += stranger.receive(packet, "a", 1.0)
            self.assertNotIn(b"Ola", packet)
            self.assertNotIn(b"Golden", packet)
            self.assertNotIn(a.key, packet)
        _out, events = stranger.tick(1.5)
        self.assertIn("OTHERS\t1", events)
        # every packet has a new id
        p1 = a.presence_packet()
        p2 = a.presence_packet()
        self.assertNotEqual(p1[6:14], p2[6:14])

    def test_everyone_visibility_names_you_to_strangers_but_not_your_game(self):
        a, stranger = node("Ola", 5), node("Eve")
        a.me(5, 2, "Ola")
        a.status("game", 0, "gba", "Golden Sun")
        out, _ = a.tick(1.0)
        events = []
        for packet in out:
            events += stranger.receive(packet, "a", 1.0)
            self.assertNotIn(b"Golden", packet)
        self.assertIn("OTHERS\t1\t5\tOla", events)

    def test_a_forgotten_friend_is_a_stranger_again(self):
        a, b = node(), node("Kari")
        befriend(a, b)
        exchange(a, b, 1.0)
        self.assertEqual(b.forget(a.key), ["GONE\t" + a.key.hex()])
        _heard_a, heard_b = exchange(a, b, 10.0, 2)
        self.assertFalse([e for e in heard_b if e.startswith("HERE")])
        self.assertTrue([e for e in heard_b if e.startswith("OTHERS\t1")])

    def test_pictochat_rooms_are_counted(self):
        a = node()
        talker = pictochat_net.Node(sender=b"P" * 8)
        packets = talker.join(1, 4, "Kari", 1.0)
        events = []
        for packet in packets:
            events += a.hear_pictochat(packet, 1.0)
        self.assertIn("ROOMS\t0\t1\t0\t0", events)
        _out, events = a.tick(1.0 + pictochat_net.USER_TTL + 1)
        self.assertIn("ROOMS\t0\t0\t0\t0", events)


@unittest.skipUnless(crypto.available(), "needs OpenSSL 3")
class BefriendTests(unittest.TestCase):
    def test_a_looker_finds_one_who_is_not_looking_picks_her_and_she_says_yes(self):
        a, b = node("Ola", 3), node("Kari", 9)
        a.look(1.0)
        heard_a, heard_b = exchange(a, b, 1.0, 2)
        self.assertEqual(found(heard_b), None)  # Kari is only answering: nothing to show her yet
        rows = found(heard_a)
        self.assertEqual([(r[0], r[1], r[3], r[4]) for r in rows], [(b.key.hex(), "9", "-", "Kari")])
        code = rows[0][2]
        packets, events = a.yes(b.key, 3.0)
        self.assertEqual(found(events)[0][3], "a")  # waiting for her
        asked = []
        for packet in packets:
            asked += deliver([packet], b, "a", 3.0)[0]
        self.assertEqual([e for e in asked if e.startswith("ASKED")], ["ASKED\t%s\t3\t%s\tOla" % (a.key.hex(), code)])
        self.assertEqual(found(asked), [(a.key.hex(), "3", code, "i", "Ola")])
        self.assertEqual(b.friends, {})
        packets, events = b.yes(a.key, 4.0)
        self.assertEqual(events[0], "FRIEND\t%s\t%s\t3\tOla" % (a.key.hex(), a.presence.hex()))
        got = []
        for packet in packets:
            got += deliver([packet], a, "b", 4.0)[0]
        self.assertEqual(got[0], "FRIEND\t%s\t%s\t9\tKari" % (b.key.hex(), b.presence.hex()))
        self.assertEqual(len([e for e in got if e.startswith("FRIEND")]), 1)
        _heard_a, heard_b = exchange(a, b, 20.0)
        self.assertTrue([e for e in heard_b if e.startswith("HERE\t" + a.key.hex())])

    def test_two_lookers_see_each_other_and_both_picking_is_enough(self):
        a, b = node("Ola", 3), node("Kari", 9)
        a.look(1.0)
        b.look(1.0)
        heard_a, heard_b = exchange(a, b, 1.0, 2)
        self.assertEqual(found(heard_a)[0][0], b.key.hex())
        self.assertEqual(found(heard_b)[0][0], a.key.hex())
        self.assertEqual(found(heard_a)[0][2], found(heard_b)[0][2])  # the same four digits
        for packet in a.yes(b.key, 3.0)[0]:
            deliver([packet], b, "a", 3.0)
        packets, events = b.yes(a.key, 3.2)
        self.assertTrue(events[0].startswith("FRIEND\t" + a.key.hex()))
        self.assertTrue(deliver(packets, a, "b", 3.2)[0][0].startswith("FRIEND\t" + b.key.hex()))

    def test_not_now_tells_the_looker_and_nobody_is_friends(self):
        a, b = node("Ola"), node("Kari")
        a.look(1.0)
        exchange(a, b, 1.0, 2)
        for packet in a.yes(b.key, 3.0)[0]:
            deliver([packet], b, "a", 3.0)
        packets, events = b.no(a.key, 4.0)
        self.assertEqual(found(events), [])
        heard = deliver(packets, a, "b", 4.0)[0]
        self.assertEqual([e for e in heard if e.startswith("DECLINED")], ["DECLINED\t" + b.key.hex()])
        self.assertEqual(found(heard)[0][3], "n")
        self.assertEqual((a.friends, b.friends), ({}, {}))

    def test_a_yes_unanswered_ends_and_answering_alone_ends_sooner(self):
        a, b = node("Ola"), node("Kari")
        a.look(1.0)
        exchange(a, b, 1.0, 2)
        self.assertIsNotNone(b.session)
        a.stop(2.5)
        self.assertIsNone(a.session)
        _out, events = b.tick(2.0 + nearby.ANSWER_WINDOW + 1)
        self.assertIsNone(b.session)  # nobody looked again: its one-time key is gone
        a.look(100.0)
        exchange(a, b, 100.0, 2)
        a.yes(b.key, 102.0)
        a.stop(102.5)
        self.assertIsNotNone(a.session)  # the yes still waits for its answer
        _out, events = a.tick(102.0 + nearby.EXCHANGE_WINDOW + 1)
        self.assertIsNone(a.session)
        self.assertNotIn(b.key, a.friends)

    def test_friends_and_answers_to_others_are_not_listed(self):
        a, b, c = node("Ola"), node("Kari"), node("Eve")
        befriend(a, b)
        a.look(1.0)
        heard_a, heard_b = exchange(a, b, 1.0, 2)
        self.assertIn(found(heard_a), (None, []))  # a friend does not answer, nor is listed
        self.assertIsNone(b.session)
        # Eve answering someone else is not heard as an answer by Ola, who is not looking now
        a.stop(3.0)
        c.look(3.0)
        out_c, _ = c.tick(3.0)
        deliver(out_c, b, "c", 3.0)
        answer = b.outbox or [(b.bump_packet(False), "c")]
        self.assertEqual(a.receive(answer[0][0], "b", 3.0), [])

    def test_a_confirm_from_someone_else_is_refused(self):
        a, b, eve = node(), node("Kari"), node("Eve")
        a.look(1.0)
        exchange(a, b, 1.0, 2)
        eve.look(1.0)
        # Eve answers a's one-time key with her own one-time key, which a never heard
        forged = eve.confirm_packet(a.session.public)
        self.assertEqual(a.receive(forged, "eve", 3.0), [])
        self.assertTrue(all(c.theirs is None for c in a.session.candidates.values()))
        # and a "no" signed by someone else is refused too
        public = next(iter(a.session.candidates))
        body = a.session.public + public + b.key
        forged_no = nearby.MAGIC + bytes([nearby.VERSION, nearby.NO]
                                         ) + body + crypto.sign(eve.secret, b"rgnb-no" + body)
        a.session.candidates[public].mine = True
        self.assertEqual(a.receive(forged_no, "eve", 3.0), [])
        self.assertTrue(a.session.candidates[public].mine)


@unittest.skipUnless(crypto.available(), "needs OpenSSL 3")
class PlayTests(unittest.TestCase):
    def test_an_invite_and_its_answer_reach_only_that_friend_once(self):
        a, b, c = node("Ola"), node("Kari"), node("Eve")
        befriend(a, b)
        befriend(a, c)
        packets, _address = a.play(b.key, "invite", "AMCE-1A2B", "Mario Kart DS", 1.0)
        self.assertEqual(len(packets), 2)
        heard = [e for p in packets for e in b.receive(p, "a", 1.0)]
        self.assertEqual(heard, ["PLAY\t%s\tinvite\tAMCE-1A2B\tMario Kart DS" % a.key.hex()])
        self.assertEqual([e for p in packets for e in c.receive(p, "a", 1.0)], [])  # Eve is not asked
        packets, _address = b.play(a.key, "yes", "AMCE-1A2B", "Mario Kart DS", 2.0)
        self.assertEqual(
            [e for p in packets for e in a.receive(p, "b", 2.0)],
            ["PLAY\t%s\tyes\tAMCE-1A2B\tMario Kart DS" % b.key.hex()]
        )
        self.assertEqual(a.play(b.key, "cancel", "AMCE-1A2B", "x", 1.2), ([], None))  # not again so soon
        self.assertEqual(a.play(c.key, "dance", "AMCE-1A2B", "x", 5.0), ([], None))
        self.assertEqual(a.play(os.urandom(32), "invite", "AMCE-1A2B", "x", 5.0), ([], None))  # not a friend

    def test_a_friend_cannot_invite_in_someone_else_s_name(self):
        a, b, c = node("Ola"), node("Kari"), node("Eve")
        befriend(a, b)
        befriend(a, c)
        befriend(b, c)
        nonce = os.urandom(8)
        rid = crypto.mac(a.presence, b"rid", nonce)[:8]
        inner = b.key[:8] + bytes([0]) + nearby.put(b"AMCE-1A2B") + nearby.put(b"Mario Kart DS")
        inner += crypto.sign(c.secret, b"rgnb-play" + nonce + inner)
        forged = nearby.MAGIC + bytes([nearby.VERSION, nearby.PLAY]
                                      ) + rid + nonce + crypto.seal(a.presence, nonce, inner)
        self.assertEqual(b.receive(forged, "c", 1.0), [])

    def test_commands(self):
        p = nearby.parse_command
        self.assertEqual(
            p("PLAY\t" + "11" * 32 + "\tinvite\tAMCE-1A2B\tMario Kart DS"),
            ("PLAY", b"\x11" * 32, "invite", "AMCE-1A2B", "Mario Kart DS")
        )
        self.assertIsNone(p("PLAY\t" + "11" * 32 + "\tsteal\tAMCE-1A2B\tx"))


@unittest.skipUnless(crypto.available(), "needs OpenSSL 3")
class WaveTests(unittest.TestCase):
    def test_a_wave_arrives_once_and_only_for_its_friend(self):
        a, b, c = node(), node("Kari"), node("Eve")
        befriend(a, b)
        befriend(a, c)
        packets, _address = a.wave(b.key, 1.0)
        self.assertEqual(len(packets), 2)
        events = []
        for packet in packets:
            events += b.receive(packet, "a", 1.0)
            self.assertEqual(c.receive(packet, "a", 1.0), [])  # a's other friend is not waved at
        self.assertEqual(events, ["WAVED\t" + a.key.hex()])
        self.assertEqual(a.wave(b.key, 2.0), ([], None))  # not again so soon

    def test_a_friend_of_a_cannot_forge_a_wave_from_a(self):
        a, b, c = node(), node("Kari"), node("Eve")
        befriend(a, b)
        befriend(a, c)
        befriend(b, c)
        # c knows a's presence secret, so it can seal; it cannot sign as a
        nonce = os.urandom(8)
        rid = crypto.mac(a.presence, b"rid", nonce)[:8]
        inner = b.key[:8] + crypto.sign(c.secret, b"rgnb-wave" + nonce + b.key[:8])
        forged = nearby.MAGIC + bytes([nearby.VERSION, nearby.WAVE]
                                      ) + rid + nonce + crypto.seal(a.presence, nonce, inner)
        self.assertEqual(b.receive(forged, "c", 1.0), [])


@unittest.skipUnless(crypto.available(), "needs OpenSSL 3")
class HostileTests(unittest.TestCase):
    def test_garbage_and_truncations_are_ignored(self):
        a, b = node(), node("Kari")
        befriend(a, b)
        a.look(1.0)
        b.look(1.0)
        packets = [a.presence_packet(), a.public_packet(), a.bump_packet(True), a.bump_packet(False)]
        packets.append(a.confirm_packet(b.session.public))
        packets.append(a.no_packet(b.session.public))
        packets.append(a.wave_packet(a.friends[b.key]))
        rng = __import__("random").Random(7)
        for packet in packets:
            for cut in range(len(packet)):
                b.buckets.clear()
                b.receive(packet[:cut], "x", 1.0)
            for _ in range(200):
                b.buckets.clear()
                broken = bytearray(packet)
                broken[rng.randrange(len(broken))] ^= 1 << rng.randrange(8)
                b.receive(bytes(broken), "x", 1.0)
        for _ in range(500):
            b.buckets.clear()
            b.receive(nearby.MAGIC + bytes([1, rng.randrange(8)]) + os.urandom(rng.randrange(400)), "x", 1.0)
        self.assertEqual(b.receive(b"x" * 2000, "x", 1.0), [])

    def test_one_address_is_rate_limited(self):
        a, b = node(), node("Kari")
        befriend(a, b)
        a.status("game", 0, "nds", "One")
        packet = a.presence_packet()
        heard = sum(len(b.receive(a.presence_packet(), "a", 1.0)) for _ in range(100))
        b.friends[a.key].seen = None
        self.assertLessEqual(heard, 1)
        self.assertLessEqual(len([i for i in range(100) if b.buckets["a"].take(1.0)]), 1)
        del packet

    def test_text_from_peers_is_strict(self):
        self.assertIsNone(nearby.read_text(b"\xff", 24))
        self.assertIsNone(nearby.read_text("a\tb".encode(), 24))
        self.assertIsNone(nearby.read_text(b"x" * 25, 24))
        self.assertEqual(nearby.clean_text("a\tb\nc\x00d", 24), "a b cd")
        self.assertEqual(len(nearby.clean_text("å" * 30, 24).encode()), 24)

    def test_commands(self):
        p = nearby.parse_command
        self.assertEqual(p("ME\t3\t1\tOla"), ("ME", 3, 1, "Ola"))
        self.assertEqual(
            p("STATUS\tgame\tnds\tMario Kart DS"), ("STATUS", "game", 0, "nds", "Mario Kart DS", "", False)
        )
        self.assertEqual(
            p("STATUS\tgame\tnds\tMario Kart DS\tAMCE-1A2B\t1"),
            ("STATUS", "game", 0, "nds", "Mario Kart DS", "AMCE-1A2B", True)
        )
        self.assertEqual(p("STATUS\tchat\t2"), ("STATUS", "chat", 2, "", "", "", False))
        self.assertIsNone(p("STATUS\tchat\t7"))
        self.assertIsNone(p("WAVE\tzz"))
        self.assertEqual(p("WAVE\t" + "00" * 32), ("WAVE", b"\0" * 32))
        self.assertEqual(p("YES\t" + "11" * 32), ("YES", b"\x11" * 32))
        self.assertEqual(p("LOOK"), ("LOOK",))
        self.assertIsNone(p("LOOK\tx"))
        self.assertIsNone(p("RM -RF"))

    def test_files(self):
        with tempfile.TemporaryDirectory() as folder:
            first = nearby.load_key(folder)
            self.assertEqual(nearby.load_key(folder), first)
            self.assertEqual(os.stat(os.path.join(folder, "key")).st_mode & 0o777, 0o600)
            key, presence = os.urandom(32), os.urandom(32)
            Path(folder, "friends.tsv").write_text(
                "%s\t%s\t4\t2026-11-29\tKari\nbroken\n%s\tzz\t1\tx\ty\n" % (key.hex(), presence.hex(), key.hex())
            )
            self.assertEqual(nearby.load_friends(folder), [(key, presence, 4, "Kari")])


def free_port():
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    probe.bind(("127.0.0.1", 0))
    port = probe.getsockname()[1]
    probe.close()
    return port


class Helper:
    def __init__(self, folder, port, peer):
        self.process = subprocess.Popen(
            [
                sys.executable, "-B",
                str(ROOT / "runtime/nearby.py"), "--folder", folder, "--port",
                str(port), "--pictochat-port", "0", "--bind", "127.0.0.1", "--targets",
                "127.0.0.1:%d" % peer
            ],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1
        )
        self.lines, self.partial = [], b""

    def command(self, line):
        self.process.stdin.write(line + "\n")
        self.process.stdin.flush()

    def wait_for(self, prefix, seconds=8.0):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            for line in self.lines:
                if line.startswith(prefix):
                    self.lines.remove(line)
                    return line
            ready, _, _ = select.select([self.process.stdout.fileno()], [], [], .1)
            if ready:
                chunk = os.read(self.process.stdout.fileno(), 65536)
                if not chunk: break
                self.partial += chunk
                while b"\n" in self.partial:
                    line, self.partial = self.partial.split(b"\n", 1)
                    self.lines.append(line.decode("utf-8"))
        raise AssertionError("no %r; heard %r" % (prefix, self.lines))

    def close(self):
        try:
            self.command("QUIT")
        except (BrokenPipeError, ValueError):
            pass
        try:
            self.process.wait(5)
        except subprocess.TimeoutExpired:
            self.process.kill()
        for stream in (self.process.stdin, self.process.stdout, self.process.stderr):
            stream.close()


@unittest.skipUnless(crypto.available(), "needs OpenSSL 3")
class TwoHelpersTest(unittest.TestCase):
    def test_befriend_then_see_each_other_and_wave(self):
        with tempfile.TemporaryDirectory() as one, tempfile.TemporaryDirectory() as two:
            pa, pb = free_port(), free_port()
            a, b = Helper(one, pa, pb), Helper(two, pb, pa)
            try:
                key_a = a.wait_for("READY").split("\t")[1]
                key_b = b.wait_for("READY").split("\t")[1]
                a.command("ME\t3\t1\tOla")
                b.command("ME\t9\t1\tKari")
                a.command("LOOK")
                row = a.wait_for("FOUND\t" + key_b).split("\t")
                self.assertEqual((row[2], row[4], row[5]), ("9", "-", "Kari"))
                a.command("YES\t" + key_b)
                asked = b.wait_for("ASKED\t").split("\t")
                self.assertEqual((asked[1], asked[3], asked[4]), (key_a, row[3], "Ola"))
                b.command("YES\t" + key_a)
                self.assertTrue(a.wait_for("FRIEND\t").startswith("FRIEND\t" + key_b))
                self.assertTrue(b.wait_for("FRIEND\t").startswith("FRIEND\t" + key_a))
                b.command("STATUS\tgame\tnds\tMario Kart DS")
                self.assertEqual(
                    a.wait_for("HERE\t%s\t9\tgame" % key_b),
                    "HERE\t%s\t9\tgame\t0\tnds\tKari\tMario Kart DS\t\t0" % key_b
                )
                a.command("WAVE\t" + key_b)
                self.assertEqual(b.wait_for("WAVED"), "WAVED\t" + key_a)
            finally:
                a.close()
                b.close()


class LauncherModelTest(unittest.TestCase):
    def test_the_model(self):
        """src/launcher/nearby.hpp under sanitizers (tests/nearby_test.cpp)."""
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "nearby_test"
            build = subprocess.run(
                [
                    "clang++", "-std=c++17", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", "-I" + str(ROOT / "src"),
                    str(ROOT / "tests/nearby_test.cpp"), "-o",
                    str(binary)
                ],
                capture_output=True,
                text=True
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(binary), tmp], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("nearby: ok", run.stdout)


if __name__ == "__main__":
    unittest.main()
