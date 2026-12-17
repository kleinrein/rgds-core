#pragma once
#include "launcher/model.hpp"
#include <charconv>
#include <array>
#include <string_view>
#include <sstream>

namespace rgds {
// A directory name, never a path supplied by a preferences file.
inline bool world_id(const std::string& id) {
    return !id.empty() && id.size() <= 48 &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_") == std::string::npos;
}

struct WorldLayer {
    enum class Shape {
        Glow,
        Spark,
        Block,
        Bubble
    };
    enum class Event {
        Idle,
        Select,
        Unlock,
        Launch
    };
    Event event;
    Shape shape;
    Color colour;
    int delay, duration, x, y, to_x, to_y, size, end_size, alpha, end_alpha;
};

// The same 640 x 960 stage is used on both models. Only bounded primitives can be scheduled.
inline std::vector<WorldLayer> load_layers(const fs::path& path) {
    std::vector<WorldLayer> layers;
    if (!fs::exists(path)) {
        return layers;
    }
    if (fs::file_size(path) > 8192) {
        throw std::runtime_error("Scene too large");
    }
    std::ifstream f(path);
    for (std::string line; std::getline(f, line);) {
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::istringstream in(line);
        std::string event, shape, rgb, extra;
        WorldLayer l{};
        if (!(in >> event >> shape >> rgb >> l.delay >> l.duration >> l.x >> l.y >> l.to_x >> l.to_y >> l.size >>
              l.end_size >> l.alpha >> l.end_alpha) ||
            (in >> extra) || layers.size() >= 32 || rgb.size() != 6 ||
            rgb.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos || l.delay < 0 || l.delay > 60000 ||
            l.duration < 60 || l.duration > 60000 || l.x < 0 || l.x > 639 || l.to_x < 0 || l.to_x > 639 || l.y < 0 ||
            l.y > 959 || l.to_y < 0 || l.to_y > 959 || l.size < 1 || l.size > 60 || l.end_size < 1 || l.end_size > 60 ||
            l.alpha < 0 || l.alpha > 255 || l.end_alpha < 0 || l.end_alpha > 255) {
            throw std::runtime_error("Invalid scene layer");
        }
        const auto value = std::stoul(rgb, nullptr, 16);
        l.colour = {uint8_t(value >> 16), uint8_t(value >> 8), uint8_t(value)};
        using Event = WorldLayer::Event;
        using Shape = WorldLayer::Shape;
        if (event == "idle") {
            l.event = Event::Idle;
        } else if (event == "select" && l.delay + l.duration <= 350) {
            l.event = Event::Select;
        } else if (event == "unlock" && l.delay + l.duration <= 720) {
            l.event = Event::Unlock;
        } else if (event == "launch") {
            l.event = Event::Launch;
        } else {
            throw std::runtime_error("Unknown scene event or timing");
        }
        if (shape == "glow") {
            l.shape = Shape::Glow;
        } else if (shape == "spark") {
            l.shape = Shape::Spark;
        } else if (shape == "block") {
            l.shape = Shape::Block;
        } else if (shape == "bubble") {
            l.shape = Shape::Bubble;
        } else {
            throw std::runtime_error("Unknown scene shape");
        }
        layers.push_back(l);
    }
    return layers;
}

struct WorldRow {
    int y, height, width;
    std::vector<int> slots;
};

struct WorldView {
    bool bottom = false, centered = false;
    int opacity = 64;
};

// Page numbers are persisted, so new launcher pages go at the end of the first block.
// The coverage test checks the order against Page and the two built-in packs.
inline constexpr std::string_view screen_names[] = {
    "Library",
    "Settings",
    "Appearance",
    "Placeholder",
    "Power",
    "Display",
    "LibraryOptions",
    "Scraper",
    "Keyboard",
    "System",
    "Timezone",
    "Sound",
    "QuickMenu",
    "LeaveGame",
    "Network",
    "Wifi",
    "DeviceInfo",
    "Maintenance",
    "Confirm",
    "GameOptions",
    "ShaderPicker",
    "EmulatorOptions",
    "ApplyShader",
    "BootWarning",
    "Startup",
    "Controls",
    "GameArtwork",
    "Statistics",
    "SaveGallery",
    "Discover",
    "RomSetup",
    "DSControls",
    "Microphone",
    "Motion",
    "MenuSounds",
    "Graphics",
    "GameSwitcher",
    "Colours",
    "Cheats",
    "PlayGraphics",
    "GameInfo",
    "Haptics",
    "PortFiles",
    "DisplayOptions",
    "Bluetooth",
    "Homebrew",
    "SystemDefaults",
    "Welcome",
    "ProfilePicker",
    "Profiles",
    "ProfileEdit",
    "ProfileChoose",
    "ProfileGames",
    "ProfileGameRules",
    "PinPad",
    "Achievements",
    "Album",
    "Photo",
    "Files",
    "Rewind",
    "Journal",
    "KidHome",
    "KidMenu",
    "PlayTogether",
    "BatteryHealth",
    "StartingGames",
    "Nearby",
    "Store",
    "StickCalibration",
    "Passport",
    "Home",
    "Systems",
    "ChatLobby",
    "ChatRoom",
    "Music",
    "Videos",
    "Books",
    "Voice",
    "Activity",
    "AlbumViewer",
    "ChatNaming",
};

enum class ScreenLayout {
    Native,
    Cove,
    Island,
    Ledger,
    Ticket
};

struct WorldScreen {
    WorldView view;
    ScreenLayout layout = ScreenLayout::Native;
    std::string icon;
    int pitch = 82;
    int enter_x = 0, enter_y = 0, bend = 0;
};

using WorldScreens = std::array<WorldScreen, std::size(screen_names)>;

inline void load_screens(const fs::path& path, WorldScreens& screens) {
    if (!fs::exists(path)) {
        return;
    }
    if (fs::file_size(path) > 16384) {
        throw std::runtime_error("Oversize screens");
    }
    std::ifstream file(path);
    if (!file) {
        throw std::runtime_error("Unreadable screens");
    }
    for (std::string line; std::getline(file, line);) {
        std::istringstream in(line);
        std::string key, layout, bar, align, extra;
        if (!(in >> key) || key.front() == '#') {
            continue;
        }
        const auto it = std::find(std::begin(screen_names), std::end(screen_names), key);
        WorldScreen item;
        if (it == std::end(screen_names) ||
            !(in >> layout >> item.icon >> bar >> align >> item.view.opacity >> item.pitch >> item.enter_x >>
              item.enter_y >> item.bend) ||
            (in >> extra) || !world_id(item.icon) || (bar != "top" && bar != "bottom") ||
            (align != "center" && align != "left") || item.view.opacity < 0 || item.view.opacity > 160 ||
            item.pitch < 72 || item.pitch > 96 || item.enter_x < -120 || item.enter_x > 120 || item.enter_y < -120 ||
            item.enter_y > 120 || item.bend < -48 || item.bend > 48) {
            throw std::runtime_error("Invalid screen " + key);
        }
        item.layout = layout == "cove"     ? ScreenLayout::Cove
                      : layout == "island" ? ScreenLayout::Island
                      : layout == "ledger" ? ScreenLayout::Ledger
                      : layout == "ticket" ? ScreenLayout::Ticket
                                           : ScreenLayout::Native;
        auto& target = screens[size_t(it - std::begin(screen_names))];
        if (item.layout == ScreenLayout::Native || target.layout != ScreenLayout::Native) {
            throw std::runtime_error("Unknown layout or duplicate screen " + key);
        }
        item.view.bottom = bar == "bottom";
        item.view.centered = align == "center";
        target = std::move(item);
    }
}

struct World {
    enum class Finish {
        Standard,
        Terminal,
        Neon,
        Leather,
        LCD,
        Orchard,
        Frost
    };
    Finish finish = Finish::Standard;
    enum class Unlock {
        None,
        Surf,
        Shutters,
        Decode,
        Horizon,
        Folio,
        Bloom,
        Blizzard
    };
    Unlock unlock = Unlock::None;
    WorldScreens screens{};
    std::map<std::string, WorldView> views;
    std::vector<WorldRow> rows;
    bool current = false, reef = false;
    std::vector<WorldLayer> layers;
    std::map<std::string, fs::path> icons;
    std::string id, name = "CORE Classic", activity_title;
    fs::path root, scene, base, music, hide, paper;
    // One palette per world: its mode=dark or mode=light says how the launcher draws around it.
    // The user's colour mode belongs to CORE Classic.
    Theme palette;
    bool night = false;
    int radius = 14, particles = 0, period = 15;
    int margin = 20, gap = 40;
    int icon_x = 0, icon_y = 0, icon_size = 0, drift = 0;
    bool bubbles = false, orbit = false, glass = false, tide = false;
    bool sparkles = false, centered = false;

