#pragma once

// A projection of the current profile's library and Nearby album. No second history to sync or erase.
namespace {
struct PassportStamp {
    const char* title;
    const char* goal;
    SettingsIcon icon;
    uint64_t value, target;

    enum Style {
        Count,
        Duration,
        Monthly
    } style = Count;

    bool earned() const { return value >= target; }
};

std::array<PassportStamp, 12> passport_book(const LibrarySummary::Result& stats, size_t friends) {
    using I = SettingsIcon;
    const auto& all = stats.groups[0];
    return {{
        {"First steps", "Play your first game.", I::Play, all.played, 1},
        {"Explorer", "Play 10 different games.", I::Cartridge, all.played, 10},
        {"World tour", "Play on 5 different systems.", I::Library, stats.systems.size(), 5},
        {"Early bird", "Start a game before 7 AM.", I::Sun, stats.early_start, 1},
        {"Regular", "Play on 3 days in a row.", I::Refresh, uint64_t(stats.activity.best_streak), 3},
        {"Time flies", "Reach 10 hours of playtime.", I::Clock, all.seconds, 36000, PassportStamp::Duration},
        {"Snapshot", "Take a screenshot in a game.", I::Camera, stats.photos, 1},
        {"Archivist", "Collect 100 game screenshots.", I::Art, stats.photos, 100},
        {"Spark", "Unlock a RetroAchievement.", I::Spark, stats.unlocks, 1},
        {"Collector", "Unlock 25 RetroAchievements.", I::Heart, stats.unlocks, 25},
        {"Hello!", "Make a friend in Nearby.", I::People, friends, 1},
        {"This month", "Play on 7 different days this month.", I::Book, stats.month_days(std::time(nullptr)), 7,
         PassportStamp::Monthly},
    }};
}
} // namespace

void App::open_passport() {
    passport_at = s.GetTicks();
    passport = {};
    settings.page = Page::Passport;
    settings.focus = 0;
    emit_sound(MenuCue::Open);
    dirty = true;
}

void App::passport_touch(int x, int y) {
    const int people = int(nearby.friends.size());
    if (passport.friends && people > 12 && x >= 426 && x < 612 && y >= 14 && y < 62) {
        passport.turn(1, people);
    } else if (x >= 24 && x < 616 && y >= 86 && y < 416) {
        const int cell = (y - 86) / 110 * 4 + (x - 24) / 148;
        passport.select(passport.index(people) / 12 * 12 + cell, people);
    } else {
        return;
    }
    passport_at = s.GetTicks();
    dirty = true;
}

void App::passport_action(int code) {
    if (code == 3) {
        settings.page = Page::Statistics;
    } else if (code == 2 || code == 4) {
        open_journal();
    } else {
        passport.move(code, int(nearby.friends.size()));
        passport_at = s.GetTicks();
    }
    dirty = true;
}

