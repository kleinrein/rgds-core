#!/usr/bin/env python3
"""Nearby: RG DSes on the same network noticing each other (docs/NEARBY_PLAN.md, phase 1).

The launcher runs as root and must not parse packets from a network, so this helper does, as pictochat_net.py
does: it binds its sockets, reads its keys, drops root, and from then on hands the launcher only checked,
structured events.

Who sees what:
- A friend (befriended by both pressing Befriend and comparing a four-digit code) sees your name, colour and what
  you are doing. Your presence is sealed with a secret only your friends hold, under an id that changes with every
  packet, so a stranger can neither read it nor follow your handheld from one packet to the next.
- With visibility Everyone a stranger also sees your name and colour (never what you are doing).
- Otherwise a stranger only counts you: "2 others nearby".
- PictoChat rooms: the helper listens to PictoChat's own hellos (port 49320) and counts who is in each room.

Files (in --folder, read before root is dropped; the launcher writes friends.tsv afterwards):
    key           64 bytes: the Ed25519 secret, then the presence secret; made on the first start
    friends.tsv   <sign key hex> TAB <presence secret hex> TAB <colour> TAB <since> TAB <name>

Launcher -> helper, one command per line on stdin (fields TAB-separated):
    ME <colour 0-15> <visibility 1-2> <name>       who we are; visibility 1 Friends, 2 Everyone
    STATUS home | STATUS game <system> <title> | STATUS chat <room 0-3> | STATUS away
    BEFRIEND | ACCEPT | CANCEL                      a befriend window of 30 s, its answer
    WAVE <sign key hex>    FORGET <sign key hex>    QUIT
Helper -> launcher, one event per line on stdout (fields TAB-separated):
    READY <my sign key>   ONLINE <ip> | OFFLINE
    HERE <key> <colour> <doing> <room> <system> <name> <title>     a friend is here, or changed what they do
    GONE <key>            OTHERS <count> [<colour> <name>]...      strangers: counted, named only if they allow it
    ROOMS <a> <b> <c> <d> PictoChat people per room
    BUMP <key> <colour> <name> <code>   BUMP_MANY   BUMP_END       the befriend window
    FRIEND <key> <presence hex> <colour> <name>                    both said yes: the launcher stores it
    WAVED <key>
"""
import argparse
import collections
import os
import selectors
import socket
import struct
import sys
import time

import nearby_crypto as crypto
import pictochat_net

MAGIC = b"RGNB"
VERSION = 1
PRESENCE, PUBLIC, BUMP, CONFIRM, WAVE = 1, 2, 3, 4, 5
PORT = 49330  # docs/NEARBY_PLAN.md section 12: Nearby has 49330-49339
PICTOCHAT_PORT = pictochat_net.PORT
MAX_DATAGRAM = 700
NAME_BYTES = 24
TITLE_BYTES = 64
SYSTEM_BYTES = 12
MAX_FRIENDS = 64
EVERY = 3.0  # presence
JITTER = 0.6
GONE_AFTER = 10.0
BUMP_EVERY = 1.0
BUMP_WINDOW = 30.0
BUMP_FRESH = 4.0  # a bump not heard for this long is no longer a candidate
WAVE_GAP = 4.0  # a wave to the same friend, at most this often
WAVE_SEEN = 64
BUCKET_BURST, BUCKET_RATE = 12.0, 4.0  # datagrams from one address: a burst, then four a second
DOING = ("home", "game", "chat", "away")
SYSTEM_OK = set("abcdefghijklmnopqrstuvwxyz0123456789_-")


# -- text ------------------------------------------------------------------------------------------------------
def clean_text(text, limit):
    """Printable, on one line, without tabs, at most `limit` UTF-8 bytes; empty if nothing is left."""
    out = " ".join("".join(
        " " if c in "\t\n\r" else c for c in text
        if not (ord(c) < 0x20 or ord(c) == 0x7f or 0x80 <= ord(c) < 0xa0 or 0xd800 <= ord(c) <= 0xdfff)
        or c in "\t\n\r"
    ).split())
    while len(out.encode("utf-8")) > limit:
        out = out[:-1]
    return out


