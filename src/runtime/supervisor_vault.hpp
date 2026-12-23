#pragma once
// runtime/save_library.py's SaveLibrary as the game menu uses it: numbered checkpoint slots per game and engine,
// immutable objects named by their SHA-256 and an atomic catalog. The ZIP export (deflate) runs save_library.py.
#include "supervisor_util.hpp"

namespace rgds::run::sup {

constexpr long long MAX_STATE = 128LL * 1024 * 1024;

inline std::string local_minutes(double seconds) {
    time_t t = time_t(seconds);
    struct tm tm{};
    ::localtime_r(&t, &tm);
    char buffer[32];
    std::strftime(buffer, sizeof buffer, "%Y-%m-%d %H:%M", &tm);
    return buffer;
}

// save_library.copy_file: a durable copy through a temporary beside the destination.
inline void durable_copy(const fs::path& source, const fs::path& destination) {
    make_dirs(destination.parent_path());
    auto content = read_file(source);
    if (!content) {
        throw_errno(source.string());
    }
    atomic_write(destination, *content, true, ".save-");
    fsync_dir(destination.parent_path());
}

class SaveLibrary {
public:
    fs::path data, rom, game, root, canonical, app;
    std::string core, build;

    SaveLibrary(const fs::path& data_, const fs::path& rom_, const std::string& core_, const std::string& build_,
                const fs::path& app_ = {})
        : data(data_), rom(rom_), app(app_), core(core_), build(build_) {
        if (!known_core(core)) {
            throw LaunchError("Unknown emulator.");
        }
        game = data / "library" / game_key(rom);
        root = game / "slots" / core;
        make_dirs(root);
        canonical = game / ("auto-" + core + ".dss");
    }

    struct Lock {
        int fd = -1;

        ~Lock() {
            if (fd >= 0) {
                ::flock(fd, LOCK_UN);
                ::close(fd);
            }
        }
    };

