#pragma once

// A foreground Bluetooth rendezvous shared by Nearby and PictoChat. The existing UDP
// helpers are restarted on just the two private addresses once both radios are ready.
void App::direct_start(bool for_chat) {
    if (direct.phase != Direct::Off || launching || shutting_down()) {
        return;
    }
    if (!for_chat && chat_open) {
        return notify("Use Bluetooth in the PictoChat lobby.");
    }
    if ((!for_chat && nearby_visibility() == nearby::Off) || (for_chat && pictochat_hidden()) ||
        (active_profile().restricted && !active_profile().allow_wireless)) {
        return notify("Turn on Nearby and allow wireless first.");
    }
    if ((!o.preview && !o.rgds_os) || o.game_menu || o.probe) {
        return notify("Bluetooth is not available on this handheld.");
    }
    if (!beam.status.job.empty() || beam_starting() || beam_hotspot || beam_restoring > 0 || port_files_child > 0 ||
        (worker > 0 && worker_action.rfind("device.bt-", 0) == 0)) {
        return notify("Finish using the radio first.");
    }
    pocket_stop();
    if (beam_running()) {
        beam_visible(false);
    }
    std::vector<std::string> args{"--run", beam_run_folder().string()};
    if (nearby_visibility() != nearby::Off) {
        args.insert(args.end(), {"--folder", nearby.folder.string()});
    }
    if (for_chat) {
        args.push_back("--chat");
    }
    if (o.preview) {
        const char* air = std::getenv("RGDS_DIRECT_AIR");
        args.insert(args.end(), {"--preview-air", air ? std::string(air) : (o.data / "beam-air").string()});
    }
    direct_helper.release_on_exit();
    if (!direct_helper.start(chat_helper_script().parent_path() / "nearby_direct.py", args)) {
        return notify("Bluetooth did not start.");
    }
    direct = {};
    direct.chat = for_chat;
    direct.phase = Direct::Starting;
    dirty = true;
}

void App::direct_stop() {
    if (direct.phase == Direct::Off || direct.phase == Direct::Closing) {
        return;
    }
    if (direct.phase == Direct::Connected) {
        if (direct.chat) {
            chat.close();
        } else {
            nearby_stop();
            nearby.looking = false;
            nearby.started_at = 0;
        }
    }
    direct_helper.write_line("QUIT");
    direct.phase = Direct::Closing;
    dirty = true;
}

void App::direct_tick() {
    if (direct.phase == Direct::Off) {
        return;
    }
    const bool open = direct.chat
                          ? chat_open && !pictochat_hidden()
                          : cc.sheet == cc::Sheet::Nearby && cc.shade.target && nearby_visibility() != nearby::Off;
    if (!open || launching || shutting_down() || mu.lid_dark ||
        (active_profile().restricted && !active_profile().allow_wireless)) {
        direct_stop();
    }
    if (direct.phase == Direct::Connected && direct.chat &&
        (chat.view != pictochat::View::Room || !chat.helper.running())) {
        direct_stop();
    }
    for (const auto& line : direct_helper.poll()) {
        const auto f = nearby::split_tabs(line);
        dirty = true;
        if (line == "EXIT") {
            const auto error = direct.error;
            const bool unexpected = direct.phase != Direct::Closing;
            direct_stop();
            direct_helper.stop();
            direct = {};
            if (chat_open && !chat.helper.running()) {
                chat_start_network();
            }
            if (unexpected && open) {
                notify(error.empty() ? "Direct link ended." : error);
            }
            return;
        }
        if (direct.phase == Direct::Closing) {
            continue;
        }
        if (f[0] == "ERROR" && f.size() == 2) {
            direct.error = f[1];
        } else if (f[0] == "SCAN" && f.size() == 2) {
            direct.phase = Direct::Scan;
            direct.mine = f[1].substr(0, 4);
        } else if (f[0] == "LIST" && direct.phase == Direct::Scan) {
            const auto selected = direct.peers.empty() ? std::string() : direct.peers[direct.focus].first;
            direct.peers.clear();
            direct.focus = 0;
            for (size_t i = 1; i < f.size(); ++i) {
                if (f[i].size() < 13 || f[i][12] != ':') {
                    continue;
                }
                auto id = f[i].substr(0, 12);
                const auto* person = nearby_friend(f[i].substr(13));
                if (id == selected) {
                    direct.focus = int(direct.peers.size());
                }
                direct.peers.emplace_back(id, (person ? person->name : "RG DS") + " · " + id.substr(0, 4));
            }
        } else if ((f[0] == "IN" || f[0] == "OUT") && f.size() == 3) {
            direct.phase = f[0] == "IN" ? Direct::Incoming : Direct::Waiting;
            direct.peer = f[1].substr(0, 4);
            direct.code = f[2];
            if (direct.phase == Direct::Incoming) {
                haptics.play(Haptic::Notify);
            }
        } else if (line == "LINK") {
            direct.phase = Direct::Linking;
            nearby_stop();
            nearby.looking = false;
            nearby.started_at = 0;
            if (direct.chat) {
                chat.close();
            }
            direct_helper.write_line("GO");
        } else if (f[0] == "UP" && f.size() == 4 && direct.phase == Direct::Linking) {
            direct.local_ip = f[1];
            direct.remote_ip = f[2];
            direct.guest = f[3] == "guest";
            direct.phase = Direct::Connected;
            if (direct.chat) {
                chat_start_network();
                chat_join(0);
            } else {
                nearby_sheet_opened();
            }
        }
    }
}

