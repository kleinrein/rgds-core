#pragma once
// Add game files: a port that needs its owner's files (Steam folder, GOG installer, data.win)
// opens this page instead of starting. While it is open, runtime/port_files.py serves a web
// page on the handheld; the top screen shows its QR code for a phone, and the address and
// code for a computer's browser. Files land where the port expects them.
// Members of App in main.cpp; included once, right after the class.

// A port whose port.json says it is not ready to run, until files arrive or the owner plays it anyway.
bool App::port_needs_files(const Game& game) {
    if (o.port_menu || game.system != "ports" || is_port_entry(game.path)) {
        return false;
    }
    const fs::path folder = folder_for_game(game);
    if (fields(folder / "port.ini")["needs_files"] != "1") {
        return false;
    }
    auto added = fields(folder / "port-files.ini");
    return std::atoi(added["files"].c_str()) <= 0 && added["skipped"] != "1";
}

void App::beam_files_open() {
    if (kid_locked() || !beam.status.job.empty()) {
        return;
    }
    if (settings.page == Page::PortFiles) {
        return cc_close();
    }
    beam_visible(false);
    cc_leave_apps();
    close_music();
    view_route = ViewTravel::Forward;
    port_files_open(Game{}, true);
    sound_intent(MenuCue::Open);
}

void App::port_files_open(const Game& game, bool browser) {
    beam_show_code = false;
    beam_hotspot = beam_join = false;
    beam_files = browser;
    port_files_game = game;
    port_files_details = browser ? std::map<std::string, std::string>{} : fields(folder_for_game(game) / "port.ini");
    port_files_status.clear();
    port_files_qr.clear();
    port_files_token.clear();
    settings.page = Page::PortFiles;
    settings.focus = browser ? (device_status["wifi_connected"] == "1" ? 3 : 2) : 0;
    list_scroll = 0;
    port_files_start();
    dirty = true;
}

void App::beam_hotspot_switch() {
    if (beam_restoring > 0) {
        return notify("Restoring Wi-Fi…");
    }
    if (port_files_status["state"] == "receiving" || !beam.status.job.empty()) {
        return notify("Finish the transfer first");
    }
    const bool start = !beam_hotspot;
    port_files_close();
    beam_hotspot = beam_join = start;
    settings.focus = 2; // Keep A on the hotspot tile to reveal the link after joining.
    port_files_start();
    dirty = true;
}