    std::unique_ptr<Lock> lock() {
        auto l = std::make_unique<Lock>();
        l->fd = ::open((root / "lock").c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (l->fd < 0) {
            throw_errno((root / "lock").string());
        }
        if (::flock(l->fd, LOCK_EX | LOCK_NB) != 0) {
            throw LaunchError("Another save operation is running.");
        }
        return l;
    }

    Json catalog() const {
        auto path = root / "catalog.json";
        auto text = read_file(path);
        if (!text) {
            if (!path_exists(path)) {
                Json c;
                c["schema"] = 1;
                c["slots"] = Json::Object{};
                c["undo"] = Json::Object{};
                return c;
            }
            throw_errno(path.string());
        }
        Json value;
        try {
            value = json_parse(*text);
        } catch (const std::exception&) {
            throw LaunchError("Save catalog needs recovery.");
        }
        auto schema = value.find("schema"), slots = value.find("slots");
        if (!schema || !schema->is_int() || schema->integer() != 1 || !slots || !slots->is_object()) {
            throw LaunchError("Save catalog needs recovery.");
        }
        return value;
    }

    static const Json* slot_row(const Json& c, int slot) { return c.find("slots")->find(std::to_string(slot)); }

    void commit(const Json& value) {
        atomic_write(root / "catalog.json", json_dumps(value), true, ".save-");
        fsync_dir(root);
        publish(value);
    }

    void publish() { publish(catalog()); }

    void publish(const Json& value) {
        OrderedFields out = {{"core", core}};
        for (int i = 0; i < 9; i++) {
            auto row = slot_row(value, i);
            bool present = row && row->is_object() && !row->object().empty();
            out.emplace_back("slot_" + std::to_string(i), present ? row->string_or("created") : "");
            out.emplace_back("image_" + std::to_string(i),
                             present ? (root / "objects" / row->string_or("object") / "preview.bmp").string() : "");
        }
        auto [created, image] = auto_row();
        out.emplace_back("slot_9", created);
        out.emplace_back("image_9", image);
        auto truthy = [](const Json* j) {
            if (!j || j->is_null()) {
                return false;
            }
            if (j->is_object()) {
                return !j->object().empty();
            }
            if (j->is_bool()) {
                return j->boolean();
            }
            return true;
        };
        out.emplace_back("undo", truthy(value.find("undo")) ? "1" : "0");
        out.emplace_back("undo_load", truthy(value.find("undo_load")) ? "1" : "0");
        write_fields(root / "index.ini", out, false);
    }

    std::pair<std::string, std::string> auto_row() const {
        struct stat st{};
        if (::stat(canonical.c_str(), &st) != 0) {
            return {"", ""};
        }
        if (is_link(canonical) || !(0 < st.st_size && st.st_size <= MAX_STATE)) {
            return {"", ""};
        }
        auto created = local_minutes(double(st.st_mtime));
        auto preview = root / "auto-preview.bmp";
        try {
            if (!is_file(preview) || mtime_ns(preview) < mtime_ns(canonical)) {
                auto bmp = state_thumbnail(canonical);
                if (!bmp) {
                    unlink_ok(preview);
                } else {
                    write_then_replace(fs::path(preview.string() + ".partial"), preview, *bmp);
                }
            }
        } catch (const OsError&) {
            return {created, ""};
        }
        return {created, is_file(preview) ? preview.string() : ""};
    }

    fs::path checked(const Json* row) const {
        auto object = row ? row->string_or("object") : "";
        bool hex = object.size() == 64 && std::all_of(object.begin(), object.end(), [](char c) {
                       return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                   });
        if (!hex) {
            throw LaunchError("Invalid save object.");
        }
        auto path = root / "objects" / object / "checkpoint.dss";
        if (is_link(path) || !is_file(path) || !(0 < size_of(path) && size_of(path) <= MAX_STATE) ||
            sha256_file(path) != object) {
            throw LaunchError("Save verification failed.");
        }
        return path;
    }

    Json make_object(const fs::path& source, const std::optional<fs::path>& screenshot = std::nullopt) {
        if (is_link(source) || !is_file(source) || !(0 < size_of(source) && size_of(source) <= MAX_STATE)) {
            throw LaunchError("No valid checkpoint is available.");
        }
        auto sha = sha256_file(source);
        auto folder = root / "objects" / sha;
        if (!path_exists(folder)) {
            std::string templ = (root / ".object-XXXXXX").string();
            std::vector<char> name(templ.begin(), templ.end());
            name.push_back('\0');
            if (!::mkdtemp(name.data())) {
                throw_errno(templ);
            }
            fs::path stage(name.data());
            try {
                durable_copy(source, stage / "checkpoint.dss");
                if (sha256_file(stage / "checkpoint.dss") != sha) {
                    throw LaunchError("Checkpoint changed while copying.");
                }
                if (screenshot && is_file(*screenshot) && size_of(*screenshot) <= 4 * 1024 * 1024) {
                    durable_copy(*screenshot, stage / "preview.bmp");
                }
                ::mkdir((root / "objects").c_str(), 0777);
                fsync_dir(stage);
                if (::rename(stage.c_str(), folder.c_str()) != 0) {
                    throw_errno(stage.string());
                }
                fsync_dir(folder.parent_path());
            } catch (...) {
                std::error_code ec;
                if (path_exists(stage)) {
                    fs::remove_all(stage, ec);
                }
                throw;
            }
        }
        Json row;
        row["object"] = sha;
        row["created"] = local_minutes(wall_time());
        row["build"] = build;
        checked(&row);
        return row;
    }

    void store(int slot, bool overwrite, const std::optional<fs::path>& screenshot) {
        if (slot < 0 || slot >= 9) {
            throw LaunchError("Invalid save slot.");
        }
        auto held = lock();
        auto c = catalog();
        auto key = std::to_string(slot);
        auto existing = slot_row(c, slot);
        if (existing && !overwrite) {
            throw LaunchError("Confirm overwriting this slot.");
        }
        auto row = make_object(canonical, screenshot);
        Json undo;
        undo["slot"] = key;
        undo["previous"] = existing ? *existing : Json();
        c["undo"] = undo;
        c["slots"][key] = row;
        commit(c);
    }

    void stage_load(int slot) {
        auto held = lock();
        auto c = catalog();
        auto row = slot_row(c, slot);
        if (!row || (row->is_object() && row->object().empty())) {
            throw LaunchError("This slot is empty.");
        }
        auto target = checked(row);
        c["undo_load"] = make_object(canonical);
        commit(c);
        durable_copy(target, canonical);
    }

    void undo_load() {
        auto held = lock();
        auto c = catalog();
        auto target = checked(c.find("undo_load"));
        c["undo_load"] = make_object(canonical);
        commit(c);
        durable_copy(target, canonical);
    }

    void remove(int slot) {
        if (slot < 0 || slot >= 9) {
            throw LaunchError("Invalid save slot.");
        }
        auto held = lock();
        auto c = catalog();
        auto key = std::to_string(slot);
        auto& slots = c["slots"].object();
        Json row;
        bool found = false;
        for (auto it = slots.begin(); it != slots.end(); ++it) {
            if (it->first == key) {
                row = it->second;
                found = !(row.is_object() && row.object().empty()) && !row.is_null();
                slots.erase(it);
                break;
            }
        }
        if (!found) {
            throw LaunchError("This slot is empty.");
        }
        Json undo;
        undo["slot"] = key;
        undo["previous"] = row;
        c["undo"] = undo;
        commit(c);
    }

    void undo_write() {
        auto held = lock();
        auto c = catalog();
        auto u = c.find("undo");
        auto key = u ? u->string_or("slot") : "";
        if (key.size() != 1 || key[0] < '0' || key[0] > '8') {
            throw LaunchError("Nothing to undo.");
        }
        auto current_ptr = c.find("slots")->find(key);
        Json current = current_ptr ? *current_ptr : Json();
        auto previous = u->find("previous");
        bool restore = previous && !previous->is_null() && !(previous->is_object() && previous->object().empty());
        if (restore) {
            checked(previous);
            Json keep = *previous;
            c["slots"][key] = keep;
        } else {
            auto& slots = c["slots"].object();
            slots.erase(std::remove_if(slots.begin(), slots.end(), [&](auto& kv) { return kv.first == key; }),
                        slots.end());
        }
        Json undo;
        undo["slot"] = key;
        undo["previous"] = current;
        c["undo"] = undo;
        commit(c);
    }

    // SaveLibrary.export: a ZIP in userdata/exports, by save_library.py (deflate is not worth a C++ copy).
    void export_slot(int slot) {
        if (app.empty()) {
            throw LaunchError("Export is unavailable.");
        }
        static const char* code =
            "import sys; from pathlib import Path; sys.path.insert(0, sys.argv[1]); from save_library import SaveLibrary\n"
            "try: SaveLibrary(Path(sys.argv[2]), Path(sys.argv[3]), sys.argv[4], sys.argv[5]).export(int(sys.argv[6]))\n"
            "except (OSError, ValueError, KeyError) as e: print(e, file=sys.stderr); sys.exit(3)\n";
        SpawnOptions options;
        options.capture_stdout = true;
        auto child = Child::spawn({"python3", "-B", "-c", code, (app / "runtime").string(), data.string(), rom.string(),
                                   core, build, std::to_string(slot)},
                                  options);
        std::string out;
        while (auto chunk = read_some(child.stdout_fd, 4096)) {
            if (chunk->empty()) {
                break;
            }
            out += *chunk;
        }
        ::close(child.stdout_fd);
        child.stdout_fd = -1;
        auto result = child.wait().value_or(1);
        if (result != 0) {
            throw LaunchError(strip(out).empty() ? "Export failed." : split_lines(strip(out)).back());
        }
    }

    Json slots() const { return *catalog().find("slots"); }

    // The file slot-load (a slot) or slot-undo-load (none) would put in the save point's place.
    fs::path load_target(std::optional<int> slot) const {
        auto c = catalog();
        return checked(slot ? slot_row(c, *slot) : c.find("undo_load"));
    }
};

} // namespace rgds::run::sup