void App::passport_top(SDL_Renderer* r, int y) {
    settings_card(r, 24, y + top_card_y, 592, top_card_h);
    const Profile fallback{};
    const Profile& player = profiles.profiles().empty() ? fallback : active_profile();
    draw_profile_tile(r, player, 48, y + 88, 104);
    label(r, "CORE Passport", 174, y + 87, 18, "accent", 390);
    raw_label(r, !player.name.empty() ? player.name : locale.text("Player"), 174, y + 110, 32, "ink", 334);
    // A pocket-sized travelling companion. One hop per selection, then let the screen sleep.
    const auto now = s.GetTicks();
    const double phase = preferences.animations ? std::min(1., (now - passport_at) / 420.) : 1.;
    if (phase < 1.) {
        micro_until = std::max(micro_until, now + 40);
    }
    const int top = y + 100 - int(14 * std::sin(phase * 3.14159));
    constexpr const char* traveller[] = {
        "  ##      ##  ", " #oo#    #oo# ", " #ooo####ooo# ", " #oooooooooo# ", "#oooooooooooo#", "#ooo#oooo#ooo#",
        "#ooo#oooo#ooo#", "#oppowwwwoppo#", "#oowww##wwwoo#", " #owwwwwwwwo# ", "  #aaaaaaaa#  ", "   ##    ##   ",
    };
    fill_round(r, 528, y + 144, 52, 8, 4, theme.at("line"));
    for (int row = 0; row < 12; ++row) {
        for (int col = 0; col < 14; ++col) {
            const char dot = traveller[row][col];
            if (dot != ' ') {
                const Color colour = dot == '#'   ? Color{58, 48, 68}
                                     : dot == 'o' ? Color{255, 177, 80}
                                     : dot == 'w' ? Color{255, 247, 219}
                                     : dot == 'p' ? Color{239, 105, 98}
                                                  : theme.at("accent");
                tint_rect(r, 526 + col * 4, top + row * 4, 4, 4, colour);
            }
        }
    }
    const auto& all = summary.groups[0];
    if (!summary_ready) {
        wrapped(r, "Preparing your statistics…", 48, y + 220, 22, 540, 2);
        return;
    }
    const auto most = summary.most_played.empty() ? locale.text("No games yet") : summary.most_played.front().title;
    raw_label(r, locale.text("Most played") + "  ·  " + most, 174, y + 158, 18, "muted", 410);
    const auto book = passport_book(summary, nearby.friends.size());
    const auto earned = std::count_if(book.begin(), book.end(), [](const auto& stamp) { return stamp.earned(); });
    auto stat = [&](int x, const char* title, const std::string& value) {
        raw_label(r, value, x, y + 211, 24, "ink", 132);
        label(r, title, x, y + 245, 16, "muted", 132);
    };
    stat(48, "Playtime", playtime_span(all.seconds));
    stat(192, "Games", std::to_string(all.played));
    stat(330, "Unlocks", std::to_string(summary.unlocks));
    stat(470, "Stamps", std::to_string(earned) + " / 12");
    for (int x = 48; x < 590; x += 14) {
        rect(r, x, y + 287, 8, 2, "line");
    }
    const int passport_index = passport.index(int(nearby.friends.size()));
    if (passport.friends) {
        if (passport_index >= int(nearby.friends.size())) {
            wrapped(r, "Make a friend in Nearby to see their card here.", 48, y + 320, 22, 540, 3);
            return;
        }
        const auto& who = nearby.friends[size_t(passport_index)];
        beam_avatar(r, 100, y + 375, 42, who.name, who.colour, false);
        raw_label(r, who.name, 170, y + 310, 26, "ink", 410);
        raw_label(r, locale.text("Friends since " + who.since), 170, y + 353, 19, "muted", 410);
        if (auto it = nearby.album.find(who.key); it != nearby.album.end()) {
            raw_label(r, playtime_days(it->second.days) + "  ·  " + it->second.day, 170, y + 390, 20, "accent", 410);
        }
        return;
    }
    const auto& stamp = book[size_t(passport_index)];
    label(r, stamp.title, 48, y + 308, 26, "ink", 350);
    const bool hours = stamp.style == PassportStamp::Duration;
    const auto progress = stamp.earned() ? locale.text("Earned")
                          : hours        ? playtime_span(stamp.value) + " / " + playtime_span(stamp.target)
                                         : std::to_string(stamp.value) + " / " + std::to_string(stamp.target);
    raw_label(r, progress, 590 - std::min(164, label_width(progress, 20, false)), y + 312, 20, "accent", 164);
    wrapped(r, stamp.goal, 48, y + 352, 20, 542, 2);
    if (stamp.style == PassportStamp::Monthly) {
        for (int day = 0; day < 7; ++day) {
            const int x = 48 + day * 78;
            const bool done = uint64_t(day) < stamp.value;
            round_rect(r, x, y + 408, 72, 32, 10, done ? "accent" : "slot");
            if (done) {
                ui_icon(r, SettingsIcon::Check, x + 36, y + 424, 18, "on_accent");
            }
        }
        return;
    }
    round_rect(r, 48, y + 424, 542, 10, 5, "slot");
    if (stamp.value) {
        round_rect(r, 48, y + 424, std::max(10, int(542 * std::min(stamp.value, stamp.target) / stamp.target)), 10, 5,
                   "accent");
    }
}