void App::port_files_start() {
    if (port_files_child > 0 || beam_restoring > 0 || (!beam_hotspot && device_status["wifi_connected"] != "1")) {
        return;
    }
    const fs::path app = o.app.empty() ? fs::current_path() : o.app;
    std::error_code ec;
    fs::create_directories(o.data / "logs", ec);
    std::vector<std::string> args = {"python3",
                                     "-B",
                                     (app / "runtime/port_files.py").string(),
                                     "serve",
                                     "--data",
                                     o.data.string(),
                                     "--app",
                                     app.string(),
                                     beam_files ? "--beam" : "--script",
                                     beam_files ? (o.rgds_os ? "/data" : o.data.string())
                                                : port_files_game.path.string(),
                                     "--ip",
                                     device_status["ip"]};
    if (beam_files) {
        std::ostringstream palette;
        for (const char* key : {"background", "panel", "slot", "ink", "muted", "accent", "on_accent", "line"}) {
            auto c = theme.at(key);
            palette << std::hex << std::setfill('0') << std::setw(2) << int(c.r) << std::setw(2) << int(c.g)
                    << std::setw(2) << int(c.b);
        }
        args.insert(args.end(), {"--palette", palette.str()});
        if (!port_files_game.path.empty()) { // Updates & mods > Add files: everything sent is for this game
            args.insert(args.end(), {"--game", port_files_game.path.string()});
        }
        if (preferences.pixel) {
            args.push_back("--pixel");
        }
        if (!preferences.animations) {
            args.push_back("--still");
        }
    }
    if (beam_hotspot) {
        args.push_back("--hotspot");
    }
    const pid_t child = fork();
    if (child == 0) {
        int log = ::open((o.data / "logs/port-files.log").c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (log >= 0) {
            dup2(log, STDOUT_FILENO);
            dup2(log, STDERR_FILENO);
            ::close(log);
        }
        int none = ::open("/dev/null", O_RDONLY);
        if (none >= 0) {
            dup2(none, STDIN_FILENO);
            ::close(none);
        }
        std::vector<char*> argv;
        for (auto& arg : args) {
            argv.push_back(arg.data());
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    if (child > 0) {
        port_files_child = child;
        beam_files_ip = device_status["ip"];
        port_files_token.clear();
    }
}

void App::port_files_close() {
    if (beam_hotspot && port_files_child > 0) {
        // Restoring the radio can take several seconds. Let the helper finish even after leaving the page.
        if (waitpid(port_files_child, nullptr, WNOHANG) == 0) {
            kill(port_files_child, SIGTERM);
            beam_restoring = port_files_child;
        }
        port_files_child = -1;
    }
    beam_show_code = false;
    beam_hotspot = beam_join = false;
    if (port_files_child > 0) {
        if (waitpid(port_files_child, nullptr, WNOHANG) == 0) {
            kill(port_files_child, SIGTERM);
            for (int i = 0; i < 100 && waitpid(port_files_child, nullptr, WNOHANG) == 0; i++) {
                usleep(10000);
            }
            if (waitpid(port_files_child, nullptr, WNOHANG) == 0) {
                kill(port_files_child, SIGKILL);
                waitpid(port_files_child, nullptr, 0);
            }
        }
        port_files_child = -1;
    }
    if (beam_files && !fields(o.data / "session/beam-received.ini")["files"].empty()) {
        std::error_code ec;
        fs::remove(o.data / "session/beam-received.ini", ec);
        if (port_files_game.path.empty()) {
            rescan_games(true);
        } else if (!port_files_status["game_system"].empty()) {
            rescan_quietly(); // a game among the files for this one; its page reads those itself
        }
        beam.albums_loaded = false;
        if (music_ready && music.alive) {
            music.send("rescan", s.GetTicks());
        }
    }
    port_files_status.clear();
    port_files_qr.clear();
}

void App::port_files_poll(Uint32 now) {
    if (beam_restoring > 0 && waitpid(beam_restoring, nullptr, WNOHANG) != 0) {
        beam_restoring = -1;
        dirty = true;
    }
    if (settings.page != Page::PortFiles) {
        if (port_files_child > 0) {
            port_files_close();
        }
        return;
    }
    if (now - port_files_poll_at < 200) {
        return;
    }
    port_files_poll_at = now;
    if (beam_files && !beam_hotspot && port_files_child > 0 &&
        (device_status["wifi_connected"] != "1" || device_status["ip"] != beam_files_ip)) {
        port_files_close();
    }
    if (port_files_child > 0 && waitpid(port_files_child, nullptr, WNOHANG) != 0) {
        port_files_child = -1;
        if (beam_hotspot) {
            const auto error = fields(o.data / "session/port-files.ini")["error"];
            port_files_close();
            settings.focus = 2;
            notify(error.empty() ? "Hotspot stopped" : error);
            dirty = true;
            return;
        }
    }
    if (port_files_child <= 0) {
        port_files_start(); // Wi-Fi came on while the page was open
        if (port_files_child <= 0 && !port_files_status.empty()) {
            port_files_status.clear();
            port_files_qr.clear();
            dirty = true;
        }
    }
    auto status = fields(o.data / "session/port-files.ini");
    if (beam_files && status["state"] != "error" && status["pid"] != std::to_string(port_files_child)) {
        return;
    }
    if (status["token"] == port_files_token) {
        return;
    }
    if (beam_hotspot && status["joined"] != port_files_status["joined"]) {
        beam_join = status["joined"] != "1";
    }
    if (beam_files && status["state"] != port_files_status["state"]) {
        beam_show_code = false;
        if (status["state"] == "received") {
            beam_arrival_at = now;
            haptics.play(Haptic::Save);
            sound_intent(MenuCue::Confirm);
        }
    }
    if (!status["addon"].empty() &&
        (status["received"] != port_files_status["received"] || status["addon"] != port_files_status["addon"] ||
         status["addon_name"] != port_files_status["addon_name"])) {
        addon_arrived(status);
    }
    port_files_token = status["token"];
    port_files_status = std::move(status);
    port_files_qr.clear();
    std::ifstream rows(o.data / (beam_join ? "session/port-files.join" : "session/port-files.qr"));
    for (std::string row; std::getline(rows, row);) {
        if (!row.empty()) {
            port_files_qr.push_back(row);
        }
    }
    dirty = true;
}

int App::port_files_added() {
    return std::atoi(fields(folder_for_game(port_files_game) / "port-files.ini")["files"].c_str());
}

// A QR code (rows of '0' and '1' from runtime/qr.py): dark modules on white with a four-module quiet zone, whatever
// the theme. Also the Album's Send to phone sheet.
void App::draw_qr(SDL_Renderer* r, const std::vector<std::string>& rows, int bx, int by, int box) {
    const int size = int(rows.size());
    s.SetRenderDrawColor(r, 255, 255, 255, 255);
    SDL_Rect paper{bx, by, box, box};
    s.RenderFillRect(r, &paper);
    const int scale = box / (size + 8), offset = (box - scale * size) / 2;
    s.SetRenderDrawColor(r, 0, 0, 0, 255);
    for (int row = 0; row < size; row++) {
        for (int col = 0; col < size && col < int(rows[size_t(row)].size()); col++) {
            if (rows[size_t(row)][size_t(col)] == '1') {
                SDL_Rect module{bx + offset + col * scale, by + offset + row * scale, scale, scale};
                s.RenderFillRect(r, &module);
            }
        }
    }
}

// The top screen: the QR code for a phone, the address and code for a computer, and what is arriving.
void App::port_files_top(SDL_Renderer* r, int y) {
    if (beam_files) {
        return beam_transfer_top(r, y);
    }
    settings_card(r, 24, y + top_card_y, 592, top_card_h);
    y += 22; // the content, centred in the card
    const auto at = [&](const char* key) {
        auto found = port_files_status.find(key);
        return found == port_files_status.end() ? std::string() : found->second;
    };
    const int box = 232, bx = 40, by = y + 98;
    const int size = int(port_files_qr.size());
    const bool offline = device_status["wifi_connected"] != "1";
    if (offline) {
        round_rect(r, bx, by, box, box, 16, "slot");
        ui_icon(r, SettingsIcon::Wifi, bx + box / 2, by + box / 2, 64, "muted");
    } else if (size >= 21 && size <= 57) {
        draw_qr(r, port_files_qr, bx, by, box);
    } else {
        round_rect(r, bx, by, box, box, 16, "slot");
        const std::string wait = locale.text("Starting…");
        const int ww = label_width(wait, 18, false);
        raw_label(r, wait, bx + (box - ww) / 2, centred_label_y(wait, 18, by + box / 2), 18, "muted", ww + 4);
    }
    const int tx = 296, tw = 600 - tx;
    const std::string state = at("state");
    raw_label(r, library_title(port_files_game.title), tx, y + 96, 24, "ink", tw);
    if (offline) {
        wrapped(r, "Connect to Wi-Fi to send files from a phone or computer.", tx, y + 140, 18, tw, 4);
    } else if (!at("error").empty() && state == "error") {
        raw_wrapped(r, at("error"), tx, y + 140, 18, tw, 4);
    } else {
        label(r, "Scan with your phone", tx, y + 138, 16, "muted", tw);
        label(r, "Or open on a computer", tx, y + 172, 16, "muted", tw);
        const std::string named = at("named"), address = at("address");
        auto bare = [](std::string link) {
            return link.rfind("http://", 0) == 0 ? link.substr(7) : link;
        };
        raw_label(r, bare(named.empty() ? address : named), tx, y + 194, 20, "ink", tw);
        if (!named.empty() && !address.empty()) {
            raw_label(r, bare(address), tx, y + 222, 16, "muted", tw);
        }
        label(r, "Code", tx, y + 254, 16, "muted", tw);
        raw_label(r, at("code"), tx, y + 274, 36, "accent", tw);
    }
    // What is arriving, under the code: a bar while files come in, a note when they are all here.
    const long long done = std::atoll(at("done").c_str()), total = std::atoll(at("total").c_str());
    if (state == "receiving" || state == "unpacking") {
        const int bar = y + 352;
        label(r, state == "unpacking" ? "Unpacking files" : "Receiving files", 40, bar - 26, 16, "muted", 300);
        const std::string count = at("files_done") + " / " + at("files_total");
        const int cw = label_width(count, 16, false);
        raw_label(r, count, 600 - cw, bar - 26, 16, "muted", cw + 4);
        round_rect(r, 40, bar, 560, 14, 7, "slot");
        const int fill = total > 0 ? int(std::clamp(done * 560 / total, 0LL, 560LL)) : 0;
        if (fill > 0) {
            fill_round(r, 40, bar, std::max(fill, 14), 14, 7, theme.at("accent"));
        }
        raw_label(r, at("file"), 40, bar + 18, 14, "muted", 560);
    } else if (state == "received" || port_files_added() > 0) {
        ui_icon(r, SettingsIcon::Check, 52, y + 362, 22, "accent");
        label(r, "Files arrived. Choose Play to start.", 72, y + 350, 18, "ink", 528);
    } else if (state == "connected") {
        label(r, "Phone or computer connected", 40, y + 350, 18, "muted", 560);
    } else {
        const std::string target = port_files_details["target"];
        const std::string where = "ports/" + port_files_details["id"] + (target.empty() ? "" : "/" + target);
        raw_label(r, locale.text("Goes into") + "  " + where, 40, y + 352, 16, "muted", 560);
    }
}

void App::port_files_row(SDL_Renderer* r, int y, int i) {
    const int added = port_files_added();
    if (i == 0) {
        list_row(r, y, i, "Play",
                 added > 0 ? locale.text("Files added") + " · " + std::to_string(added)
                           : locale.text("Needs your files"));
    } else if (i == 1) {
        list_row(r, y, i, "How to get the files", "");
    } else {
        list_row(r, y, i, "Back", "");
    }
}

void App::port_files_action(int code) {
    // Opened from Updates & mods it closes back to it, where a new mod is switched on.
    if (beam_files && !port_files_game.path.empty() &&
        (code == 3 || ((code == 2 || code == 4) && settings.focus == 0))) {
        const auto leave = [this] {
            port_files_close();
            settings.page = Page::GameAddons;
            settings.focus = int(addon_rows.size()) - 1;
            read_addons(addons_game);
            dirty = true;
        };
        if (port_files_status["state"] == "receiving") {
            show_picker("Stop receiving files?", {"Keep receiving", "Stop and close"}, 0, [leave](int n) {
                if (n == 1) {
                    leave();
                }
            });
            return;
        }
        leave();
        return;
    }
    if (beam_files) {
        return beam_transfer_action(code);
    }
    if (code == 3) {
        port_files_close();
        back_to(Page::Library);
    } else if (code == 8 || code == 9) {
        settings.focus = std::clamp(settings.focus + (code == 8 ? -1 : 1), 0, 2);
    } else if (code == 2 || code == 4) {
        if (settings.focus == 0) {
            // Played without files once: the port starts straight away from now on, as before.
            const fs::path record = folder_for_game(port_files_game) / "port-files.ini";
            if (port_files_added() <= 0) {
                auto kept = fields(record);
                kept["skipped"] = "1";
                std::error_code ec;
                fs::create_directories(record.parent_path(), ec);
                const fs::path pending = record.string() + ".pending";
                {
                    std::ofstream out(pending);
                    for (const auto& [key, value] : kept) {
                        out << key << '=' << value << '\n';
                    }
                }
                fs::rename(pending, record, ec);
            }
            port_files_close();
            back_to(Page::Library);
            launch();
        } else if (settings.focus == 1) {
            const std::string text = port_files_details["instructions"];
            show_detail("How to get the files", text.empty() ? locale.text("This port lists no instructions.") : text);
        } else {
            port_files_close();
            back_to(Page::Library);
        }
    }
    dirty = true;
}

#include "launcher/beam_transfer_screen.hpp"