def read_text(raw, limit):
    """A string from a peer: valid UTF-8, printable, at most `limit` bytes. None if it is not."""
    if len(raw) > limit: return None
    if not raw: return ""
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError:
        return None
    if any(ord(c) < 0x20 or ord(c) == 0x7f or 0x80 <= ord(c) < 0xa0 or 0xd800 <= ord(c) <= 0xdfff for c in text):
        return None
    return " ".join(text.split())


def put(raw):
    return bytes([len(raw)]) + raw


def take(data, at):
    """(bytes, next offset) for one length-prefixed field, or (None, at)."""
    if at >= len(data): return None, at
    length = data[at]
    end = at + 1 + length
    return (data[at + 1:end], end) if end <= len(data) else (None, at)


def code_for(a, b):
    """The four digits both sides show while befriending: from both one-time keys, in an order both agree on."""
    first, second = sorted((a, b))
    return "%04d" % (int.from_bytes(crypto.mac(b"rgds-nearby-code", first, second)[:4], "big") % 10000)


class Bucket(pictochat_net.Bucket):
    def __init__(self):
        super().__init__()
        self.tokens = BUCKET_BURST

    def take(self, now):
        if self.at is not None:
            self.tokens = min(BUCKET_BURST, self.tokens + max(0.0, now - self.at) * BUCKET_RATE)
        self.at = now
        if self.tokens >= 1:
            self.tokens -= 1
            return True
        return False


# -- the protocol, free of sockets so it can be tested with plain bytes ----------------------------------------
class Friend:
    __slots__ = ("key", "presence", "colour", "name", "seen", "doing", "room", "system", "title", "address",
                 "waved_at")

    def __init__(self, key, presence, colour, name):
        self.key, self.presence, self.colour, self.name = key, presence, colour, name
        self.seen = None
        self.doing, self.room, self.system, self.title = "home", 0, "", ""
        self.address = None
        self.waved_at = -100.0