void App::direct_action(int code) {
    if (code == 3 || code == 7) {
        if (direct.phase == Direct::Incoming || direct.phase == Direct::Waiting) {
            direct_helper.write_line("NO");
            direct.phase = Direct::Closing;
        } else {
            direct_stop();
        }
    } else if (direct.phase == Direct::Scan && !direct.peers.empty()) {
        int count = int(direct.peers.size());
        if (code == 0 || code == 8) {
            direct.focus = (direct.focus + count - 1) % count;
        } else if (code == 1 || code == 9) {
            direct.focus = (direct.focus + 1) % count;
        } else if (code == 2 || code == 4) {
            direct_helper.write_line("ASK " + direct.peers[direct.focus].first);
        }
    } else if (direct.phase == Direct::Incoming && (code == 2 || code == 4)) {
        direct_helper.write_line("YES");
    }
    dirty = true;
}

void App::direct_draw(SDL_Renderer* r, SDL_Rect box) {
    const int x = box.x, y = box.y, cx = x + box.w / 2;
    auto middle = [&](const std::string& value, int dy, int size, const char* colour) {
        const int width = std::min(box.w - 44, label_width(value, size, false));
        raw_label(r, value, cx - width / 2, y + dy, size, colour, box.w - 44);
    };
    round_rect(r, x, y, box.w, box.h, 22, "panel");
    middle(locale.text(direct.chat ? "Nearby chat" : "Bluetooth") +
               (direct.mine.empty() ? "" : "   ·   " + direct.mine),
           20, 22, "ink");
    std::string title, hint, action;
    switch (direct.phase) {
    case Direct::Scan:
        if (direct.peers.empty()) {
            title = locale.text("Looking for handhelds nearby…");
            hint = locale.text(direct.chat ? "Press Y in the other PictoChat lobby."
                                           : "Press Y in Nearby on the other handheld.");
        } else {
            title = direct.peers[direct.focus].second;
            if (direct.peers.size() > 1) {
                title = "‹   " + title + "   ›";
            }
            hint = locale.text("Check the four characters on their screen.");
            action = "Invite";
        }
        break;
    case Direct::Incoming:
    case Direct::Waiting:
        title = direct.code;
        hint = "RG DS · " + direct.peer + "    " + locale.text("Check that both screens show the same code");
        if (direct.phase == Direct::Incoming) {
            action = "Accept";
        } else {
            middle(locale.text("Waiting for the other handheld to say yes"), 64, 17, "muted");
        }
        break;
    case Direct::Linking:
        title = locale.text("Connecting…");
        break;
    case Direct::Closing:
        title = locale.text("Closing…");
        break;
    default:
        title = locale.text("Starting Bluetooth…");
        break;
    }
    middle(title, 101, 30, "ink");
    middle(hint, 157, 18, "muted");
    if (direct.phase == Direct::Scan || direct.phase == Direct::Incoming || direct.phase == Direct::Waiting) {
        middle(locale.text("Connecting temporarily replaces Wi-Fi on both devices."), 218, 16, "muted");
    }
    if (direct.phase != Direct::Closing) {
        footer_button(r, x + 16, y + box.h - 56, 270, direct.phase == Direct::Incoming ? "Decline" : "Cancel", "B",
                      false, false);
        if (!action.empty()) {
            footer_button(r, cx + 8, y + box.h - 56, 270, action, "A", true, false);
        }
    }
}
