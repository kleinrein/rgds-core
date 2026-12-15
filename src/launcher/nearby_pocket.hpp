#pragma once

// Timed Bluetooth walks are deliberately separate from Wi-Fi presence. No preference or timer survives sleep.
std::string App::pocket_blocked() const {
    if (nearby_visibility() == nearby::Off || nearby.friends.empty() || launching || shutting_down()) {
        return "Not available";
    }
    if (!o.preview && !o.rgds_os) {
        return "Bluetooth is not available on this handheld.";
    }
    if (!bluetooth_on) {
        return "Turn Bluetooth on to find devices.";
    }
    if (!hardware.charging && hardware.battery <= 15) {
        return hardware.battery < 0 ? "This handheld does not report its battery." : "Charge above 15% first.";
    }
    if (beam.status.alive || beam.status.starting || !beam.pending.empty()) {
        return "Close Beam first.";
    }
    if (worker > 0 && worker_action.rfind("device.bt-", 0) == 0) {
        return "Try again";
    }
    return {};
}

void App::pocket_start() {
    auto& walk = nearby.pocket;
    if (!walk.confirm || walk.active || !pocket_blocked().empty()) {
        return;
    }
    const auto script = nearby_helper_script().parent_path() / "pocket.py";
    std::vector<std::string> args{"--folder", nearby.folder.string(), "--run", beam_run_folder().string()};
    if (o.preview) {
        const char* air = std::getenv("RGDS_POCKET_AIR");
        args.insert(args.end(), {"--preview-air", air ? std::string(air) : (o.data / "beam-air").string()});
    }
    walk.confirm = false;
    dirty = true;
    if (!pocket_helper.start(script, args)) {
        return notify("Bluetooth did not start.");
    }
    walk = {};
    walk.active = true;
    walk.began = s.GetTicks();
    walk.polled = walk.began;
    walk.remaining = nearby::Pocket::duration;
}

void App::pocket_stop() {
    auto& walk = nearby.pocket;
    walk.confirm = false;
    if (walk.active) {
        walk.active = walk.ready = false;
        pocket_helper.stop();
        dirty = true;
    }
}

void App::pocket_tick(Uint32 now) {
    auto& walk = nearby.pocket;
    if (!walk.active || int32_t(now - walk.polled) < 100) {
        return;
    }
    walk.polled = now;
    const auto left = walk.seconds_left(now);
    if (!left || !pocket_blocked().empty()) {
        return pocket_stop();
    }
    if (left != walk.remaining) {
        walk.remaining = left;
        if (!mu.lid_dark) {
            dirty = true;
        }
    }
    for (const auto& line : pocket_helper.poll()) {
        if (line == "READY") {
            walk.ready = true;
            dirty = true;
        } else if (line == "DONE" || line == "EXIT") {
            pocket_stop();
            if (line == "EXIT" && !mu.lid_dark) {
                notify("Bluetooth did not start.");
            }
            return;
        } else if (walk.ready && line.rfind("MET\t", 0) == 0) {
            const auto key = line.substr(4);
            if (nearby_friend(key) && !walk.seen(key)) {
                walk.met.push_back(key);
                nearby_collect(key, nearby::today());
                // The control center closes under the lid. Remember who to open on, even if this
                // friend's daily stamp was already collected over Wi-Fi.
                if (nearby.fresh_stamp.empty() &&
                    (mu.lid_dark || cc.sheet != cc::Sheet::Nearby || nearby.stamp_key != key)) {
                    nearby.fresh_stamp = key;
                }
                if (!mu.lid_dark && preferences.menu_haptics) {
                    haptics.play(Haptic::Favourite);
                }
                dirty = true;
            }
        }
    }
    if (!walk.ready && int32_t(now - walk.began) > 10000) {
        pocket_stop();
        notify("Bluetooth did not start.");
    }
}
