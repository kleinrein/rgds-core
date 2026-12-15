#pragma once
#include "launcher/runtime_helper.hpp"
// RG DS Media (play/src/media, docs/MEDIA.md): Home's Media tile. It is started the way a game is: the launcher's exit
// fade, then runtime/media.py takes both panels over the display-handoff socket, and the launcher comes back when it
// leaves. Its Music tab leaves with 42, and finish_launch opens the music player. Members of App in main.cpp; included
// once, right after the class.

bool App::media_available() const {
    if (o.game_menu || probe) {
        return false;
    }
    if (media_found < 0) {
        std::error_code ec;
        const char* override_path = std::getenv("RGDS_MEDIA_BINARY"); // a host build, for previews and tests
        media_found = (override_path && *override_path && fs::exists(override_path, ec)) ||
                              (!o.app.empty() && fs::exists(o.app / "emulators/rgds-media/rgds-media", ec)) ||
                              fs::exists("/usr/bin/rgds-media", ec)
                          ? 1
                          : 0;
    }
    return media_found == 1;
}

void App::launch_media() {
    if (launching || probe) {
        return;
    }
    if (worker > 0 && (worker_action == "device.reboot" || worker_action == "device.poweroff" ||
                       worker_action == "device.update-apply")) {
        status = "Finishing the system request";
        dirty = true;
        return;
    }
    if (return_writes_pending()) {
        status = "Restoring settings";
        dirty = true;
        return;
    }
    launch_preview = o.preview || !o.allow_launch;
    if (!launch_preview && (o.app.empty() || o.data.empty())) {
        status = "ERROR: Launch needs app and data paths";
        dirty = true;
        return;
    }
    return_audio_failed = false;
    media_launch = true;
    launching_core = unsigned(play_core); // only named by a preview's status line
    sound_intent(MenuCue::Launch);
    pocket_stop();
    launching = true;
    launch_at = s.GetTicks();
    feedback_frame_at = launch_at;
    launch_phase = LaunchPhase::Waiting;
    sounds.fade_music();
    launch_cancelled = launch_handoff = false;
    launch_result = 0;
    launch_drawn_head = -1;
    cancel_navigation();
    dirty = true;
    if (!launch_preview && worker > 0) {
        kill(worker, SIGTERM);
        worker_action.clear();
    }
}

void App::start_media_runner(Uint32 now) {
    int channel[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, channel) < 0 || fcntl(channel[0], F_SETFD, FD_CLOEXEC) < 0 ||
        fcntl(channel[1], F_SETFD, FD_CLOEXEC) < 0) {
        launch_result = 127;
        begin_launch_exit(false, now);
        return;
    }
#ifdef SO_NOSIGPIPE
    const int suppress = 1;
    setsockopt(channel[0], SOL_SOCKET, SO_NOSIGPIPE, &suppress, sizeof(suppress));