class Node:
    def __init__(self, secret, presence, friends=(), sender=None):
        self.secret, self.presence = secret, presence
        self.key = crypto.sign_public(secret)
        self.colour, self.visibility, self.name = 0, 1, "RG DS"
        self.doing, self.room, self.system, self.title = "home", 0, "", ""
        self.friends = collections.OrderedDict()
        for key, secret_of, colour, name in friends:
            if len(self.friends) < MAX_FRIENDS and key != self.key:
                self.friends[key] = Friend(key, secret_of, colour, name)
        self.others = {}  # address -> [last seen, colour or None, name or None]
        self.others_said = None
        self.buckets = {}
        self.last_presence = None
        self.bump = None  # [until, one-time secret, one-time public, last sent, accepted]
        self.candidates = {}  # one-time public -> [sign key, colour, name, seen, address]
        self.bump_said = None
        self.confirmed = {}  # one-time public -> (presence, colour, name) of theirs, once they confirmed
        self.waves_seen = collections.OrderedDict()
        self.pictochat = pictochat_net.Node()
        self.rooms_said = None

    # -- what we say ------------------------------------------------------------------------------------------
    def me(self, colour, visibility, name):
        self.colour = max(0, min(15, colour))
        self.visibility = 2 if visibility == 2 else 1
        self.name = clean_text(name, NAME_BYTES) or "RG DS"
        self.last_presence = None

    def status(self, doing, room=0, system="", title=""):
        self.doing = doing if doing in DOING else "home"
        self.room = room if doing == "chat" else 0
        self.system = system if doing == "game" else ""
        self.title = clean_text(title, TITLE_BYTES) if doing == "game" else ""
        self.last_presence = None

    def record(self):
        """What a friend reads: who we are and what we do, signed by our key."""
        body = (
            self.key + bytes([self.colour, DOING.index(self.doing), self.room]) + put(self.name.encode()) +
            put(self.system.encode()) + put(self.title.encode())
        )
        return body + crypto.sign(self.secret, b"rgnb-presence" + body)

    def presence_packet(self):
        nonce = os.urandom(8)
        rid = crypto.mac(self.presence, b"rid", nonce)[:8]
        sealed = crypto.seal(self.presence, nonce, self.record())
        return MAGIC + bytes([VERSION, PRESENCE]) + rid + nonce + sealed

    def public_packet(self):
        body = self.key + bytes([self.colour]) + put(self.name.encode())
        return MAGIC + bytes([VERSION, PUBLIC]) + body + crypto.sign(self.secret, b"rgnb-public" + body)

    def bump_packet(self):
        _until, _secret, public, _sent, _accepted = self.bump
        body = public + self.key + bytes([self.colour]) + put(self.name.encode())
        return MAGIC + bytes([VERSION, BUMP]) + body + crypto.sign(self.secret, b"rgnb-bump" + body)

    def confirm_packet(self, their_public):
        _until, secret, public, _sent, _accepted = self.bump
        shared = crypto.agree(secret, their_public)
        if shared is None: return None
        inner = self.key + self.presence + bytes([self.colour]) + put(self.name.encode())
        inner += crypto.sign(self.secret, b"rgnb-confirm" + their_public + public + inner)
        nonce = os.urandom(8)
        sealed = crypto.seal(crypto.mac(shared, b"rgnb-confirm", public), nonce, inner)
        return MAGIC + bytes([VERSION, CONFIRM]) + their_public + public + nonce + sealed

    def wave_packet(self, friend):
        nonce = os.urandom(8)
        rid = crypto.mac(self.presence, b"rid", nonce)[:8]
        inner = friend.key[:8]
        inner += crypto.sign(self.secret, b"rgnb-wave" + nonce + inner)
        return MAGIC + bytes([VERSION, WAVE]) + rid + nonce + crypto.seal(self.presence, nonce, inner)

    def start_bump(self, now):
        secret = os.urandom(32)
        self.bump = [now + BUMP_WINDOW, secret, crypto.agree_public(secret), None, False]
        self.candidates.clear()
        self.confirmed.clear()
        self.bump_said = None

    def end_bump(self):
        self.bump = None
        self.candidates.clear()
        self.confirmed.clear()
        self.bump_said = None

    def candidate(self, now):
        fresh = [(k, c) for k, c in self.candidates.items() if now - c[3] <= BUMP_FRESH and c[0] not in self.friends]
        return fresh

    def accept(self, now):
        """(packets, events) for our yes: a confirm to the one candidate, and a friend if they said yes already."""
        if self.bump is None: return [], []
        fresh = self.candidate(now)
        if len(fresh) != 1: return [], []
        self.bump[4] = True
        packet = self.confirm_packet(fresh[0][0])
        events = self._maybe_friend(fresh[0][0])
        return ([packet] * 3 if packet else []), events  # three times: the other side may finish on this one

    def _maybe_friend(self, their_public):
        if self.bump is None or not self.bump[4] or their_public not in self.confirmed: return []
        sign_key, colour, name = self.candidates[their_public][:3]
        presence = self.confirmed[their_public]
        events = []
        if sign_key not in self.friends and len(self.friends) < MAX_FRIENDS:
            self.friends[sign_key] = Friend(sign_key, presence, colour, name)
            events.append("FRIEND\t%s\t%s\t%d\t%s" % (sign_key.hex(), presence.hex(), colour, name))
        self.end_bump()
        events.append("BUMP_END")
        return events

    def wave(self, key, now):
        friend = self.friends.get(key)
        if friend is None or now - friend.waved_at < WAVE_GAP: return [], None
        friend.waved_at = now
        packet = self.wave_packet(friend)
        return [packet, packet], friend.address

    def forget(self, key):
        if self.friends.pop(key, None) is not None: return ["GONE\t" + key.hex()]
        return []

    def tick(self, now):
        """Datagrams due now, and events for what changed with time."""
        out, events = [], []
        if self.last_presence is None or now - self.last_presence >= EVERY:
            self.last_presence = now + (os.urandom(1)[0] / 255.0 - 0.5) * JITTER
            out.append(self.presence_packet())
            if self.visibility == 2: out.append(self.public_packet())
        if self.bump is not None:
            if now > self.bump[0]:
                self.end_bump()
                events.append("BUMP_END")
            else:
                if self.bump[3] is None or now - self.bump[3] >= BUMP_EVERY:
                    self.bump[3] = now
                    out.append(self.bump_packet())
                    if self.bump[4]:
                        fresh = self.candidate(now)
                        if len(fresh) == 1:
                            packet = self.confirm_packet(fresh[0][0])
                            if packet: out.append(packet)
                events += self._bump_events(now)
        for friend in self.friends.values():
            if friend.seen is not None and now - friend.seen > GONE_AFTER:
                friend.seen = None
                friend.address = None
                events.append("GONE\t" + friend.key.hex())
        for address in [a for a, o in self.others.items() if now - o[0] > GONE_AFTER]:
            del self.others[address]
        events += self._others_event()
        for address in [a for a, b in self.buckets.items() if b.at is not None and now - b.at > 60]:
            del self.buckets[address]
        _out, _events = self.pictochat.tick(now)
        events += self._rooms_event()
        return out, events

    def _bump_events(self, now):
        fresh = self.candidate(now)
        if len(fresh) == 1:
            public, (key, colour, name, _seen, _address) = fresh[0]
            said = "BUMP\t%s\t%d\t%s\t%s" % (key.hex(), colour, name, code_for(public, self.bump[2]))
        elif len(fresh) > 1:
            said = "BUMP_MANY"
        else:
            said = None
        if said == self.bump_said: return []
        self.bump_said = said
        return [said] if said else []

    def _others_event(self):
        named = sorted((o[2], o[1]) for o in self.others.values() if o[2] is not None)[:8]
        said = "OTHERS\t%d" % len(self.others) + "".join("\t%d\t%s" % (c, n) for n, c in named)
        if said == self.others_said: return []
        self.others_said = said
        return [said]

    def _rooms_event(self):
        counts = [0, 0, 0, 0]
        for user in self.pictochat.users.values():
            counts[user[0]] += 1
        said = "ROOMS\t%d\t%d\t%d\t%d" % tuple(counts)
        if said == self.rooms_said: return []
        self.rooms_said = said
        return [said]

    # -- what we hear -----------------------------------------------------------------------------------------
    def hear_pictochat(self, data, now):
        self.pictochat.receive(data, now)
        return self._rooms_event()

    def receive(self, data, address, now):
        """Events for one datagram from `address` (any hashable); anything malformed is silently ignored."""
        if len(data) < 6 or len(data) > MAX_DATAGRAM or data[:4] != MAGIC or data[4] != VERSION: return []
        if not self.buckets.setdefault(address, Bucket()).take(now): return []
        kind, body = data[5], data[6:]
        try:
            if kind == PRESENCE: return self._presence(body, address, now)
            if kind == PUBLIC: return self._public(body, address, now)
            if kind == BUMP: return self._bump(body, address, now)
            if kind == CONFIRM: return self._confirm(body, now)
            if kind == WAVE: return self._wave(body, now)
        except (IndexError, ValueError, struct.error):
            return []
        return []

    def _resolve(self, rid, nonce):
        for friend in self.friends.values():
            if crypto.mac(friend.presence, b"rid", nonce)[:8] == rid: return friend
        return None

    def _presence(self, body, address, now):
        if len(body) < 16 + 16: return []
        rid, nonce, sealed = body[:8], body[8:16], body[16:]
        if rid == crypto.mac(self.presence, b"rid", nonce)[:8]: return []  # our own
        friend = self._resolve(rid, nonce)
        if friend is None:
            self._other(address, now)
            return []
        record = crypto.unseal(friend.presence, nonce, sealed)
        if record is None or len(record) < 32 + 3 + 3 + 64: return []
        body, signature = record[:-64], record[-64:]
        if body[:32] != friend.key or not crypto.verify(friend.key, signature, b"rgnb-presence" + body): return []
        colour, doing, room = body[32], body[33], body[34]
        name, at = take(body, 35)
        system, at = take(body, at)
        title, at = take(body, at)
        if title is None or at != len(body) or colour > 15 or doing >= len(DOING) or room > 3: return []
        name, system, title = read_text(name, NAME_BYTES), read_text(system, SYSTEM_BYTES), read_text(
            title, TITLE_BYTES
        )
        if name is None or system is None or title is None or not set(system) <= SYSTEM_OK: return []
        self.others.pop(address, None)
        state = (colour, DOING[doing], room if DOING[doing] == "chat" else 0, system, title, name or friend.name)
        before = (friend.colour, friend.doing, friend.room, friend.system, friend.title, friend.name)
        arrived = friend.seen is None
        friend.seen, friend.address = now, address
        friend.colour, friend.doing, friend.room, friend.system, friend.title, friend.name = state
        if not arrived and state == before: return []
        return ["HERE\t%s\t%d\t%s\t%d\t%s\t%s\t%s" % (friend.key.hex(), colour, state[1], state[2], system,
                                                      state[5], title)]

    def _other(self, address, now, colour=None, name=None):
        entry = self.others.get(address)
        if entry is None:
            if len(self.others) >= 64: return
            entry = self.others[address] = [now, None, None]
        entry[0] = now
        if name is not None: entry[1], entry[2] = colour, name

    def _public(self, body, address, now):
        if len(body) < 32 + 2 + 64: return []
        signed, signature = body[:-64], body[-64:]
        key, colour = signed[:32], signed[32]
        name, at = take(signed, 33)
        if name is None or at != len(signed) or colour > 15 or key == self.key: return []
        if key in self.friends: return []  # a friend's sealed presence says more
        name = read_text(name, NAME_BYTES)
        if not name or not crypto.verify(key, signature, b"rgnb-public" + signed): return []
        self._other(address, now, colour, name)
        return self._others_event()

    def _bump(self, body, address, now):
        if self.bump is None or len(body) < 32 + 32 + 2 + 64: return []
        signed, signature = body[:-64], body[-64:]
        public, key, colour = signed[:32], signed[32:64], signed[64]
        name, at = take(signed, 65)
        if name is None or at != len(signed) or colour > 15 or key == self.key or public == self.bump[2]: return []
        name = read_text(name, NAME_BYTES)
        if not name or not crypto.verify(key, signature, b"rgnb-bump" + signed): return []
        known = self.candidates.get(public)
        if known is None and len(self.candidates) >= 8: return []
        self.candidates[public] = [key, colour, name, now, address]
        return self._bump_events(now)

    def _confirm(self, body, now):
        if self.bump is None or len(body) < 32 + 32 + 8 + 16: return []
        to, their_public, nonce, sealed = body[:32], body[32:64], body[64:72], body[72:]
        if to != self.bump[2] or their_public not in self.candidates: return []
        shared = crypto.agree(self.bump[1], their_public)
        if shared is None: return []
        inner = crypto.unseal(crypto.mac(shared, b"rgnb-confirm", their_public), nonce, sealed)
        if inner is None or len(inner) < 32 + 32 + 2 + 64: return []
        signed, signature = inner[:-64], inner[-64:]
        key, presence, colour = signed[:32], signed[32:64], signed[64]
        name, at = take(signed, 65)
        if name is None or at != len(signed) or colour > 15: return []
        if key != self.candidates[their_public][0]: return []
        if not crypto.verify(key, signature, b"rgnb-confirm" + to + their_public + signed): return []
        self.confirmed[their_public] = presence
        return self._maybe_friend(their_public)

    def _wave(self, body, now):
        if len(body) < 16 + 16: return []
        rid, nonce, sealed = body[:8], body[8:16], body[16:]
        if nonce in self.waves_seen: return []
        friend = self._resolve(rid, nonce)
        if friend is None: return []
        inner = crypto.unseal(friend.presence, nonce, sealed)
        if inner is None or len(inner) != 8 + 64 or inner[:8] != self.key[:8]: return []
        if not crypto.verify(friend.key, inner[8:], b"rgnb-wave" + nonce + inner[:8]): return []
        self.waves_seen[nonce] = now
        while len(self.waves_seen) > WAVE_SEEN:
            self.waves_seen.popitem(last=False)
        return ["WAVED\t" + friend.key.hex()]


