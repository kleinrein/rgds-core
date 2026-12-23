#pragma once

// Per-title Tanuki options, read by the emulator after the menu closes.
namespace ctr {
struct Option {
    std::string key, label;
    std::vector<std::string> choices;
    int first = 0, step = 1, initial = 0;

    int index(const std::map<std::string, std::string>& config) const {
        auto it = config.find(key);
        if (it != config.end()) {
            for (int i = 0; i < int(choices.size()); ++i) {
                if (std::to_string(first + i * step) == it->second) {
                    return i;
                }
            }
        }
        return (initial - first) / step;
    }
};

inline std::vector<Option> options(bool display) {
    if (display) {
        std::vector<std::string> channel;
        for (int n = 0; n <= 255; n += 17) {
            channel.push_back(std::to_string(n));
        }
        return {{"position", "Top image", {"Default", "Top", "Bottom", "Center"}},
                {"border", "Border", {"Use Bezel", "Solid color", "Choose PNG"}},
                {"red", "Red", channel, 0, 17},
                {"green", "Green", channel, 0, 17},
                {"blue", "Blue", channel, 0, 17},
                // more of the 3D scene instead of bars above and below it
                {"tall", "Fill screen", {"Off", "In 3D scenes"}, 0, 1, 1}};
    }
    std::vector<Option> rows = {
        {"gain", "Camera and tilt speed", {"25%", "50%", "75%", "100%", "125%", "150%", "175%", "200%"}, 25, 25, 100},
        {"dead",
         "Stick dead zone",
         {"0%", "5%", "10%", "15%", "20%", "25%", "30%", "35%", "40%", "45%", "50%"},
         0,
         5,
         20},
        {"invert", "Invert camera and tilt", {"Off", "Horizontal", "Vertical", "Both"}},
        {"dpad", "D-pad", {"Directions", "C-Stick"}}};
    std::vector<std::string> targets = {"A",
                                        "B",
                                        "X",
                                        "Y",
                                        "L",
                                        "R",
                                        "Select",
                                        "Start",
                                        "Up",
                                        "Down",
                                        "Left",
                                        "Right",
                                        "ZL",
                                        "ZR",
                                        "Tilt with left stick",
                                        "C-Stick with ABXY",
                                        "Swap screens",
                                        "Disabled"};
    for (int i : {12, 13, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}) {
        std::string label = i == 12 ? "L2" : i == 13 ? "R2" : targets[i];
        rows.push_back({"key" + std::to_string(i), label, targets, 0, 1, i});
    }
    return rows;
}

inline bool write(const fs::path& path, const char* data, size_t size) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) {
        return false;
    }
    auto temp = path.string() + ".pending";
    std::ofstream file(temp, std::ios::binary);
    file.write(data, size);
    file.close();
    if (!file) {
        return false;
    }
    fs::rename(temp, path, ec);
    return !ec;
}

// Decode once in the launcher. The engine reads the cached RGBA background
// only on a change, even if the original PNG is on a removable card.
inline bool cache_png(const fs::path& source, const fs::path& dest) {
    std::error_code ec;
    auto size = fs::file_size(source, ec);
    if (ec || size < 33 || size > 16 * 1024 * 1024) {
        return false;
    }
    std::vector<unsigned char> bytes(size);
    std::ifstream input(source, std::ios::binary);
    int w, h, channels;
    if (!input.read(reinterpret_cast<char*>(bytes.data()), size) || std::memcmp(bytes.data(), "\x89PNG\r\n\x1a\n", 8) ||
        !stbi_info_from_memory(bytes.data(), int(size), &w, &h, &channels) || w < 1 || h < 1 || w > 4096 || h > 4096) {
        return false;
    }
    auto* pixels = stbi_load_from_memory(bytes.data(), int(size), &w, &h, &channels, 4);
    if (!pixels) {
        return false;
    }
    std::string rgba(640 * 480 * 4, char(255));
    for (int y = 0; y < 480; ++y) {
        for (int x = 0; x < 640; ++x) {
            auto* p = pixels + 4 * ((y * h / 480) * w + x * w / 640);
            for (int c = 0; c < 3; ++c) {
                rgba[4 * (y * 640 + x) + c] = char(p[c] * p[3] / 255);
            }
        }
    }
    stbi_image_free(pixels);
    return write(dest, rgba.data(), rgba.size());
}
} // namespace ctr

void App::ctr_options(bool display, int focus) {
    const auto path = player_item_folder(model.selected) / "ctr.ini";
    auto config = fields(path);
    auto rows = ctr::options(display);
    std::vector<std::string> names, values;
    for (auto& row : rows) {
        names.push_back(row.label);
        values.push_back(row.choices[row.index(config)]);
    }
    names.push_back(display ? "Reset display" : "Reset controls");
    show_picker(display ? "Position and borders" : "3DS controls", names, focus,
                [this, path, display, config, rows](int i) mutable {
                    auto save = [this, path, display, config, rows, i](int value) mutable {
                        if (i == int(rows.size())) {
                            for (auto& row : rows) {
                                config.erase(row.key);
                            }
                        } else {
                            const auto& row = rows[i];
                            config[row.key] = std::to_string(row.first + value * row.step);
                            if (row.key == "red" || row.key == "green" || row.key == "blue") {
                                config["border"] = "1";
                            }
                            // the engine builds its shaders for it as the game starts
                            if (row.key == "tall" && value) {
                                toast("Fills the screen from the next start of the game");
                            }
                        }
                        std::string text;
                        for (auto& pair : config) {
                            text += pair.first + "=" + pair.second + "\n";
                        }
                        if (!ctr::write(path, text.data(), text.size())) {
                            toast("Could not save 3DS settings");
                        }
                        ctr_options(display, i);
                    };
                    if (i == int(rows.size())) {
                        show_picker("Restore defaults?", {"Cancel", "Reset"}, 0, [save](int n) mutable {
                            if (n) {
                                save(0);
                            }
                        });
                        return;
                    }
                    const auto& row = rows[i];
                    show_picker(row.label, row.choices, row.index(config), [this, path, save, row](int value) mutable {
                        if (row.key != "border" || value != 2) {
                            save(value);
                            return;
                        }
                        std::error_code ec;
                        std::vector<std::string> files;
                        auto dir = play_frames_folder();
                        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                            const auto name = it->path().filename().string();
                            if (!name.empty() && name.front() != '.' &&
                                lower(it->path().extension().string()) == ".png" && it->is_regular_file(ec)) {
                                files.push_back(name);
                            }
                        }
                        if (files.empty()) {
                            toast("Add PNGs to frames/3ds");
                            return;
                        }
                        std::sort(files.begin(), files.end());
                        show_picker("Border image", files, 0, [this, files, dir, path, save](int n) mutable {
                            if (ctr::cache_png(dir / files[n], path.parent_path() / "ctr.rgba")) {
                                save(2);
                            } else {
                                toast("Could not load border image");
                            }
                        });
                    });
                });
    picker_notes = std::move(values);
}