void App::passport_bottom(SDL_Renderer* r, int y) {
    const int count = passport.count(int(nearby.friends.size()));
    const int passport_index = passport.index(int(nearby.friends.size()));
    const int start = passport_index / 12 * 12;
    settings_header(r, y, passport.friends ? "Friends" : "Stamp book", 340);
    if (!passport.friends && summary_ready) {
        const auto month = journal_month(std::time(nullptr), true);
        raw_label(r, month, 606 - std::min(195, label_width(month, 18, false)), y + 26, 18, "muted", 195);
    }
    if (passport.friends && count > 12) {
        secondary_button(r, 426, y + 14, 186, 48, 14, false);
        raw_label(r, std::to_string(start / 12 + 1) + " / " + std::to_string((count + 11) / 12), 474, y + 24, 20, "ink",
                  100);
        ui_icon(r, SettingsIcon::Chevron, 580, y + 38, 22, "accent");
    }
    if (!count) {
        ui_icon(r, SettingsIcon::People, 320, y + 214, 56, "muted");
        centered(r, "No friends yet", y + 265, 2, "muted");
    }
    const auto book = passport_book(summary, nearby.friends.size());
    constexpr Color hues[] = {{43, 149, 126}, {73, 125, 211}, {170, 91, 180}, {212, 128, 37},
                              {69, 150, 89},  {103, 96, 201}, {203, 83, 111}, {37, 146, 178},
                              {201, 137, 37}, {210, 86, 100}, {79, 120, 201}, {56, 158, 126}};
    for (int i = 0; i < 12 && start + i < count; ++i) {
        const int cx = 98 + i % 4 * 148, cy = y + 126 + i / 4 * 110;
        const bool selected = start + i == passport_index;
        if (selected) {
            round_rect(r, cx - 71, cy - 39, 142, 105, 16, "accent");
        }
        round_rect(r, cx - 68, cy - 36, 136, 99, 13, selected ? "focus" : "panel");
        std::string title;
        if (passport.friends) {
            const auto& who = nearby.friends[size_t(start) + size_t(i)];
            beam_avatar(r, cx, cy, 26, who.name, who.colour, false);
            title = who.name;
        } else {
            const auto& stamp = book[size_t(i)];
            const bool earned = summary_ready && stamp.earned();
            const Color ink = earned ? hues[i] : theme.at("line");
            const Color paper = blend(theme.at("panel"), ink, earned ? 22 : 8);
            // Perforated rim around each seal.
            for (int dot = 0; dot < 16; ++dot) {
                const double angle = dot * 3.14159265 / 8;
                fill_round(r, cx - 5 + int(26 * std::cos(angle)), cy - 5 + int(26 * std::sin(angle)), 10, 10, 5, ink);
            }
            fill_round(r, cx - 27, cy - 27, 54, 54, 27, ink);
            fill_round(r, cx - 24, cy - 24, 48, 48, 24, paper);
            ui_icon(r, stamp.icon, cx, cy, 28, earned ? "ink" : "muted");
            if (earned) {
                round_rect(r, cx + 17, cy + 10, 22, 22, 11, "accent");
                ui_icon(r, SettingsIcon::Check, cx + 28, cy + 21, 14, "on_accent");
            }
            if (summary_ready && !earned && stamp.value) {
                // A small progress bar makes goals within reach easy to spot.
                round_rect(r, cx - 46, cy + 56, 92, 4, 2, "line");
                round_rect(r, cx - 46, cy + 56, std::max(4, int(92 * stamp.value / stamp.target)), 4, 2, "accent");
            }
            title = locale.text(stamp.title);
        }
        raw_label(r, title, cx - std::min(122, label_width(title, 16, false)) / 2, cy + 32, 16, "ink", 122);
    }
}