    const char* activity_name() const {
        if (!activity_title.empty()) {
            return activity_title.c_str();
        }
        if (reef) {
            return finish == Finish::Terminal ? "Hex Echo" : "Reef Echo";
        }
        if (finish == Finish::Neon) {
            return "Night Mix";
        }
        if (finish == Finish::Leather) {
            return "Music Box";
        }
        if (finish == Finish::Orchard) {
            return "Sun Jam";
        }
        if (finish == Finish::Frost) {
            return "Ice Bells";
        }
        return "Beat Box";
    }
};

inline World load_world(const fs::path& dir) {
    World w;
    w.root = dir;
    for (const char* name :
         {"controls", "key", "camera", "microphone", "compass", "games", "play", "heart", "clock", "settings", "chat",
          "music", "album", "apps", "sun", "sound", "wifi", "display", "power", "files", "profile", "update", "globe",
          "library", "shutdown", "palette", "type", "daylight", "motion", "grid", "contrast", "wallpaper",
          // Optional art for rows that otherwise share a fallback (see App::ui_icon).
          "system", "sliders", "save", "load", "shader", "restart", "home", "battery", "sleep", "vibrate", "touch",
          "info", "trash", "fast", "book", "fish0", "fish1", "fish2", "fish3", "left0", "left1", "left2", "left3"}) {
        const auto path = dir / "icons" / (std::string(name) + ".bmp");
        std::error_code ec;
        if (fs::file_size(path, ec) <= 256 * 1024 && !ec) {
            w.icons.emplace(name, path);
        }
    }
    w.layers = load_layers(dir / "layers.txt");
    w.id = dir.filename().string();
    w.scene = dir / "scene.bmp";
    w.base = dir / "base.bmp";
    for (auto* skin : {&w.hide, &w.paper}) {
        auto path = dir / (skin == &w.hide ? "hide.bmp" : "paper.bmp");
        if (fs::is_regular_file(path) && fs::file_size(path) <= 256 * 1024) {
            *skin = path;
        }
    }
    if (!fs::is_regular_file(w.base) || fs::file_size(w.base) > 3 * 1024 * 1024 || !world_id(w.id) ||
        !fs::is_regular_file(w.scene) || fs::file_size(w.scene) > 8 * 1024 * 1024 ||
        fs::file_size(dir / "world.ini") > 4096) {
        throw std::runtime_error("Invalid world assets");
    }
    std::ifstream input(dir / "world.ini");
    std::map<std::string, std::string> config;
    for (std::string line; std::getline(input, line);) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line.front() == '#') {
            continue;
        }
        auto sep = line.find('=');
        if (sep == std::string::npos || !config.emplace(line.substr(0, sep), line.substr(sep + 1)).second) {
            throw std::runtime_error("Invalid world field");
        }
    }
    auto number = [&](const char* key, int low, int high) {
        const auto& v = config.at(key);
        int n = 0;
        auto end = v.data() + v.size();
        auto parsed = std::from_chars(v.data(), end, n);
        if (parsed.ec != std::errc() || parsed.ptr != end || n < low || n > high) {
            throw std::runtime_error(key);
        }
        return n;
    };
    w.name = config.at("name");
    if (config.size() != 17 + config.count("finish") + config.count("library") + config.count("activity") +
                             config.count("unlock") + config.count("activity_name") ||
        config.at("schema") != "1" || w.name.empty() || w.name.size() > 40 ||
        (config.at("effect") != "sparkles" && config.at("effect") != "embers") ||
        (config.at("anchor") != "center" && config.at("anchor") != "left")) {
        throw std::runtime_error("Invalid world manifest");
    }
    auto choice = [&](const char* key, const char* first, const char* second) {
        const auto& v = config.at(key);
        if (v != first && v != second) {
            throw std::runtime_error(key);
        }
        return v == first;
    };
    if (config.count("activity_name")) {
        // Shown on the Home dock button, the status strip and the activity heading.
        w.activity_title = config.at("activity_name");
        if (w.activity_title.empty() || w.activity_title.size() > 24 ||
            std::any_of(w.activity_title.begin(), w.activity_title.end(),
                        [](unsigned char c) { return c < 32 || c == 127; })) {
            throw std::runtime_error("activity_name");
        }
    }
    if (config.count("finish")) {
        using F = World::Finish;
        w.finish = std::map<std::string, F>{{"terminal", F::Terminal}, {"neon", F::Neon},       {"leather", F::Leather},
                                            {"lcd", F::LCD},           {"orchard", F::Orchard}, {"frost", F::Frost}}
                       .at(config.at("finish"));
    }
    if (config.count("unlock")) {
        using U = World::Unlock;
        w.unlock = std::map<std::string, U>{{"none", U::None},     {"surf", U::Surf},        {"shutters", U::Shutters},
                                            {"decode", U::Decode}, {"horizon", U::Horizon},  {"folio", U::Folio},
                                            {"bloom", U::Bloom},   {"blizzard", U::Blizzard}}
                       .at(config.at("unlock"));
    }
    w.bubbles = choice("settings", "bubbles", "drawers");
    w.orbit = choice("home", "orbit", "shelf");
    w.glass = choice("material", "glass", "paper");
    w.tide = choice("motion", "tide", "snap");
    w.sparkles = config.at("effect") == "sparkles";
    w.centered = config.at("anchor") == "center";
    w.radius = number("radius", 4, 28);
    w.particles = number("particles", 0, 48);
    w.period = number("period", 6, 90);
    w.margin = number("margin", 12, 48);
    w.gap = number("gap", 12, 40);
    w.icon_size = number("icon_size", 24, 144);
    w.drift = number("float", 0, 12);
    const int inset = w.icon_size / 2 + 10 + w.drift;
    w.icon_x = number("icon_x", inset, 640 - inset);
    w.icon_y = number("icon_y", 48 + inset, 385 - inset);
    w.reef = config.count("activity") ? choice("activity", "reef", "beats") : w.orbit;
    w.current = config.count("library") ? choice("library", "current", "rack") : w.orbit;
    const auto layout = dir / "home.txt";
    if (fs::exists(layout)) {
        if (fs::file_size(layout) > 2048) {
            throw std::runtime_error("Oversize home");
        }
        std::ifstream file(layout);
        std::map<std::string, int> actions{{"games", 1},    {"favorites", 2}, {"recent", 3},
                                           {"settings", 0}, {"resume", -1},   {"apps", -2}};
        int bottom = 0;
        for (std::string line; std::getline(file, line);) {
            if (line.empty() || line.front() == '#') {
                continue;
            }
            std::istringstream in(line);
            WorldRow row{};
            if (!(in >> row.y >> row.height >> row.width) || row.y < bottom || row.y > 400 || row.height < 74 ||
                row.height > 400 - row.y || row.width < 98 || row.width > 616 || w.rows.size() >= 4) {
                throw std::runtime_error("Invalid home geometry");
            }
            int count = 0, minimum = w.orbit ? 124 : 74;
            for (std::string key; in >> key;) {
                int id = actions.at(key);
                actions.erase(key);
                row.slots.push_back(id);
                count += id == -2 ? 4 : 1;
                if (!w.orbit && id != -1) {
                    minimum = std::max(minimum, id == -2 ? 86 : 122);
                }
                if (!w.orbit && id == -1 && row.width < 220) {
                    throw std::runtime_error("Narrow resume");
                }
            }
            if (!count || count * 98 + (count - 1) * w.gap > 640 - 2 * w.margin || row.height < minimum ||
                (row.slots.size() > 1 &&
                 (count > int(row.slots.size()) ||
                  (!w.orbit && std::find(row.slots.begin(), row.slots.end(), -1) != row.slots.end())))) {
                throw std::runtime_error("Invalid home row");
            }
            bottom = row.y + row.height;
            w.rows.push_back(row);
        }
        if (!actions.empty()) {
            throw std::runtime_error("Missing home action");
        }
    }
    const auto views = dir / "views.txt";
    if (fs::exists(views)) {
        if (fs::file_size(views) > 4096) {
            throw std::runtime_error("Oversize views");
        }
        std::ifstream f(views);
        for (std::string line; std::getline(f, line);) {
            if (line.empty() || line.front() == '#') {
                continue;
            }
            std::istringstream in(line);
            std::string key, bar, align, extra;
            int alpha;
            if (!(in >> key >> bar >> align >> alpha) || (in >> extra) || (bar != "bottom" && bar != "top") ||
                (align != "left" && align != "center") || alpha < 0 || alpha > 160 ||
                !w.views.emplace(key, WorldView{bar == "bottom", align == "center", alpha}).second) {
                throw std::runtime_error("Invalid view");
            }
        }
    }
    load_screens(dir / "screens.txt", w.screens);
    if (fs::is_directory(dir / "icons")) {
        for (const auto& screen : w.screens) {
            if (!screen.icon.empty() && !w.icons.count(screen.icon)) {
                const auto path = dir / "icons" / (screen.icon + ".bmp");
                std::error_code ec;
                if (fs::file_size(path, ec) <= 256 * 1024 && !ec) {
                    w.icons.emplace(screen.icon, path);
                }
            }
        }
    }
    // palette.ini; a pack from before single palettes keeps its light.ini.
    const auto palette = fs::is_regular_file(dir / "palette.ini") ? dir / "palette.ini" : dir / "light.ini";
    if (!fs::is_regular_file(palette) || fs::file_size(palette) > 4096) {
        throw std::runtime_error("Missing palette");
    }
    {
        std::ifstream file(palette);
        for (std::string line; std::getline(file, line);) {
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            if (line == "mode=dark") {
                w.night = true;
            }
        }
    }
    w.palette = load_theme(palette, w.night ? default_dark_theme() : default_theme());
    if (fs::is_regular_file(dir / "menu.wav")) {
        w.music = dir / "menu.wav";
    }
    return w;
}

inline std::vector<World> discover_worlds(const fs::path& root) {
    std::vector<World> result(1);
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        try {
            if (it->is_directory() && !it->is_symlink()) {
                result.push_back(load_world(it->path()));
            }
        } catch (const std::exception&) {
            // One incomplete installation must not hide the others or block startup.
        }
    }
    std::sort(result.begin() + 1, result.end(), [](const World& a, const World& b) { return a.id < b.id; });
    return result;
}
} // namespace rgds
