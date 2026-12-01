// rgds-run's Nearby helper without sockets (src/runtime/nearby.hpp): tests/test_nearby.py's in-memory assertions,
// ported. Built and run by tests/test_rgds_run_nearby.py.
//
//   rgds_run_nearby_test            run the tests; exit 0 when all pass
//   rgds_run_nearby_test vectors    read "op args..." lines (hex) on stdin, write one result per line, for the
//                                   byte-for-byte comparison with runtime/nearby.py and nearby_crypto.py
#include "nearby.hpp"

#include <random>

using namespace rgds::run::nearby;
using rgds::run::nearby::crypto::Bytes;

static int failures = 0;
#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::cerr << __FILE__ << ":" << __LINE__ << ": " << current << ": CHECK(" #cond ") failed" << std::endl;   \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)
static std::string current;

static Bytes rnd(size_t n) {
    return crypto::random_bytes(n);
}

static Node node(const std::string& name = "Ola", int colour = 3) {
    Node n(rnd(32), rnd(32));
    n.me(colour, 1, name);
    return n;
}

static void befriend(Node& a, Node& b) {
    a.friends.push_back(Friend(b.key, b.presence, b.colour, b.name));
    b.friends.push_back(Friend(a.key, a.presence, a.colour, a.name));
}

static void add(Events& to, const Events& more) {
    to.insert(to.end(), more.begin(), more.end());
}

static bool has(const Events& e, const std::string& line) {
    return std::find(e.begin(), e.end(), line) != e.end();
}

static bool any_prefix(const Events& e, const std::string& prefix) {
    for (auto& l : e) {
        if (rgds::run::starts_with(l, prefix)) {
            return true;
        }
    }
    return false;
}

// Datagrams heard by `to`, and what `to` answers.
static std::pair<Events, std::vector<Out>> deliver(const std::vector<Out>& packets, Node& to, const std::string& source,
                                                   double now) {
    Events heard;
    for (auto& p : packets) {
        add(heard, to.receive(p.packet, source, now));
    }
    std::vector<Out> answers;
    std::swap(answers, to.outbox);
    return {heard, answers};
}

static std::pair<Events, Events> exchange(Node& a, Node& b, double now, int rounds = 1) {
    Events ha, hb;
    for (int i = 0; i < rounds; i++) {
        auto [out_a, ev_a] = a.tick(now);
        auto [out_b, ev_b] = b.tick(now);
        add(ha, ev_a);
        add(hb, ev_b);
        auto [got, back] = deliver(out_a, b, "a", now);
        add(hb, got);
        add(ha, deliver(back, a, "b", now).first);
        auto [got2, back2] = deliver(out_b, a, "b", now);
        add(ha, got2);
        add(hb, deliver(back2, b, "a", now).first);
        now += 1.0;
    }
    return {ha, hb};
}

using Row = std::vector<std::string>;

// The last FOUND list: rows of (key hex, colour, code, state, name); nullopt when none was said.
static std::optional<std::vector<Row>> found(const Events& events) {
    std::optional<std::string> last;
    for (auto& e : events) {
        if (e == "FOUND" || rgds::run::starts_with(e, "FOUND\t")) {
            last = e;
        }
    }
    if (!last) {
        return std::nullopt;
    }
    auto parts = rgds::run::split(*last, '\t');
    std::vector<Row> rows;
    for (size_t i = 1; i + 5 <= parts.size(); i += 5) {
        rows.push_back(Row(parts.begin() + long(i), parts.begin() + long(i + 5)));
    }
    return rows;
}

static Bytes unhex(const std::string& s) {
    return *from_hex(s);
}

