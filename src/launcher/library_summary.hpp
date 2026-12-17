#pragma once
#include "launcher/collection_filter.hpp"
#include "launcher/play_journal.hpp"
#include <array>
#include <ctime>
#include <fstream>
#include <set>

namespace rgds {
// Read historical records once off the UI thread, never from a draw callback.
class LibrarySummary {
public:
    struct Group {
        uint64_t games = 0, played = 0, sessions = 0, seconds = 0;
        std::string last_date, last_title;
        std::optional<Game> last_game;
    };

    struct Entry {
        std::string title;
        uint64_t seconds = 0, sessions = 0;
        Game game;
        int days_ago = -1; // since it was last played, in local days; -1 unknown
    };

    // The session history (sessions.tsv beside each game's stats.ini), by local day.
    struct Activity {
        static constexpr int days = 28;
        std::array<uint64_t, days> seconds{}; // [days - 1] is today
        uint64_t longest = 0, logged = 0;     // the longest session; sessions in the history
        int streak = 0, best_streak = 0;      // days in a row with a game; today may still be open
        int weekday = 0;                      // today's, 0 = Sunday

        uint64_t week(int back) const { // the 7 days ending `back` weeks ago
            uint64_t sum = 0;
            for (int i = 0; i < 7; i++) {
                sum += seconds[size_t(days - 1 - back * 7 - i)];
            }
            return sum;
        }
    };

    struct Result {
        unsigned generation = 0;
        std::array<Group, 3> groups{};
        std::vector<Entry> most_played;
        std::vector<Game> recent_games;
        Activity activity;
        uint64_t photos = 0, unlocks = 0;
        // Retain only this month's distinct dates. A launcher left open across midnight
        // must show a fresh challenge on the first, even before another game runs.
        std::vector<long> month_dates;

        uint64_t month_days(std::time_t now) const {
            std::tm t{};
            if (!localtime_r(&now, &t)) {
                return 0;
            }
            const long today = journal_local_day(t);
            return std::count_if(month_dates.begin(), month_dates.end(),
                                 [&](long day) { return day > today - t.tm_mday && day <= today; });
        }

        bool early_start = false;
        std::vector<std::pair<std::string, uint64_t>> systems; // time by system id, most first
        JournalT<Game> journal; // sittings, unlocks and pictures by day (play_journal.hpp)
    };

    // stats.ini's last_played: a UTC ISO time from the runtime ("2026-10-29T08:15:00+00:00").
    static std::optional<std::time_t> utc_moment(const std::string& text) {
        std::tm t{};
        int fields = std::sscanf(text.c_str(), "%d-%d-%dT%d:%d:%d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour,
                                 &t.tm_min, &t.tm_sec);
        if (fields < 3) {
            return {};
        }
        t.tm_year -= 1900;
        t.tm_mon -= 1;
        return timegm(&t);
    }

private:
    struct Request {
        fs::path data;
        std::vector<Game> games;
        unsigned generation;
    };

    std::optional<Request> queued;
    std::future<Result> worker;
    std::shared_ptr<std::atomic<bool>> cancelled;
    unsigned generation = 0;

public:
    ~LibrarySummary() { cancel(); }

    void cancel() {
        ++generation;
        if (cancelled) {
            *cancelled = true;
        }
        queued.reset();
    }

    void request(const fs::path& data, const std::vector<Game>& games) {
        cancel();
        queued = Request{data, games, generation};
    }

