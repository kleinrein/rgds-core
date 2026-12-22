#!/usr/bin/env python3
"""Nearby: RG DSes on the same network noticing each other (docs/NETWORK.md#nearby).

The launcher runs as root and must not parse packets from a network, so this helper does, as pictochat_net.py
does: it binds its sockets, reads its keys, drops root, and from then on hands the launcher only checked,
structured events.

Who sees what:
- A friend (befriended by picking each other, below) sees your name, colour and what you are doing. Your presence
  is sealed with a secret only your friends hold, under an id that changes with every packet, so a stranger can
  neither read it nor follow your handheld from one packet to the next.
- With visibility Everyone a stranger also sees your name and colour (never what you are doing).
- Otherwise a stranger only counts you: "2 others nearby".
- Someone looking for friends (their Nearby sheet open) on the same network sees your name and colour, so they can
  pick you. Nothing else, and nothing happens on your side until they do.
- PictoChat rooms: the helper listens to PictoChat's own hellos (port 49320) and counts who is in each room.

Befriending: a handheld that LOOKs says so once a second with a one-time X25519 key; every handheld with Nearby on
answers it with a one-time key of its own, straight back. The looker lists who answered (FOUND) and the player picks
one (YES): a CONFIRM sealed under the two one-time keys' shared secret, with the sign key and presence secret. The
picked handheld asks its player (ASKED); their YES sends the same back and both store the friend. NO answers no.
Both screens can show the same four digits (from both one-time keys) for anyone who wants to check.

Files (in --folder, read before root is dropped; the launcher writes friends.tsv afterwards):
    key           64 bytes: the Ed25519 secret, then the presence secret; made on the first start
    friends.tsv   <sign key hex> TAB <presence secret hex> TAB <colour> TAB <since> TAB <name>

Launcher -> helper, one command per line on stdin (fields TAB-separated):
    ME <colour 0-15> <visibility 1-2> <name>       who we are; visibility 1 Friends, 2 Everyone
    STATUS home | STATUS game <system> <title> [<game id> <together 0|1>] | STATUS chat <room 0-3> | STATUS away
                           game id: what Join matches (a DS game's code and header CRC, "AMCE-1A2B");
                           together 1: the game runs with local wireless on, so a friend can Join
    LOOK | STOP            looking for handhelds to befriend (for 60 s after the last LOOK), or no longer
    YES <sign key hex>     befriend that one (or say yes to its request)    NO <sign key hex>  not now
    WAVE <sign key hex>    FORGET <sign key hex>    QUIT
    PLAY <sign key hex> <invite|yes|no|missing|cancel> <game id> <title>   play a game together, with a friend
Helper -> launcher, one event per line on stdout (fields TAB-separated):
    READY <my sign key>   ONLINE <ip> | OFFLINE
    HERE <key> <colour> <doing> <room> <system> <name> <title> <game id> <together>   a friend is here, or changed
    GONE <key>            OTHERS <count> [<colour> <name>]...      strangers: counted, named only if they allow it
    ROOMS <a> <b> <c> <d> PictoChat people per room
    FOUND [<key> <colour> <code> <state> <name>]...   handhelds to befriend, whenever the list changes; state is
                          - (none yet), a (we asked, waiting), i (they ask us), n (they said not now)
    ASKED <key> <colour> <code> <name>                 someone picked us: YES or NO answers
    DECLINED <key>        FRIEND <key> <presence hex> <colour> <name>   (both said yes: the launcher stores it)
    WAVED <key>
    PLAY <key> <invite|yes|no|missing|cancel> <game id> <title>        a friend asks us to play, or answers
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
VERSION = 2  # 2: befriending by picking (LOOK/answer/YES), not by two people pressing at once
PRESENCE, PUBLIC, BUMP, CONFIRM, WAVE, NO, PLAY = 1, 2, 3, 4, 5, 6, 7
PLAY_OPS = ("invite", "yes", "no", "missing", "cancel")
PORT = 49330  # docs/NETWORK.md#shared-radio-rules: Nearby has 49330-49339
PICTOCHAT_PORT = pictochat_net.PORT
MAX_DATAGRAM = 700
NAME_BYTES = 24
TITLE_BYTES = 64
SYSTEM_BYTES = 12
GAME_BYTES = 16
GAME_OK = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-")
MAX_FRIENDS = 64
EVERY = 3.0  # presence
JITTER = 0.6
GONE_AFTER = 10.0
BUMP_EVERY = 1.0  # a looker says so this often
LOOK_WINDOW = 60.0  # looking lasts this long after the last LOOK
ANSWER_WINDOW = 20.0  # an answering handheld keeps its one-time key this long after the last looker
EXCHANGE_WINDOW = 45.0  # after a yes, the other side has this long to answer
BUMP_FRESH = 4.0  # a handheld not heard for this long leaves the list (unless a yes is pending)
MAX_CANDIDATES = 16
MAX_FOUND = 8
WAVE_GAP = 4.0  # a wave to the same friend, at most this often
PLAY_GAP = 0.5  # play messages to the same friend, at most this often (each is sent twice)
WAVE_SEEN = 64
BUCKET_BURST, BUCKET_RATE = 12.0, 4.0  # datagrams from one address: a burst, then four a second
DOING = ("home", "game", "chat", "away")
SYSTEM_OK = set("abcdefghijklmnopqrstuvwxyz0123456789_-")


# -- text ------------------------------------------------------------------------------------------------------
def clean_text(text, limit):
    """Printable, on one line, without tabs, at most `limit` UTF-8 bytes; empty if nothing is left."""
    out = " ".join(
        "".join(
            " " if c in "\t\n\r" else c for c in text
            if not (ord(c) < 0x20 or ord(c) == 0x7f or 0x80 <= ord(c) < 0xa0 or 0xd800 <= ord(c) <= 0xdfff)
            or c in "\t\n\r"
        ).split()
    )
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
    __slots__ = (
        "key", "presence", "colour", "name", "seen", "doing", "room", "system", "title", "game", "together", "address",
        "waved_at", "played_at"
    )

    def __init__(self, key, presence, colour, name):
        self.key, self.presence, self.colour, self.name = key, presence, colour, name
        self.seen = None
        self.doing, self.room, self.system, self.title = "home", 0, "", ""
        self.game, self.together = "", False
        self.address = None
        self.waved_at = -100.0
        self.played_at = -100.0


class Candidate:
    """A handheld heard while befriending, under its one-time key."""
    __slots__ = (
        "key", "colour", "name", "seen", "address", "answered_at", "sent_at", "mine", "theirs", "declined", "friend"
    )

    def __init__(self, key, colour, name):
        self.key, self.colour, self.name = key, colour, name
        self.seen, self.address = None, None
        self.answered_at = self.sent_at = -100.0
        self.mine = False  # we said yes
        self.theirs = None  # their presence secret, once they said yes
        self.declined = False  # they said not now
        self.friend = False


class Session:
    """One befriending: our one-time key, whether we are looking, and who we heard."""
    def __init__(self, now):
        self.secret = os.urandom(32)
        self.public = crypto.agree_public(self.secret)
        self.looking = False
        self.until = now
        self.last_sent = None
        self.candidates = {}  # their one-time public -> Candidate

    def pending(self):
        return any((c.mine or c.theirs is not None) and not c.friend for c in self.candidates.values())


class Node:
    def __init__(self, secret, presence, friends=(), sender=None):
        self.secret, self.presence = secret, presence
        self.key = crypto.sign_public(secret)
        self.colour, self.visibility, self.name = 0, 1, "RG DS"
        self.doing, self.room, self.system, self.title = "home", 0, "", ""
        self.game, self.together = "", False
        self.friends = collections.OrderedDict()
        for key, secret_of, colour, name in friends:
            if len(self.friends) < MAX_FRIENDS and key != self.key:
                self.friends[key] = Friend(key, secret_of, colour, name)
        self.others = {}  # address -> [last seen, colour or None, name or None]
        self.others_said = None
        self.buckets = {}
        self.last_presence = None
        self.session = None  # befriending (Session), while looking or answering
        self.found_said = "FOUND"  # an empty list, until someone is found
        self.outbox = []  # (datagram, address) answers to send, from receive()
        self.waves_seen = collections.OrderedDict()
        self.pictochat = pictochat_net.Node()
        self.rooms_said = None

    # -- what we say ------------------------------------------------------------------------------------------
    def me(self, colour, visibility, name):
        self.colour = max(0, min(15, colour))
        self.visibility = 2 if visibility == 2 else 1
        self.name = clean_text(name, NAME_BYTES) or "RG DS"
        self.last_presence = None

    def status(self, doing, room=0, system="", title="", game="", together=False):
        self.doing = doing if doing in DOING else "home"
        self.room = room if doing == "chat" else 0
        self.system = system if doing == "game" else ""
        self.title = clean_text(title, TITLE_BYTES) if doing == "game" else ""
        self.game = game if doing == "game" and len(game) <= GAME_BYTES and set(game) <= GAME_OK else ""
        self.together = bool(together and self.game)
        self.last_presence = None

    def record(self):
        """What a friend reads: who we are and what we do, signed by our key."""
        body = (
            self.key + bytes([self.colour, DOING.index(self.doing), self.room]) + put(self.name.encode()) +
            put(self.system.encode()) + put(self.title.encode()) + put(self.game.encode()) +
            bytes([1 if self.together else 0])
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

    def bump_packet(self, looking):
        body = bytes([1 if looking else 0]) + self.session.public + self.key + bytes([self.colour])
        body += put(self.name.encode())
        return MAGIC + bytes([VERSION, BUMP]) + body + crypto.sign(self.secret, b"rgnb-bump" + body)

    def confirm_packet(self, their_public):
        secret, public = self.session.secret, self.session.public
        shared = crypto.agree(secret, their_public)
        if shared is None: return None
        inner = self.key + self.presence + bytes([self.colour]) + put(self.name.encode())
        inner += crypto.sign(self.secret, b"rgnb-confirm" + their_public + public + inner)
        nonce = os.urandom(8)
        sealed = crypto.seal(crypto.mac(shared, b"rgnb-confirm", public), nonce, inner)
        return MAGIC + bytes([VERSION, CONFIRM]) + their_public + public + nonce + sealed

    def no_packet(self, their_public):
        body = their_public + self.session.public + self.key
        return MAGIC + bytes([VERSION, NO]) + body + crypto.sign(self.secret, b"rgnb-no" + body)

    def wave_packet(self, friend):
        nonce = os.urandom(8)
        rid = crypto.mac(self.presence, b"rid", nonce)[:8]
        inner = friend.key[:8]
        inner += crypto.sign(self.secret, b"rgnb-wave" + nonce + inner)
        return MAGIC + bytes([VERSION, WAVE]) + rid + nonce + crypto.seal(self.presence, nonce, inner)

    # -- befriending ------------------------------------------------------------------------------------------
    def _session_for(self, now):
        if self.session is None: self.session = Session(now)
        return self.session

    def look(self, now):
        """LOOK: say we are looking, once a second, for the next minute."""
        s = self._session_for(now)
        if not s.looking: s.last_sent = None
        s.looking = True
        s.until = max(s.until, now + LOOK_WINDOW)

    def stop(self, now):
        """STOP: no longer looking. A yes already given or received still gets its answer."""
        s = self.session
        if s is None: return []
        s.looking = False
        if not s.pending(): return self._end_session()
        s.until = min(s.until, now + EXCHANGE_WINDOW)  # the rest of the minute was for looking
        return self._found_event(now)

    def _end_session(self):
        self.session = None
        if self.found_said == "FOUND": return []
        self.found_said = "FOUND"
        return ["FOUND"]

    def _by_key(self, key, now):
        """The candidate with this sign key: one with a yes pending first, else the one heard last."""
        s = self.session
        if s is None: return None, None
        best = None
        for public, c in s.candidates.items():
            if c.key != key or c.friend: continue
            pending = c.mine or c.theirs is not None
            if not pending and now - c.seen > BUMP_FRESH: continue
            rank = (pending, c.seen)
            if best is None or rank > best[0]: best = (rank, public, c)
        return (best[1], best[2]) if best else (None, None)

    def yes(self, key, now):
        """YES: (datagrams to send as (packet, address), events). Befriends, or answers their request."""
        public, c = self._by_key(key, now)
        if c is None or key in self.friends: return [], []
        s = self.session
        c.mine, c.declined, c.sent_at = True, False, now
        s.until = max(s.until, now + EXCHANGE_WINDOW)
        packet = self.confirm_packet(public)
        events = self._maybe_friend(public) + self._found_event(now)
        return ([(packet, c.address)] * 3 if packet else []), events  # three: the other side may finish on this

    def no(self, key, now):
        """NO: not now (to their request), or taking back our own."""
        public, c = self._by_key(key, now)
        if c is None: return [], []
        c.mine, c.theirs = False, None
        packet = self.no_packet(public)
        return [(packet, c.address)] * 2, self._found_event(now)

    def _maybe_friend(self, public):
        c = self.session.candidates[public]
        if not c.mine or c.theirs is None or c.friend: return []
        c.friend = True
        if c.key in self.friends or len(self.friends) >= MAX_FRIENDS: return []
        self.friends[c.key] = Friend(c.key, c.theirs, c.colour, c.name)
        return ["FRIEND\t%s\t%s\t%d\t%s" % (c.key.hex(), c.theirs.hex(), c.colour, c.name)]

    def _found_event(self, now):
        """FOUND, when the list changed: while looking everyone who answered, else only requests to answer."""
        s = self.session
        best = {}
        if s is not None:
            for public, c in s.candidates.items():
                if c.friend or c.key in self.friends: continue
                pending = c.mine or c.theirs is not None
                if not pending and (now - c.seen > BUMP_FRESH or not s.looking): continue
                rank = (pending, c.seen)
                if c.key not in best or rank > best[c.key][0]: best[c.key] = (rank, public, c)
        rows = []
        for _rank, public, c in best.values():
            state = "a" if c.mine else "i" if c.theirs is not None else "n" if c.declined else "-"
            rows.append((c.name.lower(), c.key.hex(), c.colour, code_for(public, s.public), state, c.name))
        rows.sort()
        said = "FOUND" + "".join("\t%s\t%d\t%s\t%s\t%s" % row[1:] for row in rows[:MAX_FOUND])
        if said == self.found_said: return []
        self.found_said = said
        return [said]

    def play_packet(self, friend, op, game, title):
        """A play message for one friend: sealed under our presence secret, signed, addressed by key."""
        nonce = os.urandom(8)
        rid = crypto.mac(self.presence, b"rid", nonce)[:8]
        inner = friend.key[:8] + bytes([PLAY_OPS.index(op)]) + put(game.encode()) + put(title.encode())
        inner += crypto.sign(self.secret, b"rgnb-play" + nonce + inner)
        return MAGIC + bytes([VERSION, PLAY]) + rid + nonce + crypto.seal(self.presence, nonce, inner)

    def play(self, key, op, game, title, now):
        """PLAY: (datagrams, address) to ask a friend to play a game, or to answer them."""
        friend = self.friends.get(key)
        if friend is None or op not in PLAY_OPS or now - friend.played_at < PLAY_GAP: return [], None
        if len(game) > GAME_BYTES or not set(game) <= GAME_OK: return [], None
        friend.played_at = now
        packet = self.play_packet(friend, op, game, clean_text(title, TITLE_BYTES))
        return [packet, packet], friend.address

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
        s = self.session
        if s is not None:
            if now > s.until:
                events += self._end_session()
            else:
                if s.looking and (s.last_sent is None or now - s.last_sent >= BUMP_EVERY):
                    s.last_sent = now
                    out.append(self.bump_packet(True))
                # Our yes again, once a second, until their answer comes.
                for public, c in s.candidates.items():
                    if c.mine and c.theirs is None and not c.friend and now - c.sent_at >= BUMP_EVERY:
                        c.sent_at = now
                        packet = self.confirm_packet(public)
                        if packet: out.append((packet, c.address))
                events += self._found_event(now)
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
            if kind == CONFIRM: return self._confirm(body, address, now)
            if kind == NO: return self._no(body, now)
            if kind == WAVE: return self._wave(body, now)
            if kind == PLAY: return self._play(body, now)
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
        game, together = b"", 0
        if title is not None and at < len(body):  # the game and the together flag (absent from older helpers)
            game, at = take(body, at)
            together = body[at] if game is not None and at < len(body) else 2
            at += 1
        if title is None or game is None or together > 1 or at != len(body) or colour > 15 or doing >= len(DOING) \
                or room > 3:
            return []
        game = read_text(game, GAME_BYTES)
        if game is None or not set(game) <= GAME_OK: return []
        name, system, title = read_text(name, NAME_BYTES), read_text(system,
                                                                     SYSTEM_BYTES), read_text(title, TITLE_BYTES)
        if name is None or system is None or title is None or not set(system) <= SYSTEM_OK: return []
        self.others.pop(address, None)
        state = (
            colour, DOING[doing], room if DOING[doing] == "chat" else 0, system, title, name
            or friend.name, game, bool(together)
        )
        before = (
            friend.colour, friend.doing, friend.room, friend.system, friend.title, friend.name, friend.game,
            friend.together
        )
        arrived = friend.seen is None
        friend.seen, friend.address = now, address
        (
            friend.colour, friend.doing, friend.room, friend.system, friend.title, friend.name, friend.game,
            friend.together
        ) = state
        if not arrived and state == before: return []
        return [
            "HERE\t%s\t%d\t%s\t%d\t%s\t%s\t%s\t%s\t%d" %
            (friend.key.hex(), colour, state[1], state[2], system, state[5], title, game, int(state[7]))
        ]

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
        if len(body) < 1 + 32 + 32 + 2 + 64: return []
        signed, signature = body[:-64], body[-64:]
        looking, public, key, colour = signed[0], signed[1:33], signed[33:65], signed[65]
        name, at = take(signed, 66)
        if looking > 1 or name is None or at != len(signed) or colour > 15 or key == self.key: return []
        if key in self.friends: return []  # already friends
        s = self.session
        if s is not None and public == s.public: return []
        # An answer counts only while we look (or for someone a yes is pending with).
        if not looking and (s is None or (not s.looking and public not in s.candidates)): return []
        name = read_text(name, NAME_BYTES)
        if not name or not crypto.verify(key, signature, b"rgnb-bump" + signed): return []
        if s is None:
            s = self._session_for(now)
            s.until = now + ANSWER_WINDOW
        c = s.candidates.get(public)
        if c is None:
            if len(s.candidates) >= MAX_CANDIDATES:
                stale = [p for p, o in s.candidates.items() if not (o.mine or o.theirs is not None or o.friend)]
                if not stale: return []
                del s.candidates[min(stale, key=lambda p: s.candidates[p].seen)]
            c = s.candidates[public] = Candidate(key, colour, name)
        c.seen, c.address, c.colour, c.name = now, address, colour, name
        if looking:
            s.until = max(s.until, now + ANSWER_WINDOW)
            if not s.looking and now - c.answered_at >= BUMP_EVERY / 2:
                c.answered_at = now
                self.outbox.append((self.bump_packet(False), address))  # "here I am", straight back
        return self._found_event(now)

    def _confirm(self, body, address, now):
        s = self.session
        if s is None or len(body) < 32 + 32 + 8 + 16: return []
        to, their_public, nonce, sealed = body[:32], body[32:64], body[64:72], body[72:]
        c = s.candidates.get(their_public)
        if to != s.public or c is None: return []
        shared = crypto.agree(s.secret, their_public)
        if shared is None: return []
        inner = crypto.unseal(crypto.mac(shared, b"rgnb-confirm", their_public), nonce, sealed)
        if inner is None or len(inner) < 32 + 32 + 2 + 64: return []
        signed, signature = inner[:-64], inner[-64:]
        key, presence, colour = signed[:32], signed[32:64], signed[64]
        name, at = take(signed, 65)
        if name is None or at != len(signed) or colour > 15 or key != c.key: return []
        if not crypto.verify(key, signature, b"rgnb-confirm" + to + their_public + signed): return []
        c.address, c.seen = address, now
        if c.friend:
            # They are still waiting: our yes did not reach them. Say it again.
            if c.mine and now - c.sent_at >= BUMP_EVERY / 2:
                c.sent_at = now
                packet = self.confirm_packet(their_public)
                if packet: self.outbox.append((packet, address))
            return []
        first = c.theirs is None
        c.theirs, c.declined = presence, False
        s.until = max(s.until, now + EXCHANGE_WINDOW)
        events = self._maybe_friend(their_public)
        if not events and first and not c.mine:
            # The list with their request first, so the launcher has it when ASKED comes.
            return self._found_event(now) + [
                "ASKED\t%s\t%d\t%s\t%s" % (key.hex(), c.colour, code_for(their_public, s.public), c.name)
            ]
        return events + self._found_event(now)

    def _no(self, body, now):
        s = self.session
        if s is None or len(body) != 32 + 32 + 32 + 64: return []
        signed, signature = body[:96], body[96:]
        to, their_public, key = signed[:32], signed[32:64], signed[64:96]
        c = s.candidates.get(their_public)
        if to != s.public or c is None or c.key != key or c.friend: return []
        if not crypto.verify(key, signature, b"rgnb-no" + signed): return []
        waiting = c.mine
        c.mine, c.theirs, c.declined = False, None, True
        return (["DECLINED\t" + key.hex()] if waiting else []) + self._found_event(now)

    def _play(self, body, now):
        if len(body) < 16 + 16: return []
        rid, nonce, sealed = body[:8], body[8:16], body[16:]
        if nonce in self.waves_seen: return []
        friend = self._resolve(rid, nonce)
        if friend is None: return []
        inner = crypto.unseal(friend.presence, nonce, sealed)
        if inner is None or len(inner) < 8 + 1 + 2 + 64 or inner[:8] != self.key[:8]: return []
        signed, signature = inner[:-64], inner[-64:]
        if signed[8] >= len(PLAY_OPS): return []
        game, at = take(signed, 9)
        title, at = take(signed, at)
        if title is None or at != len(signed): return []
        if not crypto.verify(friend.key, signature, b"rgnb-play" + nonce + signed): return []
        game, title = read_text(game, GAME_BYTES), read_text(title, TITLE_BYTES)
        if game is None or title is None or not set(game) <= GAME_OK: return []
        self.waves_seen[nonce] = now  # each message once, though it comes twice
        while len(self.waves_seen) > WAVE_SEEN:
            self.waves_seen.popitem(last=False)
        return ["PLAY\t%s\t%s\t%s\t%s" % (friend.key.hex(), PLAY_OPS[signed[8]], game, title)]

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
            if parts[1] in ("home", "away") and len(parts) == 2: return ("STATUS", parts[1], 0, "", "", "", False)
            if parts[1] == "chat" and len(parts) == 3 and 0 <= int(parts[2]) <= 3:
                return ("STATUS", "chat", int(parts[2]), "", "", "", False)
            if parts[1] == "game" and len(parts) in (4, 6):
                system = parts[2][:SYSTEM_BYTES].lower()
                game = parts[4] if len(parts) == 6 else ""
                return (
                    "STATUS", "game", 0, system if set(system) <= SYSTEM_OK else "", parts[3], game, len(parts) == 6
                    and parts[5] == "1"
                )
            return None
        if head in ("LOOK", "STOP", "QUIT") and len(parts) == 1:
            return (head,)
        if head == "PLAY" and len(parts) == 5 and parts[2] in PLAY_OPS:
            key = bytes.fromhex(parts[1])
            return ("PLAY", key, parts[2], parts[3], parts[4]) if len(key) == 32 else None
        if head in ("WAVE", "FORGET", "YES", "NO") and len(parts) == 2:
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
    parser.add_argument("--direct", action="store_true")
    parser.add_argument("--bind", default="0.0.0.0")
    args = parser.parse_args(argv)
    if not crypto.available():
        say("FAILED\tno libcrypto")
        return 1
    secret, presence = load_key(args.folder)
    node = Node(secret, presence, load_friends(args.folder))
    targets = [(t.rsplit(":", 1)[0], int(t.rsplit(":", 1)[1])) for t in args.targets.split(",") if t]
    sock = bind_udp(args.bind, args.port)
    if args.direct:
        pictochat_net.restrict_direct(sock, args.bind, targets)
        args.pictochat_port = 0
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
            if isinstance(packet, tuple):  # (datagram, address): to that handheld alone
                unicast([packet[0]], packet[1])
                continue
            for target in (
                targets
                or [(b, args.port) for _ip, b in addresses] + ([("255.255.255.255", args.port)] if addresses else [])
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
            online = args.bind if args.direct else "test"
            say("ONLINE\t" + online)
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
                    if args.direct and address != targets[0]:
                        continue
                    now = time.monotonic()
                    if key.data == "chat": events = node.hear_pictochat(data, now)
                    else: events = node.receive(data, address[0] if not targets else address, now)
                    for event in events:
                        say(event)
                    if node.outbox and online: broadcast(node.outbox)
                    node.outbox.clear()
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
                    node.status(*command[1:])
                elif head == "LOOK":
                    node.look(now)
                elif head == "STOP":
                    for event in node.stop(now):
                        say(event)
                elif head in ("YES", "NO"):
                    packets, events = (node.yes if head == "YES" else node.no)(command[1], now)
                    broadcast(packets)
                    for event in events:
                        say(event)
                elif head == "PLAY":
                    packets, address = node.play(command[1], command[2], command[3], command[4], now)
                    unicast(packets, address)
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