static void crypto_tests() {
    current = "rfc8032 vector and rejections";
    Bytes secret = unhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60");
    auto pub = crypto::sign_public(secret);
    CHECK(pub && hex(*pub) == "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a");
    auto signature = crypto::sign(secret, "");
    CHECK(signature && hex(*signature) == "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
                                          "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
    CHECK(crypto::verify(*pub, *signature, ""));
    CHECK(!crypto::verify(*pub, *signature, "x"));
    CHECK(!crypto::verify(pub->substr(0, 31), *signature, ""));
    CHECK(!crypto::verify(*pub, signature->substr(0, 63), ""));

    current = "agreement and seal";
    Bytes a = rnd(32), b = rnd(32);
    CHECK(crypto::agree(a, *crypto::agree_public(b)) == crypto::agree(b, *crypto::agree_public(a)));
    CHECK(!crypto::agree(a, Bytes(32, '\0'))); // a low-order point gives no secret
    Bytes key = rnd(32), hello;
    for (int i = 0; i < 20; i++) {
        hello += "hello";
    }
    auto sealed = crypto::seal(key, Bytes(8, 'n'), hello);
    CHECK(crypto::unseal(key, Bytes(8, 'n'), *sealed) == hello);
    CHECK(!crypto::unseal(key, Bytes(8, 'm'), *sealed));
    CHECK(!crypto::unseal(rnd(32), Bytes(8, 'n'), *sealed));
    Bytes broken = *sealed;
    broken[3] = char(broken[3] ^ 1);
    CHECK(!crypto::unseal(key, Bytes(8, 'n'), broken));
    // RFC 4231 test case 2 for the HMAC underneath mac()
    crypto::Hmac h("Jefe");
    h.update("what do ya want for nothing?");
    CHECK(hex(h.digest()) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
}

static void presence_tests() {
    {
        current = "friends see name and what they do";
        Node a = node("Ola", 3), b = node("Kari", 9);
        befriend(a, b);
        a.status("game", 0, "nds", "Mario Kart DS", "", false);
        auto hb = exchange(a, b, 1.0).second;
        CHECK(has(hb, "HERE\t" + hex(a.key) + "\t3\tgame\t0\tnds\tOla\tMario Kart DS\t\t0"));
        hb = exchange(a, b, 10.0).second;
        CHECK(!any_prefix(hb, "HERE"));
        a.status("chat", 2, "", "", "", false);
        hb = exchange(a, b, 20.0).second;
        CHECK(has(hb, "HERE\t" + hex(a.key) + "\t3\tchat\t2\t\tOla\t\t\t0"));
        a.status("game", 0, "nds", "Mario Kart DS", "AMCE-1A2B", true);
        hb = exchange(a, b, 30.0).second;
        CHECK(has(hb, "HERE\t" + hex(a.key) + "\t3\tgame\t0\tnds\tOla\tMario Kart DS\tAMCE-1A2B\t1"));
        a.status("game", 0, "nds", "Mario Kart DS", "amce\t!", true);
        CHECK(a.game.empty() && !a.together);
    }
    {
        current = "a friend who stops answering is gone";
        Node a = node(), b = node("Kari");
        befriend(a, b);
        exchange(a, b, 1.0);
        auto events = b.tick(1.0 + GONE_AFTER + 5).second;
        CHECK(has(events, "GONE\t" + hex(a.key)));
    }
    {
        current = "strangers are only counted and cannot read or follow";
        Node a = node("Ola"), stranger = node("Eve");
        a.status("game", 0, "gba", "Golden Sun", "", false);
        auto out = a.tick(1.0).first;
        for (auto& p : out) {
            stranger.receive(p.packet, "a", 1.0);
            CHECK(p.packet.find("Ola") == std::string::npos);
            CHECK(p.packet.find("Golden") == std::string::npos);
            CHECK(p.packet.find(a.key) == std::string::npos);
        }
        auto events = stranger.tick(1.5).second;
        CHECK(has(events, "OTHERS\t1"));
        Bytes p1 = a.presence_packet(), p2 = a.presence_packet();
        CHECK(p1.substr(6, 8) != p2.substr(6, 8));
    }
    {
        current = "everyone visibility names you to strangers but not your game";
        Node a = node("Ola", 5), stranger = node("Eve");
        a.me(5, 2, "Ola");
        a.status("game", 0, "gba", "Golden Sun", "", false);
        Events events;
        for (auto& p : a.tick(1.0).first) {
            add(events, stranger.receive(p.packet, "a", 1.0));
            CHECK(p.packet.find("Golden") == std::string::npos);
        }
        CHECK(has(events, "OTHERS\t1\t5\tOla"));
    }
    {
        current = "a forgotten friend is a stranger again";
        Node a = node(), b = node("Kari");
        befriend(a, b);
        exchange(a, b, 1.0);
        CHECK(b.forget(a.key) == Events{"GONE\t" + hex(a.key)});
        auto hb = exchange(a, b, 10.0, 2).second;
        CHECK(!any_prefix(hb, "HERE"));
        CHECK(any_prefix(hb, "OTHERS\t1"));
    }
    {
        current = "pictochat rooms are counted";
        Node a = node();
        // pictochat_net.pack_hello(b"P" * 8, room 1, colour 4, "Kari")
        Bytes hello = Bytes("RGPC") + byte(1) + byte(1) + byte(1) + Bytes(8, 'P') + byte(4) + byte(4) + "Kari";
        auto events = a.hear_pictochat(hello, 1.0);
        CHECK(has(events, "ROOMS\t0\t1\t0\t0"));
        events = a.tick(1.0 + 7.0 + 1).second;
        CHECK(has(events, "ROOMS\t0\t0\t0\t0"));
    }
}

static void befriend_tests() {
    {
        current = "a looker finds one who is not looking, picks her and she says yes";
        Node a = node("Ola", 3), b = node("Kari", 9);
        a.look(1.0);
        auto [ha, hb] = exchange(a, b, 1.0, 2);
        CHECK(!found(hb)); // Kari is only answering: nothing to show her yet
        auto rows = found(ha);
        CHECK(rows && rows->size() == 1);
        if (!rows || rows->size() != 1) {
            return;
        }
        auto& r = (*rows)[0];
        CHECK(r[0] == hex(b.key) && r[1] == "9" && r[3] == "-" && r[4] == "Kari");
        std::string code = r[2];
        auto [packets, events] = a.yes(b.key, 3.0);
        CHECK(found(events) && (*found(events))[0][3] == "a");
        Events asked;
        for (auto& p : packets) {
            add(asked, deliver({p}, b, "a", 3.0).first);
        }
        Events asks;
        for (auto& e : asked) {
            if (rgds::run::starts_with(e, "ASKED")) {
                asks.push_back(e);
            }
        }
        CHECK(asks == Events{"ASKED\t" + hex(a.key) + "\t3\t" + code + "\tOla"});
        const std::vector<Row> expected_rows = {{hex(a.key), "3", code, "i", "Ola"}};
        CHECK(found(asked) && *found(asked) == expected_rows);
        CHECK(b.friends.empty());
        auto [packets2, events2] = b.yes(a.key, 4.0);
        CHECK(!events2.empty() && events2[0] == "FRIEND\t" + hex(a.key) + "\t" + hex(a.presence) + "\t3\tOla");
        Events got;
        for (auto& p : packets2) {
            add(got, deliver({p}, a, "b", 4.0).first);
        }
        CHECK(!got.empty() && got[0] == "FRIEND\t" + hex(b.key) + "\t" + hex(b.presence) + "\t9\tKari");
        CHECK(std::count_if(got.begin(), got.end(), [](auto& e) { return rgds::run::starts_with(e, "FRIEND"); }) == 1);
        hb = exchange(a, b, 20.0).second;
        CHECK(any_prefix(hb, "HERE\t" + hex(a.key)));
    }
    {
        current = "two lookers see each other and both picking is enough";
        Node a = node("Ola", 3), b = node("Kari", 9);
        a.look(1.0);
        b.look(1.0);
        auto [ha, hb] = exchange(a, b, 1.0, 2);
        CHECK(found(ha) && (*found(ha))[0][0] == hex(b.key));
        CHECK(found(hb) && (*found(hb))[0][0] == hex(a.key));
        CHECK((*found(ha))[0][2] == (*found(hb))[0][2]); // the same four digits
        for (auto& p : a.yes(b.key, 3.0).first) {
            deliver({p}, b, "a", 3.0);
        }
        auto [packets, events] = b.yes(a.key, 3.2);
        CHECK(!events.empty() && rgds::run::starts_with(events[0], "FRIEND\t" + hex(a.key)));
        auto heard = deliver(packets, a, "b", 3.2).first;
        CHECK(!heard.empty() && rgds::run::starts_with(heard[0], "FRIEND\t" + hex(b.key)));
    }
    {
        current = "not now tells the looker and nobody is friends";
        Node a = node("Ola"), b = node("Kari");
        a.look(1.0);
        exchange(a, b, 1.0, 2);
        for (auto& p : a.yes(b.key, 3.0).first) {
            deliver({p}, b, "a", 3.0);
        }
        auto [packets, events] = b.no(a.key, 4.0);
        CHECK(found(events) && found(events)->empty());
        auto heard = deliver(packets, a, "b", 4.0).first;
        Events declined;
        for (auto& e : heard) {
            if (rgds::run::starts_with(e, "DECLINED")) {
                declined.push_back(e);
            }
        }
        CHECK(declined == Events{"DECLINED\t" + hex(b.key)});
        CHECK(found(heard) && (*found(heard))[0][3] == "n");
        CHECK(a.friends.empty() && b.friends.empty());
    }
    {
        current = "a yes unanswered ends and answering alone ends sooner";
        Node a = node("Ola"), b = node("Kari");
        a.look(1.0);
        exchange(a, b, 1.0, 2);
        CHECK(b.session != nullptr);
        a.stop(2.5);
        CHECK(a.session == nullptr);
        b.tick(2.0 + ANSWER_WINDOW + 1);
        CHECK(b.session == nullptr);
        a.look(100.0);
        exchange(a, b, 100.0, 2);
        a.yes(b.key, 102.0);
        a.stop(102.5);
        CHECK(a.session != nullptr); // the yes still waits for its answer
        a.tick(102.0 + EXCHANGE_WINDOW + 1);
        CHECK(a.session == nullptr);
        CHECK(!a.friend_of(b.key));
    }
    {
        current = "friends and answers to others are not listed";
        Node a = node("Ola"), b = node("Kari"), c = node("Eve");
        befriend(a, b);
        a.look(1.0);
        auto [ha, hb] = exchange(a, b, 1.0, 2);
        CHECK(!found(ha) || found(ha)->empty());
        CHECK(b.session == nullptr);
        a.stop(3.0);
        c.look(3.0);
        auto out_c = c.tick(3.0).first;
        deliver(out_c, b, "c", 3.0);
        Bytes answer = !b.outbox.empty() ? b.outbox[0].packet : (b.session_for(3.0), b.bump_packet(false));
        CHECK(a.receive(answer, "b", 3.0).empty());
    }
    {
        current = "a confirm from someone else is refused";
        Node a = node(), b = node("Kari"), eve = node("Eve");
        a.look(1.0);
        exchange(a, b, 1.0, 2);
        eve.look(1.0);
        auto forged = eve.confirm_packet(a.session->pub);
        CHECK(forged && a.receive(*forged, "eve", 3.0).empty());
        for (auto& [_, cand] : a.session->candidates) {
            CHECK(!cand.theirs);
        }
        Bytes pub = a.session->candidates.front().first;
        Bytes body = a.session->pub + pub + b.key;
        Bytes forged_no = MAGIC + byte(VERSION) + byte(NO) + body + *crypto::sign(eve.secret, "rgnb-no" + body);
        a.session->candidates.front().second.mine = true;
        CHECK(a.receive(forged_no, "eve", 3.0).empty());
        CHECK(a.session->candidates.front().second.mine);
    }
}

static void play_and_wave_tests() {
    {
        current = "an invite and its answer reach only that friend once";
        Node a = node("Ola"), b = node("Kari"), c = node("Eve");
        befriend(a, b);
        befriend(a, c);
        auto packets = a.play(b.key, "invite", "AMCE-1A2B", "Mario Kart DS", 1.0).first;
        CHECK(packets.size() == 2);
        Events heard, heard_c;
        for (auto& p : packets) {
            add(heard, b.receive(p, "a", 1.0));
        }
        CHECK(heard == Events{"PLAY\t" + hex(a.key) + "\tinvite\tAMCE-1A2B\tMario Kart DS"});
        for (auto& p : packets) {
            add(heard_c, c.receive(p, "a", 1.0));
        }
        CHECK(heard_c.empty());
        auto back = b.play(a.key, "yes", "AMCE-1A2B", "Mario Kart DS", 2.0).first;
        Events heard_a;
        for (auto& p : back) {
            add(heard_a, a.receive(p, "b", 2.0));
        }
        CHECK(heard_a == Events{"PLAY\t" + hex(b.key) + "\tyes\tAMCE-1A2B\tMario Kart DS"});
        CHECK(a.play(b.key, "cancel", "AMCE-1A2B", "x", 1.2).first.empty());
        CHECK(a.play(c.key, "dance", "AMCE-1A2B", "x", 5.0).first.empty());
        CHECK(a.play(rnd(32), "invite", "AMCE-1A2B", "x", 5.0).first.empty());
    }
    {
        current = "a friend cannot invite in someone else's name";
        Node a = node("Ola"), b = node("Kari"), c = node("Eve");
        befriend(a, b);
        befriend(a, c);
        befriend(b, c);
        Bytes nonce = rnd(8);
        Bytes rid = crypto::mac(a.presence, Bytes("rid"), nonce).substr(0, 8);
        Bytes inner = b.key.substr(0, 8) + byte(0) + put("AMCE-1A2B") + put("Mario Kart DS");
        inner += *crypto::sign(c.secret, "rgnb-play" + nonce + inner);
        Bytes forged = MAGIC + byte(VERSION) + byte(PLAY) + rid + nonce + *crypto::seal(a.presence, nonce, inner);
        CHECK(b.receive(forged, "c", 1.0).empty());
    }
    {
        current = "a wave arrives once and only for its friend";
        Node a = node(), b = node("Kari"), c = node("Eve");
        befriend(a, b);
        befriend(a, c);
        auto packets = a.wave(b.key, 1.0).first;
        CHECK(packets.size() == 2);
        Events events;
        for (auto& p : packets) {
            add(events, b.receive(p, "a", 1.0));
            CHECK(c.receive(p, "a", 1.0).empty());
        }
        CHECK(events == Events{"WAVED\t" + hex(a.key)});
        CHECK(a.wave(b.key, 2.0).first.empty());
    }
    {
        current = "a friend of a cannot forge a wave from a";
        Node a = node(), b = node("Kari"), c = node("Eve");
        befriend(a, b);
        befriend(a, c);
        befriend(b, c);
        Bytes nonce = rnd(8);
        Bytes rid = crypto::mac(a.presence, Bytes("rid"), nonce).substr(0, 8);
        Bytes inner = b.key.substr(0, 8) + *crypto::sign(c.secret, "rgnb-wave" + nonce + b.key.substr(0, 8));
        Bytes forged = MAGIC + byte(VERSION) + byte(WAVE) + rid + nonce + *crypto::seal(a.presence, nonce, inner);
        CHECK(b.receive(forged, "c", 1.0).empty());
    }
}

static void hostile_tests() {
    {
        current = "garbage and truncations are ignored";
        Node a = node(), b = node("Kari");
        befriend(a, b);
        a.look(1.0);
        b.look(1.0);
        std::vector<Bytes> packets = {a.presence_packet(),
                                      a.public_packet(),
                                      a.bump_packet(true),
                                      a.bump_packet(false),
                                      *a.confirm_packet(b.session->pub),
                                      a.no_packet(b.session->pub),
                                      a.wave_packet(*a.friend_of(b.key))};
        std::mt19937 rng(7);
        for (auto& packet : packets) {
            for (size_t cut = 0; cut < packet.size(); cut++) {
                b.buckets.clear();
                b.receive(packet.substr(0, cut), "x", 1.0);
            }
            for (int i = 0; i < 200; i++) {
                b.buckets.clear();
                Bytes broken = packet;
                broken[rng() % broken.size()] ^= char(1 << (rng() % 8));
                b.receive(broken, "x", 1.0);
            }
        }
        for (int i = 0; i < 500; i++) {
            b.buckets.clear();
            b.receive(MAGIC + byte(1) + byte(int(rng() % 8)) + rnd(rng() % 400), "x", 1.0);
            b.buckets.clear();
            b.receive(MAGIC + byte(VERSION) + byte(int(rng() % 8)) + rnd(rng() % 400), "x", 1.0);
        }
        CHECK(b.receive(Bytes(2000, 'x'), "x", 1.0).empty());
    }
    {
        current = "one address is rate limited";
        Node a = node(), b = node("Kari");
        befriend(a, b);
        a.status("game", 0, "nds", "One", "", false);
        size_t heard = 0;
        for (int i = 0; i < 100; i++) {
            heard += b.receive(a.presence_packet(), "a", 1.0).size();
        }
        CHECK(heard <= 1);
        int taken = 0;
        for (int i = 0; i < 100; i++) {
            taken += b.buckets["a"].take(1.0);
        }
        CHECK(taken <= 1);
    }
    {
        current = "text from peers is strict";
        CHECK(!read_text("\xff", 24));
        CHECK(!read_text("a\tb", 24));
        CHECK(!read_text(Bytes(25, 'x'), 24));
        CHECK(clean_text(std::string("a\tb\nc\0d", 8), 24) == "a b cd");
        std::string aa;
        for (int i = 0; i < 30; i++) {
            aa += "\xc3\xa5";
        }
        CHECK(clean_text(aa, 24).size() == 24);
    }
    {
        current = "commands";
        auto me = parse_command("ME\t3\t1\tOla");
        CHECK(me && me->head == "ME" && me->colour == 3 && me->visibility == 1 && me->text == "Ola");
        auto st = parse_command("STATUS\tgame\tnds\tMario Kart DS");
        CHECK(st && st->text == "game" && st->system == "nds" && st->title == "Mario Kart DS" && st->game.empty() &&
              !st->together);
        st = parse_command("STATUS\tgame\tnds\tMario Kart DS\tAMCE-1A2B\t1");
        CHECK(st && st->game == "AMCE-1A2B" && st->together);
        st = parse_command("STATUS\tchat\t2");
        CHECK(st && st->text == "chat" && st->room == 2);
        CHECK(!parse_command("STATUS\tchat\t7"));
        CHECK(!parse_command("WAVE\tzz"));
        auto w = parse_command("WAVE\t" + std::string(64, '0'));
        CHECK(w && w->head == "WAVE" && w->key == Bytes(32, '\0'));
        auto y = parse_command("YES\t" + std::string(64, '1'));
        CHECK(y && y->key == Bytes(32, '\x11'));
        CHECK(parse_command("LOOK") && parse_command("LOOK")->head == "LOOK");
        CHECK(!parse_command("LOOK\tx"));
        CHECK(!parse_command("RM -RF"));
        auto p = parse_command("PLAY\t" + std::string(64, '1') + "\tinvite\tAMCE-1A2B\tMario Kart DS");
        CHECK(p && p->key == Bytes(32, '\x11') && p->op == "invite" && p->game == "AMCE-1A2B" &&
              p->title == "Mario Kart DS");
        CHECK(!parse_command("PLAY\t" + std::string(64, '1') + "\tsteal\tAMCE-1A2B\tx"));
    }
    {
        current = "files";
        char templ[] = "/tmp/rgds-nearby-XXXXXX";
        std::string folder = ::mkdtemp(templ);
        auto first = load_key(folder);
        CHECK(load_key(folder) == first);
        struct stat st{};
        ::stat((folder + "/key").c_str(), &st);
        CHECK((st.st_mode & 0777) == 0600);
        Bytes key = rnd(32), presence = rnd(32);
        std::ofstream(folder + "/friends.tsv") << hex(key) << "\t" << hex(presence) << "\t4\t2026-11-29\tKari\nbroken\n"
                                               << hex(key) << "\tzz\t1\tx\ty\n";
        auto friends = load_friends(folder);
        CHECK(friends.size() == 1 && friends[0].key == key && friends[0].presence == presence &&
              friends[0].colour == 4 && friends[0].name == "Kari");
        std::filesystem::remove_all(folder);
    }
}

// ---- vectors: one line in, one line out, for tests/test_rgds_run_nearby.py ----------------------------------------
static int vectors() {
    std::string line;
    while (std::getline(std::cin, line)) {
        auto parts = rgds::run::split(line, ' ');
        const auto& op = parts[0];
        std::vector<Bytes> args;
        for (size_t i = 1; i < parts.size(); i++) {
            args.push_back(parts[i] == "-" ? Bytes() : unhex(parts[i]));
        }
        std::string out;
        auto opt = [](const std::optional<Bytes>& b) {
            return b ? hex(*b) : std::string("None");
        };
        if (op == "clean") {
            out = hex(clean_text(args[1], size_t(at(args[0], 0))));
        } else if (op == "read") {
            out = opt(read_text(args[1], size_t(at(args[0], 0))));
        } else if (op == "mac2") {
            out = hex(crypto::mac(args[0], args[1], args[2]));
        } else if (op == "seal") {
            out = opt(crypto::seal(args[0], args[1], args[2]));
        } else if (op == "unseal") {
            out = opt(crypto::unseal(args[0], args[1], args[2]));
        } else if (op == "code") {
            out = code_for(args[0], args[1]);
        } else if (op == "sign") {
            out = opt(crypto::sign(args[0], args[1]));
        } else if (op == "pub") {
            out = opt(crypto::sign_public(args[0]));
        } else if (op == "xpub") {
            out = opt(crypto::agree_public(args[0]));
        } else if (op == "agree") {
            out = opt(crypto::agree(args[0], args[1]));
        } else if (op == "lower") {
            out = hex(lower_name(args[0]));
        } else if (op == "decode") {
            out = hex(encode(*decode(args[0], false)));
        } else if (op == "command") {
            auto c = parse_command(args[0]);
            if (!c) {
                out = "None";
            } else {
                std::string s = c->head;
                if (c->head == "ME") {
                    s += "|" + std::to_string(c->colour) + "|" + std::to_string(c->visibility) + "|" + c->text;
                } else if (c->head == "STATUS") {
                    s += "|" + c->text + "|" + std::to_string(c->room) + "|" + c->system + "|" + c->title + "|" +
                         c->game + "|" + (c->together ? "1" : "0");
                } else if (c->head == "PLAY") {
                    s += "|" + hex(c->key) + "|" + c->op + "|" + c->game + "|" + c->title;
                } else if (!c->key.empty()) {
                    s += "|" + hex(c->key);
                }
                out = hex(s);
            }
        } else {
            out = "?";
        }
        std::cout << out << "\n";
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "vectors") {
        return vectors();
    }
    if (!crypto::available()) {
        std::cout << "SKIP: no libcrypto" << std::endl;
        return 0;
    }
    crypto_tests();
    presence_tests();
    befriend_tests();
    play_and_wave_tests();
    hostile_tests();
    std::cout << (failures ? "FAILED " : "OK ") << failures << std::endl;
    return failures ? 1 : 0;
}