# -- files -----------------------------------------------------------------------------------------------------
def load_key(folder):
    """(sign secret, presence secret), made and written on the first start."""
    path = os.path.join(folder, "key")
    try:
        with open(path, "rb") as stream:
            raw = stream.read(65)
        if len(raw) == 64: return raw[:32], raw[32:]
    except OSError:
        pass
    raw = os.urandom(64)
    os.makedirs(folder, exist_ok=True)
    pending = path + ".pending"
    fd = os.open(pending, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    try:
        os.write(fd, raw)
        os.fsync(fd)
    finally:
        os.close(fd)
    os.replace(pending, path)
    return raw[:32], raw[32:]


def load_friends(folder):
    found = []
    try:
        with open(os.path.join(folder, "friends.tsv"), encoding="utf-8", errors="replace") as stream:
            lines = stream.read(1 << 20).splitlines()
    except OSError:
        return found
    for line in lines:
        parts = line.split("\t")
        if len(parts) < 5: continue
        try:
            key, presence, colour = bytes.fromhex(parts[0]), bytes.fromhex(parts[1]), int(parts[2])
        except ValueError:
            continue
        name = read_text(parts[4].encode("utf-8"), NAME_BYTES)
        if len(key) == 32 and len(presence) == 32 and 0 <= colour <= 15 and name is not None:
            found.append((key, presence, colour, name or "RG DS"))
    return found[:MAX_FRIENDS]


# -- the launcher's commands -----------------------------------------------------------------------------------
def parse_command(line):
    parts = line.rstrip("\n").split("\t")
    head = parts[0]
    try:
        if head == "ME" and len(parts) == 4:
            return ("ME", int(parts[1]), int(parts[2]), parts[3])
        if head == "STATUS" and len(parts) >= 2:
            if parts[1] in ("home", "away") and len(parts) == 2: return ("STATUS", parts[1], 0, "", "")
            if parts[1] == "chat" and len(parts) == 3 and 0 <= int(parts[2]) <= 3:
                return ("STATUS", "chat", int(parts[2]), "", "")
            if parts[1] == "game" and len(parts) == 4:
                system = parts[2][:SYSTEM_BYTES].lower()
                return ("STATUS", "game", 0, system if set(system) <= SYSTEM_OK else "", parts[3])
            return None
        if head in ("BEFRIEND", "ACCEPT", "CANCEL", "QUIT") and len(parts) == 1:
            return (head, )
        if head in ("WAVE", "FORGET") and len(parts) == 2:
            key = bytes.fromhex(parts[1])
            return (head, key) if len(key) == 32 else None
    except ValueError:
        return None
    return None


def say(line):
    sys.stdout.write(line + "\n")
    sys.stdout.flush()


def bind_udp(address, port):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    if hasattr(socket, "SO_REUSEPORT"):
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    sock.bind((address, port))
    sock.setblocking(False)
    return sock


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--folder", required=True, help="this profile's Nearby folder")
    parser.add_argument("--port", type=int, default=PORT)
    parser.add_argument("--pictochat-port", type=int, default=PICTOCHAT_PORT)
    parser.add_argument("--targets", default="", help="host:port,... instead of broadcasting (testing)")
    parser.add_argument("--bind", default="0.0.0.0")
    args = parser.parse_args(argv)
    if not crypto.available():
        say("FAILED\tno libcrypto")
        return 1
    secret, presence = load_key(args.folder)
    node = Node(secret, presence, load_friends(args.folder))
    targets = [(t.rsplit(":", 1)[0], int(t.rsplit(":", 1)[1])) for t in args.targets.split(",") if t]
    sock = bind_udp(args.bind, args.port)
    try:
        chat = bind_udp(args.bind, args.pictochat_port) if args.pictochat_port else None
    except OSError:
        chat = None  # PictoChat counts are a nicety
    pictochat_net.drop_privileges()
    selector = selectors.DefaultSelector()
    selector.register(sock, selectors.EVENT_READ, "net")
    if chat is not None: selector.register(chat, selectors.EVENT_READ, "chat")
    os.set_blocking(sys.stdin.fileno(), False)
    selector.register(sys.stdin, selectors.EVENT_READ, "cmd")
    addresses, scanned, online = [], -10.0, None
    stdin_buffer = ""

    def broadcast(packets):
        for packet in packets:
            for target in (
                targets or [(b, args.port) for _ip, b in addresses] +
                ([("255.255.255.255", args.port)] if addresses else [])
            ):
                try:
                    sock.sendto(packet, target)
                except OSError:
                    pass

    def unicast(packets, address):
        if address is None or targets: return broadcast(packets)
        for packet in packets:
            try:
                sock.sendto(packet, (address, args.port))
            except OSError:
                pass

    say("READY\t" + node.key.hex())
    running = True
    while running:
        now = time.monotonic()
        if not targets and now - scanned >= 3:
            scanned = now
            addresses = pictochat_net.interface_broadcasts()
            state = addresses[0][0] if addresses else None
            if state != online:
                online = state
                say("ONLINE\t" + state if state else "OFFLINE")
        if targets and online is None:
            online = "test"
            say("ONLINE\ttest")
        out, events = node.tick(now)
        if online: broadcast(out)
        for event in events:
            say(event)
        for key, _mask in selector.select(timeout=0.25):
            if key.data in ("net", "chat"):
                source = sock if key.data == "net" else chat
                for _ in range(64):
                    try:
                        data, address = source.recvfrom(2048)
                    except (BlockingIOError, InterruptedError, OSError):
                        break
                    now = time.monotonic()
                    if key.data == "chat": events = node.hear_pictochat(data, now)
                    else: events = node.receive(data, address[0] if not targets else address, now)
                    for event in events:
                        say(event)
                continue
            try:
                chunk = os.read(sys.stdin.fileno(), 65536)
            except (BlockingIOError, InterruptedError):
                continue
            if not chunk:
                running = False
                break
            stdin_buffer += chunk.decode("utf-8", "replace")
            if len(stdin_buffer) > 65536 and "\n" not in stdin_buffer: stdin_buffer = ""
            while "\n" in stdin_buffer:
                line, stdin_buffer = stdin_buffer.split("\n", 1)
                command = parse_command(line)
                if command is None: continue
                now = time.monotonic()
                head = command[0]
                if head == "ME":
                    node.me(command[1], command[2], command[3])
                elif head == "STATUS":
                    node.status(command[1], command[2], command[3], command[4])
                elif head == "BEFRIEND":
                    node.start_bump(now)
                elif head == "ACCEPT":
                    packets, events = node.accept(now)
                    broadcast(packets)
                    for event in events:
                        say(event)
                elif head == "CANCEL":
                    if node.bump is not None:
                        node.end_bump()
                        say("BUMP_END")
                elif head == "WAVE":
                    packets, address = node.wave(command[1], now)
                    unicast(packets, address)
                elif head == "FORGET":
                    for event in node.forget(command[1]):
                        say(event)
                else:
                    running = False
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (BrokenPipeError, KeyboardInterrupt):
        sys.exit(0)