#endif
    // rgds-run media when the release has it (it hands anything it does not do to media.py), else media.py.
    std::vector<std::string> args = runtime_helper(o.app, "media", "media.py");
    args.insert(args.end(), {"launch", "--app", o.app.string(), "--data", o.data.string(), "--display-handoff-fd",
                             std::to_string(channel[1])});
    if (!media_launch_file.empty()) {
        args.insert(args.end(), {"--open", media_launch_file});
    }
    // An rgds-media of its own shelves (no --index) has its own Music tab, only where the music player is on.
    const bool music_tab = !media_indexes() && music_available();
    save_state();
    launch_child = fork();
    if (launch_child == 0) {
        if (music_tab) {
            setenv("RGDS_MEDIA_MUSIC_TAB", "1", 1);
        }
        // Where each film and book was left is the profile's; the look is the one the launcher draws.
        setenv("RGDS_MEDIA_STATE", (o.player / "media").c_str(), 1);
        setenv("RGDS_MEDIA_PREFERENCES", o.preferences.c_str(), 1);
        ::close(channel[0]);
        if (fcntl(channel[1], F_SETFD, 0) < 0) {
            _exit(127);
        }
        std::vector<char*> argv;
        for (auto& a : args) {
            argv.push_back(a.data());
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    ::close(channel[1]);
    launch_channel = channel[0];
    launch_phase = LaunchPhase::Preparing;
    if (launch_child < 0) {
        launch_result = 127;
        begin_launch_exit(false, now);
    }
}

// The upper screen while the Media tile is picked on Home.
void App::media_home_top(SDL_Renderer* r, int y) {
    category_icon(r, music_tile(), 272, y + 120, 96);
    centered(r, "Media", y + 236, 2, "ink");
    const std::string note = locale.text(music_available() ? "Films, books and music" : "Films and books");
    raw_label(r, note, 320 - std::min(500, label_width(note, 18, false)) / 2, y + 282, 18, "muted", 500);
    key_hints(r, 320, y + 432, {{"A", "Open"}}, 0);
}

// ---- A film starting

const MediaEntry* App::film_launching() const {
    if (!launching || !media_launch || media_launch_file.empty()) {
        return nullptr;
    }
    for (const auto& e : mu.entries) {
        if (e.path == media_launch_file) {
            return e.kind == MediaEntry::Kind::Video ? &e : nullptr;
        }
    }
    return nullptr;
}

// Not a game's loader: the room goes dark. Both panels fade to black, the film's picture stays lit on the upper one
// with its title under it, and a thin line breathes on the lower one until rgds-media has the panels. The handoff
// ends in black, so the film fades up out of the same black.
void App::film_loading_overlay(SDL_Renderer* r, int y, bool lower, Uint32 now) {
    const MediaEntry& e = *film_launching();
    const bool motion = preferences.animations;
    const double t = double(now - launch_at);
    auto ease = [](double v) {
        return 1 - std::pow(1 - std::clamp(v, 0.0, 1.0), 3);
    };
    const bool exiting = launch_phase == LaunchPhase::Exiting;
    // The dark: in over 380 ms; at the handoff all of it.
    double dark = motion ? ease(t / 380) : 1;
    if (exiting && launch_handoff) {
        dark = 1;
    }
    // What sits in the dark: in after the dark has begun, out quickly at a cancelled launch.
    double shown = motion ? ease((t - 120) / 420) : 1;
    if (exiting) {
        shown *= launch_handoff ? 1 : launch_opacity(now);
    }
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    const double wash = exiting && !launch_handoff ? dark * launch_opacity(now) : dark;
    blend_rect(r, 0, y, 640, 480, Color{0, 0, 0}, int(255 * wash));
    const int alpha = int(255 * shown);
    if (alpha <= 0) {
        return;
    }
    if (!lower) {
        // The picture, drifting a touch closer while it waits (as a cinema's screen seems to).
        SDL_Rect box{120, y + 92, 400, 225};
        const bool picture = !e.picture.empty() && media.ready(r, e.picture);
        if (picture) {
            box = media.fitted_box(r, e.picture, box);
        }
        const double grow = motion ? .035 * ease(t / 2400) : 0;
        const int gw = int(std::lround(box.w * grow)), gh = int(std::lround(box.h * grow));
        box = {box.x - gw / 2, box.y - gh / 2, box.w + gw, box.h + gh};
        rounded.opacity = alpha;
        if (!picture || !media.draw(r, e.picture, box, false, Uint8(alpha), true, 14)) {
            alpha_round(r, box.x, box.y, box.w, box.h, 14, Color{24, 26, 30}, alpha);
            music_glyph(r, MusicGlyph::Film, box.x + box.w / 2, box.y + box.h / 2, 64, Color{120, 126, 136}, alpha);
        }
        const std::string title = e.name;
        const int width = std::min(560, label_width(title, 24, false));
        raw_label_colour(r, title, 320 - width / 2, box.y + box.h + 30, 24, Color{236, 238, 242}, 560);
        const MediaPlace place = media_place(e);
        if (place.started() && !place.finished()) {
            const std::string where = locale.text("Resume at") + " " + music_time(int64_t(place.position * 1000));
            const int ww = std::min(560, label_width(where, 18, false));
            raw_label_colour(r, where, 320 - ww / 2, box.y + box.h + 66, 18, Color{150, 156, 166}, 560);
        }
        rounded.opacity = 255;
        return;
    }
    // The lower panel: a hairline with a soft light gliding along it.
    const int lx = 250, lw = 140, ly = y + 239;
    blend_rect(r, lx, ly, lw, 2, Color{255, 255, 255}, alpha * 40 / 255);
    if (motion) {
        const double phase = std::fmod(t / 1300.0, 1.0);
        const double centre =
            lx - 30 + (lw + 60) * (phase < .5 ? 2 * phase * phase : 1 - 2 * (1 - phase) * (1 - phase));
        for (int i = -30; i <= 30; i++) {
            const int x = int(centre) + i;
            if (x < lx || x >= lx + lw) {
                continue;
            }
            const double fall = 1 - std::abs(i) / 30.0;
            blend_rect(r, x, ly, 1, 2, Color{255, 255, 255}, int(alpha * fall * fall * .9));
        }
    }
}
