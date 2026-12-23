// Nearby's launcher model (src/launcher/nearby.hpp): the helper's lines read strictly, the friends file, the words.
#include "launcher/nearby.hpp"
#include "platform/lid_sleep.hpp"
#include <cstdio>
#include <cstdlib>

static int failures = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        if (!(x)) {                                                                                                    \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x);                                                    \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

int main(int argc, char** argv) {
    const std::string a(64, 'a'), b(64, 'b');
    nearby::Status s;
    // Nothing holds the lid by default, including the confirmation page. No persisted or repeating walks.
    nearby::Pocket walk;
    CHECK(!walk.holds_lid(100));
    walk.confirm = true;
    CHECK(!walk.holds_lid(100));
    walk.active = true;
    walk.began = UINT32_MAX - 100;
    CHECK(walk.holds_lid(100));
    CHECK(!walk.holds_lid(10001)); // a failed radio startup cannot keep the handheld awake
    walk.ready = true;
    rgds::LidSleep lid;
    const uint32_t end = walk.began + 900000;
    CHECK(walk.holds_lid(end - 1));
    CHECK(!walk.holds_lid(end));
    CHECK(!lid.poll(true, true) && lid.poll(true, true)); // a lid still closed returns to normal sleep
    walk.active = false;
    CHECK(!walk.holds_lid(100));
    CHECK(nearby::apply(s, "READY\t" + a, 1).empty() && s.running && s.me == a);
    nearby::apply(s, "ONLINE\t10.0.0.2", 1);
    CHECK(s.online);
    // A friend arrives, then changes what they do: only the arrival is an event.
    CHECK(nearby::apply(s, "HERE\t" + b + "\t9\tgame\t0\tnds\tKari\tMario Kart DS", 5) == "arrived " + b);
    CHECK(s.here.size() == 1 && s.here[0].name == "Kari" && s.here[0].arrived == 5);
    CHECK(nearby::doing_text(s.here[0]) == "playing Mario Kart DS");
    CHECK(nearby::apply(s, "HERE\t" + b + "\t9\tchat\t2\t\tKari\t", 9).empty());
    CHECK(s.here.size() == 1 && nearby::doing_text(s.here[0]) == "in Chat Room C" && s.here[0].arrived == 5);
    // Malformed lines change nothing.
    for (const char* bad : {"HERE\tzz\t9\tgame\t0\tnds\tKari\tX", "HERE\t", "OTHERS\tx", "ROOMS\t1\t2",
                            "FOUND\tzz\t1\t1234\t-\tEve", "FRIEND\t", "WAVED\tnot-a-key", ""}) {
        nearby::apply(s, bad, 20);
        CHECK(s.here.size() == 1 && s.others == 0);
    }
    CHECK(nearby::apply(s, "HERE\t" + b + "\t99\tgame\t0\tnds\tKari\tX", 20).empty() && s.here[0].colour == 9);
    CHECK(nearby::apply(s, "HERE\t" + b + "\t9\tdancing\t0\t\tKari\t", 20).empty() && s.here[0].doing == "chat");
    nearby::apply(s, "OTHERS\t3\t5\tEve\t2\tBob", 21);
    CHECK(s.others == 3 && s.named.size() == 2 && s.named[1].name == "Bob");
    nearby::apply(s, "ROOMS\t0\t2\t0\t1", 21);
    CHECK(s.rooms[1] == 2 && s.rooms[3] == 1);
    CHECK(nearby::busy_room(s, 1) == 3 && nearby::busy_room(s, -1) == 1);
    // Befriending: the list, a request, a no.
    CHECK(nearby::apply(s, "FOUND\t" + b + "\t4\t0421\t-\tKari\t" + a + "\t2\t9999\ti\tOla", 30) == "found");
    CHECK(s.found.size() == 2 && s.found[0].name == "Kari" && s.found[0].code == "0421" && s.found[0].state == '-');
    CHECK(nearby::request(s) == &s.found[1] && nearby::find_found(s, b)->colour == 4);
    for (const char* bad : {"FOUND\tzz\t4\t0421\t-\tKari", "FOUND\t", "FOUND\tx\ty"}) {
        nearby::apply(s, std::string(bad), 30);
        CHECK(s.found.size() == 2);
    }
    nearby::apply(s, "FOUND\t" + b + "\t4\t04x1\t-\tKari", 30);
    nearby::apply(s, "FOUND\t" + b + "\t4\t0421\tq\tKari", 30);
    CHECK(s.found.size() == 2);
    CHECK(nearby::apply(s, "ASKED\t" + a + "\t2\t9999\tOla", 31) == "asked " + a);
    CHECK(nearby::apply(s, "ASKED\t" + a + "\t2\t99\tOla", 31).empty());
    CHECK(nearby::apply(s, "DECLINED\t" + b, 31) == "declined " + b);
    nearby::Friend made;
    CHECK(nearby::apply(s, "FRIEND\t" + b + "\t" + a + "\t4\tKari", 32, &made) == "friend");
    CHECK(made.key == b && made.presence == a && made.colour == 4 && made.name == "Kari");
    CHECK(nearby::apply(s, "FOUND", 33) == "found" && s.found.empty() && !nearby::request(s));
    CHECK(nearby::apply(s, "WAVED\t" + b, 34) == "waved " + b);
    CHECK(nearby::apply(s, "GONE\t" + b, 35).empty() && s.here.empty());
    nearby::apply(s, "OFFLINE", 36);
    CHECK(!s.online && s.others == 0);
    nearby::apply(s, "EXIT", 37);
    CHECK(!s.running && s.me.empty());

    // The friends file round trip, with junk lines skipped.
    const std::string dir = argc > 1 ? argv[1] : ".";
    const auto ctr = nearby::fs::path(dir) / "renamed.cci";
    auto image = [&](unsigned low) {
        std::array<char, 512> header{};
        std::copy_n("NCSD", 4, header.data() + 0x100);
        header[0x10e] = 4;
        for (int i = 0; i < 4; ++i) {
            header[0x108 + i] = char(low >> (8 * i));
        }
        std::ofstream(ctr, std::ios::binary).write(header.data(), header.size());
    };
    image(0x30700);
    CHECK(ctr_wireless::game_id(ctr) == "CTR00030700");
    image(0x7af00);
    CHECK(ctr_wireless::game_id(ctr) == "CTR0007AF00");
    image(0xee000);
    CHECK(ctr_wireless::game_id(ctr) == "CTR000EE000");
    CHECK(ctr_wireless::game_id(ctr, 1040) == "CTR000EE000-0410"); // with an update: another version of the game
    CHECK(ctr_wireless::known("CTR000EE000") && ctr_wireless::tested(std::string("CTR000EE000-0410")));
    CHECK(ctr_wireless::known("CTR00054000") && !ctr_wireless::tested(std::string("CTR00054000")));
    CHECK(!ctr_wireless::known("AMCE-1A2B") && !ctr_wireless::known("CTR000EE000-041"));
    image(0x54000);
    CHECK(ctr_wireless::game_id(ctr).empty());
    const auto file = nearby::fs::path(dir) / "friends.tsv";
    {
        std::ofstream out(file);
        out << nearby::friends_text({{b, a, "2026-11-29", "Kari", 4}}) << "junk\n" << "zz\t" + a + "\t1\tx\ty\n";
    }
    const auto friends = nearby::read_friends(file);
    CHECK(friends.size() == 1 && friends[0].name == "Kari" && friends[0].colour == 4 &&
          friends[0].since == "2026-11-29");
    {
        std::ofstream out(nearby::fs::path(dir) / "settings.ini");
        out << "visibility=0\n";
    }
    CHECK(nearby::read_visibility(nearby::fs::path(dir) / "settings.ini") == nearby::Off);
    CHECK(nearby::read_visibility(nearby::fs::path(dir) / "missing.ini") == nearby::Friends);
    CHECK(nearby::room_letter(9) == "D");

    // A friend's card survives a restart. Reconnects, a clock rollback and identity changes don't add stamps.
    nearby::StampCard card;
    CHECK(!nearby::collect(card, "2026-02-29"));
    CHECK(!nearby::collect(card, "2026-12-1x"));
    CHECK(nearby::collect(card, "2028-02-29"));
    CHECK(!nearby::collect(card, "2028-02-29"));
    CHECK(!nearby::collect(card, "2028-02-28"));
    CHECK(nearby::collect(card, "2028-03-02"));
    CHECK(card.days == 2);
    card.game = "AMCE-1A2B";
    const auto stamps = nearby::fs::path(dir) / "stamps.tsv";
    {
        std::ofstream out(stamps);
        out << "junk\n" << b << "\t2028-01-01\t-1\tbad\n" << nearby::album_text({{a, card}, {b, card}});
    }
    const auto album = nearby::read_album(stamps, friends);
    CHECK(album.size() == 1 && album.count(b) && album.at(b).days == 2 && album.at(b).game == "AMCE-1A2B");
    CHECK(nearby::read_album(stamps, {}).empty());
    CHECK(nearby::album_text(album).find(a) == std::string::npos);
    CHECK(nearby::album_text(album).find("Kari") == std::string::npos);

    if (failures) {
        return 1;
    }
    std::printf("nearby: ok\n");
    return 0;
}