    std::optional<Result> poll() {
        std::optional<Result> ready;
        if (worker.valid()) {
            if (worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
                return {};
            }
            auto result = worker.get();
            if (result.generation == generation) {
                ready = std::move(result);
            }
        }
        if (queued) {
            auto request = std::move(*queued);
            queued.reset();
            cancelled = std::make_shared<std::atomic<bool>>(false);
            worker = std::async(std::launch::async, [request = std::move(request), stop = cancelled] {
                Result result;
                result.generation = request.generation;
                LibraryCache cache(request.data, 1);
                std::vector<std::pair<std::string, Game>> recent;
                std::map<std::string, uint64_t> by_system;
                std::set<long> played_days;
                const std::time_t now = std::time(nullptr);
                const long today = journal_local_day(now);
                long month_start;
                {
                    std::tm t{};
                    localtime_r(&now, &t);
                    result.activity.weekday = t.tm_wday;
                    month_start = today - t.tm_mday + 1;
                }
                auto& activity = result.activity;
                // The Album's pictures by game folder, read once (screenshots.py writes album.tsv: path, key, ...).
                std::map<std::string, std::vector<JournalShot>> album;
                bool album_read = false;
                std::vector<JournalSource<Game>> journal_sources;
                for (const auto& game : request.games) {
                    if (*stop) {
                        return result;
                    }
                    auto stats = cache.stats(game);
                    bool favourite = cache.options(game).favourite;
                    if (!game.demo && !stats.last_played.empty()) {
                        auto at = std::find_if(recent.begin(), recent.end(),
                                               [&](const auto& item) { return stats.last_played > item.first; });
                        if (at != recent.end() || recent.size() < 8) {
                            recent.insert(at, {stats.last_played, game});
                            if (recent.size() > 8) {
                                recent.pop_back();
                            }
                        }
                    }
                    if (stats.seconds) {
                        by_system[game.system] += stats.seconds;
                    }
                    if (stats.sessions) {
                        const fs::path folder = cache.player_folder(game);
                        if (!album_read) {
                            album_read = true;
                            std::ifstream index(folder.parent_path().parent_path() / "screenshots/album.tsv");
                            for (std::string line; std::getline(index, line);) {
                                const auto tab = line.find('\t');
                                if (tab == std::string::npos) {
                                    continue;
                                }
                                const auto end = line.find('\t', tab + 1);
                                const fs::path png = line.substr(0, tab);
                                const long long at = journal::shot_time(png.filename().string());
                                if (!at || png.extension() != ".png") {
                                    continue;
                                }
                                auto& shots =
                                    album[line.substr(tab + 1, end == std::string::npos ? end : end - tab - 1)];
                                if (shots.size() < 2000) {
                                    shots.push_back(
                                        {at, (png.parent_path() / (png.stem().string() + ".thumb.bmp")).string()});
                                }
                            }
                        }
                        std::ifstream history(folder / "sessions.tsv");
                        JournalSource<Game> source;
                        source.game = game;
                        source.key = folder.filename().string();
                        source.title = cache.metadata(game).info["title"];
                        if (source.title.empty()) {
                            source.title = library_title(game.title);
                        }
                        source.sessions = journal::read_sessions(history);
                        source.complete = !source.sessions.empty() && stats.sessions <= source.sessions.size();
                        {
                            std::ifstream unlocked(folder / "achievements.tsv");
                            if (unlocked) {
                                source.unlocks = journal::read_unlocks(unlocked);
                            }
                        }
                        if (auto found = album.find(source.key); found != album.end()) {
                            source.shots = found->second;
                        }
                        result.photos += source.shots.size();
                        result.unlocks += source.unlocks.size();
                        for (const auto& row : source.sessions) {
                            const long long began = row.began, played = row.seconds;
                            const auto start = std::time_t(began);
                            std::tm local{};
                            if (began > now || !localtime_r(&start, &local)) {
                                continue;
                            }
                            result.early_start |= local.tm_hour < 7;
                            activity.logged++;
                            activity.longest = std::max(activity.longest, uint64_t(played));
                            const long day = journal_local_day(local);
                            played_days.insert(day);
                            const long back = today - day;
                            if (back >= 0 && back < Activity::days) {
                                activity.seconds[size_t(Activity::days - 1 - back)] += uint64_t(played);
                            }
                        }
                        if (!source.sessions.empty()) {
                            journal_sources.push_back(std::move(source));
                        }
                    }
                    if (stats.seconds || stats.sessions) {
                        Entry entry{library_title(game.title), stats.seconds, stats.sessions, game};
                        if (auto moment = utc_moment(stats.last_played)) {
                            entry.days_ago = int(std::max(0L, today - journal_local_day(*moment)));
                        }
                        auto before = [](const Entry& a, const Entry& b) {
                            return a.seconds != b.seconds     ? a.seconds > b.seconds
                                   : a.sessions != b.sessions ? a.sessions > b.sessions
                                                              : a.title < b.title;
                        };
                        auto at = std::lower_bound(result.most_played.begin(), result.most_played.end(), entry, before);
                        if (at != result.most_played.end() || result.most_played.size() < 5) {
                            result.most_played.insert(at, std::move(entry));
                            if (result.most_played.size() > 5) {
                                result.most_played.pop_back();
                            }
                        }
                    }
                    for (size_t i = 0; i < 3; i++) {
                        if ((i == 1 && !favourite) || (i == 2 && stats.last_played.empty())) {
                            continue;
                        }
                        auto& group = result.groups[i];
                        group.games++;
                        group.seconds += stats.seconds;
                        group.sessions += stats.sessions;
                        if (stats.sessions || stats.seconds || !stats.last_played.empty()) {
                            group.played++;
                        }
                        if (stats.last_played > group.last_date) {
                            group.last_date = stats.last_played;
                            group.last_game = game;
                            auto& info = cache.metadata(game);
                            group.last_title = info.info["title"];
                            if (group.last_title.empty()) {
                                group.last_title = library_title(game.title);
                            }
                        }
                    }
                }
                for (auto& entry : recent) {
                    result.recent_games.push_back(std::move(entry.second));
                }
                {
                    // RGDS_JOURNAL_RECAP=<year> shows that year's recap whatever the date (previews, tests).
                    const char* forced = std::getenv("RGDS_JOURNAL_RECAP");
                    const int year = forced && *forced ? std::atoi(forced) : journal::recap_year(now);
                    result.journal = journal::build(std::move(journal_sources), year);
                }
                result.systems.assign(by_system.begin(), by_system.end());
                std::stable_sort(result.systems.begin(), result.systems.end(),
                                 [](const auto& a, const auto& b) { return a.second > b.second; });
                // Streaks: runs of consecutive days; the current one may end yesterday, today is not over.
                long run = 0, previous = 0;
                for (long day : played_days) {
                    if (day >= month_start && day <= today) {
                        result.month_dates.push_back(day);
                    }
                    run = run && day == previous + 1 ? run + 1 : 1;
                    previous = day;
                    activity.best_streak = std::max(activity.best_streak, int(run));
                }
                if (!played_days.empty() && previous >= today - 1) {
                    activity.streak = int(run);
                }
                return result;
            });
        }
        return ready;
    }
};
}
