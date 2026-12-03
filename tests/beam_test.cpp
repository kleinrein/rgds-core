// Beam's launcher model (src/launcher/beam.hpp): the helper's state file read, the words, and which view shows.
#include "launcher/beam.hpp"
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

int main() {
    using beam::View;
    std::map<std::string, std::string> f = {{"pid", "42"},          {"visible", "1"},       {"me", "Andreas"},
                                            {"peers", "2"},         {"peer_0_id", "aa"},    {"peer_0_name", "Kari"},
                                            {"peer_0_plus", "1"},   {"peer_0_colour", "4"}, {"peer_1_id", "bb"},
                                            {"peer_1_name", "Ola"}, {"peer_1_busy", "1"},   {"peer_1_colour", "99"}};
    beam::Status s = beam::parse(f);
    CHECK(s.alive && s.visible && !s.starting && s.me == "Andreas");
    f["starting"] = "1";
    CHECK(beam::parse(f).starting);
    f.erase("starting");
    CHECK(s.peers.size() == 2 && s.peers[0].name == "Kari" && s.peers[0].plus && s.peers[0].colour == 4);
    CHECK(s.peers[1].busy && s.peers[1].colour == 15); // clamped
    CHECK(beam::view_for(s, View::People, "") == View::People);
    CHECK(beam::view_for(s, View::Games, "") == View::Games);

    // A request coming in wins over where the player was.
    f["job"] = "asked";
    f["role"] = "receiver";
    f["title"] = "Mario Kart DS";
    f["count"] = "3";
    s = beam::parse(f);
    CHECK(beam::view_for(s, View::Games, "") == View::Incoming);
    f["job"] = "moving";
    f["total"] = "1000";
    f["done"] = "250";
    s = beam::parse(f);
    CHECK(beam::view_for(s, View::People, "") == View::Moving);
    CHECK(s.fraction() > .249 && s.fraction() < .251);

    // An ending shows until it is seen; a withdrawn request shows nothing.
    f.erase("job");
    f["result_outcome"] = "done";
    f["result_serial"] = "3";
    s = beam::parse(f);
    CHECK(beam::view_for(s, View::People, "") == View::Done);
    CHECK(beam::view_for(s, View::People, "done3") == View::People);
    f["result_outcome"] = "withdrawn";
    s = beam::parse(f);
    CHECK(beam::view_for(s, View::People, "") == View::People);
    // A helper that left (pid 0) has no peers or job, but its last ending still reads.
    f["pid"] = "0";
    f["result_outcome"] = "failed";
    s = beam::parse(f);
    CHECK(!s.alive && s.peers.empty() && s.outcome == "failed");

    CHECK(beam::size_text(512) == "512 B");
    CHECK(beam::size_text(1536) == "2 KB");
    CHECK(beam::size_text(1468006400ull) == "1.4 GB");
    CHECK(beam::size_text(64ull << 20) == "64 MB");
    CHECK(beam::rate_text(5u << 20) == "5.0 MB/s");
    CHECK(beam::rate_text(10) == "");
    CHECK(beam::eta_text(-1) == "" && beam::eta_text(4) == "A few seconds left");
    CHECK(beam::eta_text(70) == "About a minute left");
    CHECK(beam::eta_text(250) == "About 4 min left");
    CHECK(beam::eta_text(3 * 3600 + 600) == "About 3 h left");
    CHECK(beam::clock_text(252) == "4:12" && beam::clock_text(3729) == "1:02:09");
    CHECK(beam::games_text("Golden Sun", 1) == "Golden Sun");
    CHECK(beam::games_text("Golden Sun", 3) == "Golden Sun and 2 more");
    CHECK(beam::initial("kari") == "K" && beam::initial("Øystein") == "Ø" && beam::initial("") == "?");
    // Albums: a folder with songs, its artist the folder above; loose songs alone; hidden folders and empty ones left out.
    {
        namespace fs = std::filesystem;
        const fs::path root = fs::temp_directory_path() / ("beam-music-" + std::to_string(std::rand()));
        fs::create_directories(root / "Joe Hisaishi/Spirited Away");
        fs::create_directories(root / "Compilation");
        fs::create_directories(root / ".Trash/Old");
        fs::create_directories(root / "Empty");
        auto put = [](const fs::path& p, size_t n) {
            std::FILE* f = std::fopen(p.c_str(), "wb");
            for (size_t i = 0; i < n; i++) {
                std::fputc('x', f);
            }
            std::fclose(f);
        };
        put(root / "Joe Hisaishi/Spirited Away/01 One Summer Day.flac", 100);
        put(root / "Joe Hisaishi/Spirited Away/02 The Dragon Boy.FLAC", 50);
        put(root / "Joe Hisaishi/Spirited Away/cover.jpg", 7);
        put(root / "Compilation/a.mp3", 10);
        put(root / ".Trash/Old/gone.mp3", 10);
        put(root / "Empty/notes.txt", 3);
        put(root / "Alone.ogg", 4);
        auto song = [](const std::string& e) {
            const auto x = beam::lower(e);
            return x == ".flac" || x == ".mp3" || x == ".ogg";
        };
        const auto list = beam::albums(root, song);
        CHECK(list.size() == 3);
        CHECK(list.size() == 3 && list[0].title == "Alone" && list[0].songs == 1 && list[0].bytes == 4);
        CHECK(list.size() == 3 && list[1].title == "Compilation" && list[1].artist.empty());
        CHECK(list.size() == 3 && list[2].title == "Spirited Away" && list[2].artist == "Joe Hisaishi" &&
              list[2].songs == 2 && list[2].bytes == 157);
        fs::remove_all(root);
    }
    if (failures) {
        return 1;
    }
    std::printf("beam: ok\n");
    return 0;
}
