#pragma once
// The Control Center: a shade pulled down from the top edge of the lower screen (or the upper one), or opened with
// Select. Wi-Fi and Bluetooth with their own lists, eight quick toggles, brightness and volume, the music that is
// playing, Settings and the power menu, all inside the shade: anything with choices opens as a small sheet over it,
// never as another page. The upper screen shows the time, the battery, the connections and the song meanwhile.
// The model is control_center.hpp. Members of App in main.cpp; included once, right after the class.

namespace {
// The shade's layout, in lower-panel pixels with the shade all the way down.
// Symbols, not words: a control's name and what it does come with a long press (or X), so the shade has room to
// breathe and for more controls (owner, 2026-11-29). 24-pixel margins, 12 between controls.
// Three wide tiles along the top: Wi-Fi, Bluetooth and Beam, each its symbol and what it is connected to.
constexpr SDL_Rect cc_wide[3] = {{24, 20, 189, 64}, {225, 20, 189, 64}, {426, 20, 190, 64}};
// Two rows of six symbols (cc::grid).
constexpr int cc_grid_x = 24, cc_grid_w = 592, cc_grid_gap = 12, cc_grid_h = 60, cc_grid_y[2] = {98, 170};
constexpr SDL_Rect cc_bright{24, 246, 592, 44}, cc_volume{24, 302, 592, 44}, cc_music{24, 362, 592, 72};
constexpr SDL_Rect cc_list_box{24, 98, 592, 336};
constexpr int cc_row_h = 50, cc_list_head = 60, cc_small_row = 46;

enum CcTile {
    CcMute,
    CcTheme,
    CcPowerMode,
    CcAirplane,
    CcSharing,
    CcUsb,
    CcHaptics,
    CcSounds,
    CcNearby,
    CcShot
};

SDL_Rect cc_grid_box(int slot) {
    const int col = slot % 6, step = cc_grid_w + cc_grid_gap;
    const int x0 = cc_grid_x + col * step / 6, x1 = cc_grid_x + (col + 1) * step / 6 - cc_grid_gap;
    return {x0, cc_grid_y[slot / 6], x1 - x0, cc_grid_h};
}

double cc_ease(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return 1 - std::pow(1 - t, 3);
}
} // namespace

// ---- state

bool App::cc_available() const {
    if (o.game_menu || o.port_menu || probe || launching || !session_initialized || shutting_down() || mu.lid_dark ||
        o.usb_drive_screen || welcome_active) {
        return false;
    }
    switch (settings.page) {
    case Page::Welcome:
    case Page::BootWarning:
    case Page::ProfilePicker:
    case Page::PinPad:
    case Page::KidHome:
    case Page::KidMenu:
    case Page::Keyboard:
    case Page::Photo:  // Select is the photo's Screen key, and its touches are the photo's
    case Page::Rewind: // the rewind strip is dragged across the whole panel
        return false;
    default:
        break;
    }
    if (settings.page == Page::Controls && control_capture) {
        return false;
    }
    if (chat_open && chat.view == pictochat::View::Room) {
        return false; // a stroke can start at the top edge
    }
    return true;
}

int App::cc_top() const {
    return -int(std::lround((1 - cc.shade.position()) * 480));
}

bool App::cc_wireless_locked() const {
    return kid_locked() && !active_profile().allow_wireless;
}

void App::cc_open(bool animate) {
    if (cc.shade.target > 0 && cc.shade.visible()) {
        return;
    }
    if (!cc.shade.visible() && !cc_available()) {
        return;
    }
    const Uint32 now = s.GetTicks();
    if (!cc.shade.visible()) {
        cc.sheet = cc.closing = cc::Sheet::None;
        cc.arm = {};
        cc.music_part = 2;
        if (!cc.keys) {
            cc.focus.to(cc::Wifi);
        }
        // Fresh connection details while it is down; a request already running keeps its place.
        if (worker <= 0) {
            start_worker("device.info");
        }
    }
    hold.clear();
    picker_open = false;
    cc.shade.open();
    if (!animate || !preferences.animations) {
        cc.shade.snap(true);
    }
    cc.ticked = now;
    last_activity = now;
    sound_intent(MenuCue::Open);
    dirty = true;
}

void App::cc_close(bool animate) {
    if (!cc.shade.visible()) {
        return;
    }
    if (cc.sheet != cc::Sheet::None) {
        cc.closing = cc.sheet;
        cc.sheet_closed_at = s.GetTicks();
    }
    cc.sheet = cc::Sheet::None;
    cc.touch = cc::Ui::Touch::None;
    brightness_drag = volume_drag = false;
    cc.shade.close();
    if (!animate || !preferences.animations) {
        cc.shade.snap(false);
    }
    cc.ticked = s.GetTicks();
    if (animate) {
        sound_intent(MenuCue::Back);
    }
    dirty = true;
}

// True while the shade or one of its sheets moves (a repaint is due).
bool App::cc_update(Uint32 now) {
    cc_pump();
    if (!cc.shade.visible()) {
        cc.ticked = now;
        return false;
    }
    if (cc.shade.target > 0 && !cc.shade.held && !cc_available()) {
        cc_close(false); // a game, sleep or setup came along
    }
    const double dt = cc.ticked ? double(now - cc.ticked) : 16;
    cc.ticked = now;
    bool moving = cc.shade.step(dt);
    if (!cc.shade.visible()) {
        cc.closing = cc.sheet = cc::Sheet::None;
        if (cc_shot_pending) { // the Screenshot toggle: the page as it shows now the shade has gone
            cc_shot_pending = false;
            take_launcher_screenshot();
        }
        // The upper panel skips frames that look the same as the last one it drew; the glance is gone from it now.
        top_seen.clear();
        chat_top_seen.clear();
        dirty = true;
        return true; // one more frame: the page without it
    }
    // A press held still: what the control is and its choices, and the lift that follows does nothing more.
    if (cc.touch == cc::Ui::Touch::Press && cc.sheet == cc::Sheet::None && cc.press >= 0 && cc.pressed_at &&
        now - cc.pressed_at >= cc::Ui::long_press) {
        cc.touch = cc::Ui::Touch::Swallow;
        cc.pressed_at = 0;
        haptics.play(Haptic::Select);
        cc_details(cc.press);
    }
    if (cc.touch == cc::Ui::Touch::Press && cc.pressed_at) {
        moving = true; // a frame when the long press is due
    }
    if (preferences.animations && (now - cc.sheet_at < 220 || now - cc.sheet_closed_at < 200)) {
        moving = true;
    }
    // A pressed Restart or Power off goes back to its plain words when its window closes.
    if (cc.arm.row >= 0 && now - cc.arm.at >= cc::Arm::window) {
        cc.arm.row = -1;
        dirty = true;
    }
    return moving;
}

// The whole lower panel is the shade: the page under it need not be drawn.
bool App::cc_covers() const {
    return cc.shade.down() && cc.closing == cc::Sheet::None;
}

int App::cc_veil() const {
    return int(std::lround(255 * cc_ease(cc.shade.position() * 1.3)));
}

// The page under the shade while it moves. It is drawn ahead into a canvas at the panel's pixels while nothing moves
// (cc_resting), with the shade away or all the way down, and then only copied, the strip below the shade's edge:
// drawing the whole page under every frame held the RG DS Plus to 30 fps, and drawing it as the shade set off cost
// it three frames (RGDS_CC_TRACE, 2026-11-29). The copy stands for the page only while it is current
// (cc_page_current), so what changed in the shade (Light / Dark) shows as it leaves; when it is not, the page is
// drawn into it as the shade sets off after all.
bool App::cc_page_held() const {
    return cc.shade.visible() && !cc_covers() && cc_page_ready && !cc_page_failed && !view_motion.running &&
           !page_drag.active();
}

// The page's fingerprint: everything the shade can change under it, the clock, what plays and which page it is.
std::string App::cc_page_signature() {
    std::string k = cc_layer_signature();
    k += std::to_string(int(settings.page)) + "," + std::to_string(home_menu) + "," + std::to_string(chat_open) + ",";
    k += status_stamp() + "," + std::to_string(model.games.size()) + ",";
    if (music_ready && music.alive) {
        k += std::to_string(music.current_track()) +
             (music.playing() ? "@" + std::to_string(music.now.position_ms / 1000) : std::string("-"));
    }
    if (artwork_busy()) {
        k += std::to_string(s.GetTicks()); // covers still arriving: never the same twice
    }
    return k;
}

// The canvas still shows the page: nothing it was drawn from has changed (its fingerprint), nothing has moved on the
// page since (cc_page_watch) and no one has pressed anything but what brings the shade down.
bool App::cc_page_current() {
    if (cc_page_mark.empty() || cc_page_failed) {
        return false;
    }
    if (cc_page_first_input && !(cc.shade.visible() && cc_page_first_input + 20 >= cc_gesture_at)) {
        return false;
    }
    return cc_page_mark == cc_page_signature();
}

// Run once a loop, after the input: what makes the page drawn ahead (with the shade away) stale.
void App::cc_page_watch(bool moving) {
    if (last_activity != cc_seen_activity) {
        cc_seen_activity = last_activity;
        if (!cc.shade.visible() && !cc_page_first_input) {
            cc_page_first_input = std::max<Uint32>(1, last_activity);
        }
    }
    if (moving && !cc.shade.visible()) {
        cc_page_mark.clear(); // something on the page moves: it is not that page now
    }
}

// The page as it is into its canvas (cc_page_held); false when the canvas could not be had.
bool App::cc_page_render(SDL_Renderer* r) {
    cc_page_mark.clear();
    const std::string mark = cc_page_signature();
    if (!cc_page) {
        cc_page = panel_canvas(r, true);
    }
    if (!cc_page || s.SetRenderTarget(r, cc_page) != 0) {
        s.ClearError();
        cc_page_failed = true;
        return false;
    }
    s.RenderSetLogicalSize(r, 640, 480);
    s.RenderSetClipRect(r, nullptr);
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    const auto background = theme.at("background");
    s.SetRenderDrawColor(r, background.r, background.g, background.b, 255);
    s.RenderClear(r);
    animated_bottom(r, 0); // no transition or drag is running: the page as it is
    s.RenderSetClipRect(r, nullptr);
    if (s.SetRenderTarget(r, nullptr) != 0) {
        throw std::runtime_error("Could not restore the shade's page canvas");
    }
    s.RenderSetLogicalSize(r, 640, o.preview ? 960 : 480);
    cc_page_mark = mark;
    cc_page_first_input = 0;
    cc_page_draws++;
    return true;
}

void App::cc_page_under(SDL_Renderer* r, int y) {
    if (!cc_page_held()) {
        animated_bottom(r, y);
        return;
    }
    // Only what shows below the shade (its rounded corners included) is copied.
    const int from = std::clamp(cc_top() + 480 - 28, 0, 480);
    if (from >= 480) {
        return;
    }
    SDL_Rect clip{0, y + from, 640, 480 - from}, whole{0, y, 640, 480};
    s.RenderSetClipRect(r, &clip);
    s.SetTextureBlendMode(cc_page, SDL_BLENDMODE_NONE);
    s.SetTextureColorMod(cc_page, 255, 255, 255);
    s.SetTextureAlphaMod(cc_page, 255);
    s.RenderCopy(r, cc_page, nullptr, &whole);
    s.RenderSetClipRect(r, nullptr);
}

// ---- the device requests behind the toggles

void App::cc_queue(const std::string& op, const std::string& payload) {
    // The same request twice in a row is one.
    if (!cc.ops.empty() && cc.ops.back().first == op && cc.ops.back().second == payload) {
        return;
    }
    cc.ops.emplace_back(op, payload);
    cc_pump();
    dirty = true;
}

void App::cc_pump() {
    if (!cc.op.empty() && !(worker > 0 && worker_action == cc.op)) {
        cc.op.clear();
        dirty = true;
    }
    if (cc.ops.empty() || !cc.op.empty()) {
        return;
    }
    // The helper's background refreshes and the artwork index give way (start_worker stops them); anything else
    // the player asked for finishes first.
    if (worker > 0 && worker_action != "device.info" && worker_action != "device.update-auto" &&
        worker_action != "index") {
        return;
    }
    auto [op, payload] = cc.ops.front();
    cc.ops.pop_front();
    start_worker(op, payload);
    if (worker > 0 && worker_action == op) {
        cc.op = op;
    }
    dirty = true;
}

// A request of this kind waits or runs, from here or from Settings.
bool App::cc_busy(const std::string& prefix) const {
    if (worker > 0 && worker_action.rfind(prefix, 0) == 0) {
        return true;
    }
    for (const auto& [op, payload] : cc.ops) {
        if (op.rfind(prefix, 0) == 0) {
            return true;
        }
    }
    return false;
}

bool App::cc_wifi_on() {
    return device_status["wifi"] == "1";
}

bool App::cc_bt_on() {
    return device_status["bt"] == "1";
}

void App::cc_toggle_wifi() {
    if (cc_wireless_locked()) {
        return notify("Not on this profile");
    }
    if (device_status["wifi_supported"] == "0") {
        return notify("Wi-Fi service is unavailable.");
    }
    if (cc_busy("device.wifi-")) {
        return;
    }
    const bool on = cc_wifi_on();
    cc_queue(on ? "device.wifi-off" : "device.wifi-on");
    if (!on && cc.sheet == cc::Sheet::Wifi) {
        cc_queue("device.scan");
    }
    sound_intent(on ? MenuCue::Disable : MenuCue::Enable);
}

void App::cc_toggle_bt() {
    if (cc_wireless_locked()) {
        return notify("Not on this profile");
    }
    if (device_status["bt_supported"] == "0") {
        return notify("Bluetooth is not available on this handheld.");
    }
    if (cc_busy("device.bt-on") || cc_busy("device.bt-off")) {
        return;
    }
    const bool on = cc_bt_on();
    cc_queue(on ? "device.bt-off" : "device.bt-on");
    if (!on && cc.sheet == cc::Sheet::Bluetooth) {
        cc_queue("device.bt-scan");
    }
    sound_intent(on ? MenuCue::Disable : MenuCue::Enable);
}

bool App::cc_airplane() {
    return !cc_wifi_on() && (!cc_bt_on() || device_status["bt_supported"] == "0") &&
           device_status["wifi_supported"] != "0";
}

void App::cc_toggle_airplane() {
    if (cc_wireless_locked()) {
        return notify("Not on this profile");
    }
    if (cc_airplane()) {
        cc_queue("device.wifi-on");
        if (cc.airplane_bt && device_status["bt_supported"] != "0") {
            cc_queue("device.bt-on");
        }
        cc.airplane_bt = false;
        sound_intent(MenuCue::Enable);
        return;
    }
    cc.airplane_wifi = cc_wifi_on();
    cc.airplane_bt = cc_bt_on();
    if (cc_wifi_on()) {
        cc_queue("device.wifi-off");
    }
    if (cc_bt_on()) {
        cc_queue("device.bt-off");
    }
    sound_intent(MenuCue::Disable);
}

void App::cc_set_brightness(int value) {
    value = std::clamp(value, 5, 100);
    if (!hardware.brightness || value == system_preferences.brightness) {
        return;
    }
    system_preferences.brightness = value;
    if (return_writes_pending()) {
        return_brightness = value;
    } else {
        system.request_brightness(value);
    }
    brightness_changed = s.GetTicks();
    brightness_unsaved = true;
    dirty = true;
}

void App::cc_set_volume(int value) {
    value = std::clamp(value, 0, 100);
    if (value != hardware.volume_percent) {
        change_volume(value);
    }
}

// Leaves the shade for a page or an app: whatever app is open closes, as the Home gesture does.
void App::cc_leave_apps() {
    cc_close(false);
    cancel_navigation();
    close_pictochat();
    close_voice_toy();
    picker_open = false;
}

void App::cc_tile_press(int tile) {
    const Uint32 now = s.GetTicks();
    switch (tile) {
    case CcMute:
        if (!hardware.volume) {
            return notify("Volume control unavailable");
        }
        toggle_mute();
        break;
    case CcTheme:
        preferences.dark = !preferences.dark;
        remember_appearance();
        sound_intent(MenuCue::Confirm);
        break;
    case CcPowerMode:
        if (!hardware.power) {
            return notify("Control unavailable on this device");
        }
        cc_open_sheet(cc::Sheet::PowerMode);
        break;
    case CcAirplane:
        cc_toggle_airplane();
        break;
    case CcSharing:
        if (cc_wireless_locked()) {
            return notify("Not on this profile");
        }
        cc_open_sheet(cc::Sheet::Sharing);
        break;
    case CcUsb:
        if (cc_wireless_locked()) {
            return notify("Not on this profile");
        }
        if (device_status["usb_supported"] == "0") {
            return notify("USB data transfer is not available on this handheld.");
        }
        if (cc_busy("device.usb-")) {
            return;
        }
        cc_queue(device_status["usb"] == "1" ? "device.usb-off" : "device.usb-on");
        sound_intent(device_status["usb"] == "1" ? MenuCue::Disable : MenuCue::Enable);
        break;
    case CcHaptics:
        preferences.menu_haptics = !preferences.menu_haptics;
        remember_appearance();
        configure_haptics();
        if (preferences.menu_haptics && !probe) {
            haptics.play(Haptic::Select, true);
        }
        sound_intent(preferences.menu_haptics ? MenuCue::Enable : MenuCue::Disable);
        break;
    case CcSounds: {
        const bool on = !(preferences.menu_sounds || preferences.menu_music);
        preferences.menu_sounds = preferences.menu_music = on;
        remember_appearance();
        if (on) {
            sound_intent(MenuCue::Enable);
        }
        break;
    }
    case CcNearby: // who is around, and befriending: the switch is in the sheet
        if (!nearby_allowed()) {
            return notify("Not on this profile");
        }
        cc_open_sheet(cc::Sheet::Nearby);
        break;
    case CcShot:
        // Of the page, not of the shade: taken once the shade has gone (cc_update).
        cc_shot_pending = true;
        cc_close();
        break;
    default:
        break;
    }
    (void)now;
    dirty = true;
}

App::CcTileLook App::cc_tile_look(int tile) {
    CcTileLook look;
    const bool wireless = !cc_wireless_locked();
    switch (tile) {
    case CcMute:
        look.icon = SettingsIcon::Volume;
        look.lit = hardware.volume && hardware.volume_percent == 0;
        look.title = look.lit ? "Muted" : "Mute";
        look.enabled = hardware.volume;
        break;
    case CcTheme:
        look.icon = SettingsIcon::Contrast;
        look.title = preferences.dark ? "Dark" : "Light";
        look.lit = preferences.dark;
        break;
    case CcPowerMode:
        look.icon = system_preferences.power == 1   ? SettingsIcon::Battery
                    : system_preferences.power == 3 ? SettingsIcon::Fast
                                                    : SettingsIcon::Sliders;
        look.title = hardware.power ? power_name(system_preferences.power) : "Power mode";
        look.lit = hardware.power && system_preferences.power != 2;
        look.enabled = hardware.power;
        break;
    case CcAirplane:
        look.airplane = true;
        look.title = "Airplane mode";
        look.lit = cc_airplane();
        look.enabled = wireless && device_status["wifi_supported"] != "0";
        look.busy = cc_busy("device.wifi-") || cc_busy("device.bt-on") || cc_busy("device.bt-off");
        break;
    case CcSharing:
        look.icon = SettingsIcon::Folder;
        look.title = "File sharing";
        look.lit = device_status["sharing"] == "1";
        look.enabled = wireless;
        look.busy = cc_busy("device.sharing-");
        break;
    case CcUsb:
        look.icon = SettingsIcon::Load;
        look.title = "USB transfer";
        look.lit = device_status["usb"] == "1";
        look.enabled = wireless && device_status["usb_supported"] != "0";
        look.busy = cc_busy("device.usb-");
        break;
    case CcHaptics:
        look.icon = SettingsIcon::Vibrate;
        look.title = "Vibration";
        look.lit = preferences.menu_haptics;
        break;
    case CcNearby: {
        look.icon = SettingsIcon::People;
        look.title = "Nearby";
        look.lit = nearby_visibility() != nearby::Off;
        look.enabled = nearby_allowed();
        break;
    }
    case CcShot:
        look.icon = SettingsIcon::Camera;
        look.title = "Screenshot";
        break;
    default:
        look.icon = SettingsIcon::Spark;
        look.title = "Sounds & music";
        look.lit = preferences.menu_sounds || preferences.menu_music;
        break;
    }
    return look;
}

SDL_Rect App::cc_item_box(int item) const {
    if (item == cc::Wifi || item == cc::Bluetooth || item == cc::Beam) {
        return cc_wide[item];
    }
    if (const int slot = cc::grid_slot(item); slot >= 0) {
        return cc_grid_box(slot);
    }
    if (item == cc::Brightness) {
        return cc_bright;
    }
    if (item == cc::Volume) {
        return cc_volume;
    }
    return cc_music;
}

// The item under (x, y) in shade coordinates, or -1. `part` is the zone inside it: the music card's buttons (1 back,
// 2 play, 3 next).
int App::cc_hit(int x, int y, int& part) {
    part = 0;
    for (int i = 0; i < cc::Count; i++) {
        SDL_Rect b = cc_item_box(i);
        b.x -= 4;
        b.y -= 4;
        b.w += 8;
        b.h += 8;
        if (!point_in(b, x, y)) {
            continue;
        }
        if (i == cc::Music && cc_music_loaded()) {
            const SDL_Rect m = cc_music;
            if (x >= m.x + m.w - 172) {
                part = x < m.x + m.w - 116 ? 1 : x < m.x + m.w - 60 ? 2 : 3;
            }
        }
        return i;
    }
    return -1;
}

bool App::cc_music_loaded() const {
    return music_ready && music.alive && music.loaded();
}

void App::cc_activate(int item, int part) {
    const Uint32 now = s.GetTicks();
    if (item == cc::Beam) {
        if (part == 1) {
            if (cc_wireless_locked()) {
                notify("Not on this profile");
            } else {
                cc_open_sheet(cc::Sheet::Beam);
            }
        } else {
            beam_tile_press();
        }
    } else if (item == cc::Wifi || item == cc::Bluetooth) {
        if (part == 1) {
            cc_open_sheet(item == cc::Wifi ? cc::Sheet::Wifi : cc::Sheet::Bluetooth);
        } else if (item == cc::Wifi) {
            cc_toggle_wifi();
        } else {
            cc_toggle_bt();
        }
    } else if (item >= cc::Tile0 && item <= cc::TileLast) {
        if (!cc_tile_look(item - cc::Tile0).enabled) {
            if (item - cc::Tile0 == CcAirplane || item - cc::Tile0 == CcSharing || item - cc::Tile0 == CcUsb) {
                if (cc_wireless_locked()) {
                    notify("Not on this profile");
                } else {
                    cc_tile_press(item - cc::Tile0); // says why
                }
            } else {
                cc_tile_press(item - cc::Tile0);
            }
            return;
        }
        cc_tile_press(item - cc::Tile0);
    } else if (item == cc::Volume) {
        toggle_mute();
    } else if (item == cc::Music) {
        if (cc_music_loaded() && part >= 1) {
            music.send(part == 1 ? "prev" : part == 2 ? "toggle" : "next", now);
            haptics.play(Haptic::Select);
        } else {
            cc_leave_apps();
            open_music();
        }
    } else if (item == cc::Settings) {
        cc_leave_apps();
        close_music();
        view_route = ViewTravel::Forward;
        settings.open(); // Back from it lands where the shade was pulled down
        sound_intent(MenuCue::Open);
    } else if (item == cc::Power) {
        cc_open_sheet(cc::Sheet::PowerMenu);
    }
    dirty = true;
}

// A long press or X: a control's choices where it has some (its list or sheet), otherwise a small card that names it,
// says what it is doing and what it is for (Sheet::About).
void App::cc_details(int item) {
    if (item < 0) {
        return;
    }
    const bool locked = cc_wireless_locked();
    if ((item == cc::Wifi || item == cc::Bluetooth || item == cc::Beam) && !locked) {
        return cc_open_sheet(item == cc::Wifi        ? cc::Sheet::Wifi
                             : item == cc::Bluetooth ? cc::Sheet::Bluetooth
                                                     : cc::Sheet::Beam);
    }
    if (item == cc::Tile0 + CcPowerMode && hardware.power) {
        return cc_open_sheet(cc::Sheet::PowerMode);
    }
    if (item == cc::Tile0 + CcSharing && !locked) {
        return cc_open_sheet(cc::Sheet::Sharing);
    }
    if (item == cc::Tile0 + CcNearby && nearby_allowed()) {
        return cc_open_sheet(cc::Sheet::Nearby);
    }
    if (item == cc::Power) {
        return cc_open_sheet(cc::Sheet::PowerMenu);
    }
    cc.about = item;
    cc_open_sheet(cc::Sheet::About);
}

// ---- the sheets

void App::cc_open_sheet(cc::Sheet sheet) {
    const Uint32 now = s.GetTicks();
    cc.sheet = sheet;
    cc.closing = cc::Sheet::None;
    cc.sheet_at = now;
    cc.sheet_scroll = 0;
    cc.arm = {};
    cc.sheet_focus = 0;
    if (sheet == cc::Sheet::PowerMode) {
        cc.sheet_focus = std::clamp(system_preferences.power - 1, 0, 2);
    }
    if (sheet == cc::Sheet::Sharing) {
        cc.sheet_focus = device_status["sharing"] != "1" ? 0 : device_status["sharing_mode"] == "open" ? 1 : 2;
    }
    if (sheet == cc::Sheet::Wifi) {
        cc.sheet_focus = cc_list_count() ? 2 : 0;
        if (cc_wifi_on() && !cc_wireless_locked()) {
            cc_queue("device.scan");
        }
    }
    if (sheet == cc::Sheet::Bluetooth) {
        cc.sheet_focus = cc_list_count() ? 2 : 0;
        if (cc_bt_on() && !cc_wireless_locked()) {
            cc_queue("device.bt-scan");
        }
    }
    if (sheet == cc::Sheet::Beam) {
        beam_sheet_opened();
    }
    if (sheet == cc::Sheet::Nearby) {
        nearby_sheet_opened();
    }
    sound_intent(MenuCue::Open);
    dirty = true;
}

void App::cc_close_sheet() {
    if (cc.sheet == cc::Sheet::None) {
        return;
    }
    cc.closing = cc.sheet;
    cc.sheet_closed_at = s.GetTicks();
    cc.sheet = cc::Sheet::None;
    cc.arm = {};
    sound_intent(MenuCue::Back);
    dirty = true;
}

bool App::cc_list_sheet(cc::Sheet sheet) const {
    return sheet == cc::Sheet::Wifi || sheet == cc::Sheet::Bluetooth || sheet == cc::Sheet::Beam ||
           sheet == cc::Sheet::Nearby;
}

int App::cc_list_count() {
    if (cc.sheet == cc::Sheet::Beam) {
        return beam_list_count();
    }
    if (cc.sheet == cc::Sheet::Nearby) {
        return nearby_list_count();
    }
    if (cc.sheet == cc::Sheet::Wifi && cc_wifi_on()) {
        return std::max(0, std::atoi(device_status["network_count"].c_str()));
    }
    if (cc.sheet == cc::Sheet::Bluetooth && cc_bt_on()) {
        return std::max(0, std::atoi(device_status["bt_count"].c_str()));
    }
    return 0;
}

// The small sheets' rows: their words and whether each can be chosen.
std::vector<std::pair<std::string, bool>> App::cc_sheet_rows(cc::Sheet sheet) {
    const Uint32 now = s.GetTicks();
    switch (sheet) {
    case cc::Sheet::PowerMode:
        return {{power_names[0], true}, {power_names[1], true}, {power_names[2], true}};
    case cc::Sheet::Sharing:
        return {{"Off", true}, {"Open on this Wi-Fi", true}, {"Password protected", true}};
    case cc::Sheet::PowerMenu:
        return {{"Sleep", hardware.sleep},
                {cc.arm.armed(1, now) ? "Press again to restart" : "Restart", hardware.poweroff},
                {cc.arm.armed(2, now) ? "Press again to power off" : "Power off", hardware.poweroff}};
    default:
        return {};
    }
}

// Where a sheet sits: lists cover the shade under Wi-Fi and Bluetooth; the small ones float beside their tile.
SDL_Rect App::cc_sheet_box(cc::Sheet sheet) {
    if (cc_list_sheet(sheet)) {
        return cc_list_box;
    }
    const int w = sheet == cc::Sheet::About ? 340 : 300;
    int h = 16 + int(cc_sheet_rows(sheet).size()) * cc_small_row;
    if (sheet == cc::Sheet::Sharing && device_status["sharing"] == "1") {
        h += 78;
    }
    if (sheet == cc::Sheet::About) {
        h = cc_about_height();
    }
    // Under what opened it, or over it where the shade has no room below.
    const SDL_Rect from = cc_sheet_anchor(sheet);
    const int below = from.y + from.h + 10, above = from.y - 10 - h;
    return {std::clamp(from.x + from.w / 2 - w / 2, 24, 616 - w), below + h <= 470 ? below : std::max(8, above), w, h};
}

SDL_Rect App::cc_sheet_anchor(cc::Sheet sheet) {
    if (sheet == cc::Sheet::Wifi) {
        return cc_wide[0];
    }
    if (sheet == cc::Sheet::Bluetooth) {
        return cc_wide[1];
    }
    if (sheet == cc::Sheet::Beam) {
        return cc_wide[2];
    }
    if (sheet == cc::Sheet::Nearby) {
        return cc_item_box(cc::Tile0 + CcNearby);
    }
    if (sheet == cc::Sheet::PowerMenu) {
        return cc_item_box(cc::Power);
    }
    if (sheet == cc::Sheet::About) {
        return cc_item_box(std::max(0, cc.about));
    }
    return cc_item_box(cc::Tile0 + (sheet == cc::Sheet::PowerMode ? CcPowerMode : CcSharing));
}

// The About card's words for a control: its name, what it is doing now ("" when the name says it) and what it is for.
App::CcAbout App::cc_about(int item) {
    CcAbout about;
    const bool toggle = item >= cc::Tile0 && item <= cc::TileLast;
    if (toggle || item == cc::Settings || item == cc::Power) {
        const auto look = cc_item_look(item);
        about.icon = look.icon;
        about.airplane = look.airplane;
        about.name = look.title;
        if (toggle && item - cc::Tile0 != CcTheme && item - cc::Tile0 != CcPowerMode && item - cc::Tile0 != CcShot) {
            about.state = !look.enabled ? "Unavailable" : look.lit ? "On" : "Off";
        }
    }
    switch (item) {
    case cc::Wifi:
    case cc::Bluetooth:
    case cc::Beam:
        about.name = item == cc::Wifi ? "Wi-Fi" : item == cc::Bluetooth ? "Bluetooth" : "Beam";
        about.icon = SettingsIcon::Wifi;
        about.state = "Not on this profile";
        about.what = "Ask a grown-up to turn it on.";
        break;
    case cc::Tile0 + CcMute:
        about.what = "Silence every sound at once.";
        break;
    case cc::Tile0 + CcTheme:
        about.what = "Switch between the light and the dark look.";
        break;
    case cc::Tile0 + CcPowerMode:
        about.what = "Balance battery life and speed";
        break;
    case cc::Tile0 + CcAirplane:
        about.what = "Turn Wi-Fi and Bluetooth off together.";
        break;
    case cc::Tile0 + CcSharing:
        about.what = "Reach the card's files from a computer on this Wi-Fi.";
        break;
    case cc::Tile0 + CcUsb:
        about.what = "Files and SSH by cable; charging always works";
        break;
    case cc::Tile0 + CcHaptics:
        about.what = "A short buzz for buttons and taps.";
        break;
    case cc::Tile0 + CcSounds:
        about.what = "Menu sounds and menu music.";
        break;
    case cc::Tile0 + CcNearby:
        about.what = "See friends and befriend handhelds on the same Wi-Fi.";
        if (!nearby_allowed()) {
            about.state = "Not on this profile";
        }
        break;
    case cc::Tile0 + CcShot:
        about.what = "Save both screens to the Album.";
        break;
    case cc::Settings:
        about.what = "Everything else, in Settings.";
        break;
    case cc::Brightness:
        about.icon = SettingsIcon::Sun;
        about.name = "Brightness";
        about.data = std::to_string(system_preferences.brightness) + "%";
        about.what = "How bright both screens are.";
        break;
    case cc::Volume:
        about.icon = SettingsIcon::Volume;
        about.name = "Volume";
        about.data = hardware.volume_percent ? std::to_string(hardware.volume_percent) + "%" : std::string();
        if (!hardware.volume_percent) {
            about.state = "Muted";
        }
        about.what = "Tap the speaker to mute.";
        break;
    case cc::Music:
        about.icon = SettingsIcon::Music;
        about.name = "Music";
        about.what = "What is playing. Tap the card to open Music.";
        break;
    default:
        break;
    }
    return about;
}

bool App::look_nearby_on() const {
    return nearby_visibility() != nearby::Off;
}

int App::cc_about_height() {
    return cc_about(cc.about).data.empty() ? 128 : 154;
}

// A small card over the shade: the control's symbol, name and state, and a line on what it is for.
void App::cc_draw_about(SDL_Renderer* r, SDL_Rect box) {
    const auto about = cc_about(cc.about);
    const Color accent = theme.at("accent");
    fill_round(r, box.x + 16, box.y + 16, 44, 44, 22, theme.at("slot"));
    if (about.airplane) {
        cc_airplane_icon(r, box.x + 38, box.y + 38, 24, accent);
    } else {
        cc_symbol(r, about.icon, box.x + 38, box.y + 38, 24, accent);
    }
    const int tx = box.x + 74, room = box.w - 74 - 16;
    label(r, about.name, tx, box.y + 15, 20, "ink", room);
    std::string state = about.state.empty() ? std::string() : locale.text(about.state);
    if (!about.data.empty()) {
        state = about.data + (state.empty() ? "" : "  " + state);
    }
    if (!state.empty()) {
        raw_label(r, state, tx, box.y + 41, 15, "muted", room);
    }
    wrapped(r, about.what, box.x + 16, box.y + 72, 15, box.w - 32, 2);
}

void App::cc_sheet_choose(int row) {
    const Uint32 now = s.GetTicks();
    if (cc.sheet == cc::Sheet::About) {
        return; // a card to read
    }
    if (cc.sheet == cc::Sheet::Nearby) {
        return nearby_sheet_choose(row);
    }
    switch (cc.sheet) {
    case cc::Sheet::PowerMode:
        if (row + 1 != system_preferences.power) {
            change_system(0, row + 1 - system_preferences.power, false);
        }
        sound_intent(MenuCue::Confirm);
        cc_close_sheet();
        break;
    case cc::Sheet::Sharing: {
        const int current = device_status["sharing"] != "1" ? 0 : device_status["sharing_mode"] == "open" ? 1 : 2;
        if (row != current && !cc_busy("device.sharing-")) {
            cc_queue(row == 0 ? "device.sharing-off" : row == 1 ? "device.sharing-open" : "device.sharing-on");
        }
        sound_intent(MenuCue::Confirm);
        break; // stays up: the address and login appear in it once sharing is on
    }
    case cc::Sheet::PowerMenu:
        if (row == 0 && hardware.sleep) {
            cc_close(false);
            sleep_now();
        } else if (row >= 1 && hardware.poweroff) {
            if (!cc.arm.press(row, now)) {
                haptics.play(Haptic::Hold);
                break; // the second press within a few seconds goes ahead
            }
            cc_close(false);
            request_shutdown(row == 1 ? "reboot" : "poweroff");
        }
        break;
    case cc::Sheet::Wifi:
        if (row == 0) {
            cc_toggle_wifi();
        } else if (row == 1) {
            if (cc_wifi_on()) {
                cc_queue("device.scan");
            }
        } else {
            cc_wifi_choose(row - 2);
        }
        break;
    case cc::Sheet::Bluetooth:
        if (row == 0) {
            cc_toggle_bt();
        } else if (row == 1) {
            if (cc_bt_on()) {
                cc_queue("device.bt-scan");
            }
        } else {
            cc_bt_choose(row - 2);
        }
        break;
    case cc::Sheet::Beam:
        beam_choose(row);
        break;
    default:
        break;
    }
    dirty = true;
}

void App::cc_wifi_choose(int i) {
    const auto prefix = "network_" + std::to_string(i) + "_";
    const std::string id = device_status[prefix + "id"];
    if (id.empty()) {
        return;
    }
    if (device_status[prefix + "connected"] == "1") {
        return notify("Already connected.");
    }
    if (cc_busy("device.connect")) {
        return notify("One moment.");
    }
    const std::string security = device_status[prefix + "security"];
    if (security.find("802.1X") != std::string::npos) {
        return notify("This network requires an enterprise profile.");
    }
    network_id = id;
    std::ostringstream payload;
    if (device_status[prefix + "saved"] == "1") {
        payload << "{\"network\":" << std::quoted(id) << ",\"use_saved\":true}";
    } else if (security.empty()) {
        payload << "{\"network\":" << std::quoted(id) << ",\"password\":\"\"}";
    } else {
        // A new secured network: its password on the launcher's keyboard, then back to this list.
        cc.edit_page = int(settings.page);
        cc.edit_focus = settings.focus;
        cc_leave_apps();
        close_music();
        begin_edit(2);
        return;
    }
    cc_queue("device.connect", payload.str());
    sound_intent(MenuCue::Confirm);
}

// After the password: the page the shade was over, the shade down again and the Wi-Fi list in it.
bool App::cc_after_password() {
    if (cc.edit_page < 0) {
        return false;
    }
    settings.page = Page(cc.edit_page);
    settings.focus = cc.edit_focus;
    cc.edit_page = -1;
    cc_open(false);
    cc.sheet = cc::Sheet::Wifi;
    cc.sheet_at = s.GetTicks() - 1000;
    cc.sheet_focus = 0;
    dirty = true;
    return true;
}

void App::cc_bt_choose(int i) {
    const auto prefix = "bt_" + std::to_string(i) + "_";
    const std::string address = device_status[prefix + "address"];
    if (address.empty()) {
        return;
    }
    if (device_status[prefix + "connected"] == "1") {
        return notify("Already connected.");
    }
    if (cc_busy("device.bt-pair") || cc_busy("device.bt-forget")) {
        return notify("One moment.");
    }
    bluetooth_address = address;
    std::ostringstream payload;
    payload << "{\"address\":" << std::quoted(address) << "}";
    cc_queue("device.bt-pair", payload.str());
    sound_intent(MenuCue::Confirm);
}

// Keeps a list sheet's focused row in view.
void App::cc_sheet_follow() {
    if (!cc_list_sheet(cc.sheet) || cc.sheet_focus < 2) {
        if (cc.sheet_focus < 2) {
            cc.sheet_scroll = 0;
        }
        return;
    }
    const int view = cc_list_box.h - cc_list_head - 8, top = (cc.sheet_focus - 2) * cc_row_h;
    if (top < cc.sheet_scroll) {
        cc.sheet_scroll = top;
    }
    if (top + cc_row_h > cc.sheet_scroll + view) {
        cc.sheet_scroll = top + cc_row_h - view;
    }
    cc.sheet_scroll = std::clamp(cc.sheet_scroll, 0, std::max(0, cc_list_count() * cc_row_h - view));
}

void App::cc_sheet_key(int code) {
    if (cc.sheet == cc::Sheet::Beam) {
        return beam_key(code);
    }
    if (cc.sheet == cc::Sheet::Nearby) {
        return nearby_sheet_key(code);
    }
    if (cc.sheet == cc::Sheet::About) { // a card to read: A, B and X put it away
        if (code == 2 || code == 3 || code == 4 || code == 7 || code == 11) {
            cc_close_sheet();
        }
        dirty = true;
        return;
    }
    if (code == 3 || code == 7) {
        return cc_close_sheet();
    }
    const bool list = cc_list_sheet(cc.sheet);
    const int count = list ? 2 + cc_list_count() : int(cc_sheet_rows(cc.sheet).size());
    if (code == 11 && list) {
        return cc_sheet_choose(1);
    }
    if (code == 2 || code == 4) {
        return cc_sheet_choose(cc.sheet_focus);
    }
    int f = cc.sheet_focus;
    if (list) {
        // The switch and the refresh button share the header row.
        if (code == 0 || code == 13) {
            f = f == 1 ? 0 : f;
        } else if (code == 1 || code == 14) {
            f = f == 0 ? 1 : f;
        } else if (code == 8) {
            f = f <= 1 ? f : f == 2 ? 0 : f - 1;
        } else if (code == 9) {
            f = f <= 1 ? (count > 2 ? 2 : f) : std::min(count - 1, f + 1);
        }
    } else if (code == 8) {
        f = std::max(0, f - 1);
    } else if (code == 9) {
        f = std::min(count - 1, f + 1);
    }
    if (f != cc.sheet_focus) {
        cc.sheet_focus = f;
        cc_sheet_follow();
        sound_intent(MenuCue::Navigate);
    }
    dirty = true;
}

// ---- keys

// The keys while the shade is down. True when the shade took the key.
bool App::cc_key(int code) {
    if (!cc.shade.visible()) {
        return false;
    }
    cc.keys = true;
    dirty = true;
    if (cc.shade.target == 0) {
        return true; // leaving: nothing under it takes the key either
    }
    if (cc.sheet != cc::Sheet::None) {
        cc_sheet_key(code);
        return true;
    }
    const int item = cc.focus.item;
    switch (code) {
    case 3:
    case 7:
        cc_close();
        break;
    case 8:
    case 9:
        if (cc.focus.move(0, code == 8 ? -1 : 1)) {
            if (cc.focus.item == cc::Music) {
                cc.music_part = cc_music_loaded() ? 2 : 0;
            }
            sound_intent(MenuCue::Navigate);
        }
        break;
    case 0:
    case 1:
    case 13:
    case 14: {
        const int dir = code == 0 || code == 13 ? -1 : 1;
        if (item == cc::Brightness && hardware.brightness) {
            cc_set_brightness((system_preferences.brightness + 2) / 5 * 5 + dir * 5);
            sound_intent(MenuCue::Adjust);
        } else if (item == cc::Volume && hardware.volume) {
            cc_set_volume((hardware.volume_percent + 2) / 5 * 5 + dir * 5);
            sound_intent(MenuCue::Adjust);
        } else if (item == cc::Music && cc_music_loaded()) {
            const int part = std::clamp(cc.music_part + dir, 0, 3);
            if (part != cc.music_part) {
                sound_intent(MenuCue::Navigate);
            }
            cc.music_part = part;
        } else if (cc.focus.move(dir, 0)) {
            sound_intent(MenuCue::Navigate);
        }
        break;
    }
    case 2:
    case 4:
        cc_activate(item, item == cc::Music ? (cc_music_loaded() ? cc.music_part : 0) : 0);
        break;
    case 11:
        cc_details(item);
        break; // X: what it is, as a long press shows it
    default:
        break;
    }
    return true;
}

// Events that would go around action() (the switcher button, the preview's letter keys): while the shade is down
// they close it or do nothing. True when the event is taken.
bool App::cc_input(const SDL_Event& e, bool menu_key) {
    if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_n && !e.key.repeat &&
        (cc.shade.visible() || cc_available())) {
        // A keyboard's stand-in for Select (S stays Settings in the desktop preview).
        cc.keys = true;
        cc_gesture_at = s.GetTicks();
        if (cc.shade.visible() && cc.shade.target > 0) {
            cc_close();
        } else {
            cc_open();
        }
        return true;
    }
    if (!cc.shade.visible()) {
        return false;
    }
    if (menu_key) {
        cc_close();
        return true;
    }
    if (e.type == SDL_KEYDOWN) {
        switch (e.key.keysym.sym) {
        case SDLK_LEFT:
        case SDLK_RIGHT:
        case SDLK_UP:
        case SDLK_DOWN:
        case SDLK_RETURN:
        case SDLK_a:
        case SDLK_ESCAPE:
        case SDLK_b:
        case SDLK_x:
        case SDLK_s:
        case SDLK_VOLUMEUP:
        case SDLK_VOLUMEDOWN:
            return false; // the usual way, into action()
        case SDLK_LEFTBRACKET:
            action(13);
            return true;
        case SDLK_RIGHTBRACKET:
            action(14);
            return true;
        default:
            return true;
        }
    }
    if (e.type == SDL_JOYBUTTONDOWN && (e.jbutton.button == 4 || e.jbutton.button == 5)) {
        action(e.jbutton.button == 4 ? 13 : 14);
        return true;
    }
    if (e.type == SDL_MOUSEWHEEL) {
        return true;
    }
    return false;
}

// Select on the handheld: opens the shade, or closes it. False where Select means something else (the photo).
bool App::cc_select() {
    if (cc.shade.visible() && cc.shade.target > 0) {
        cc.keys = true;
        cc_close();
        return true;
    }
    if (!cc_available()) {
        return false;
    }
    cc.keys = true;
    cc_gesture_at = s.GetTicks();
    cc_open();
    return true;
}

// ---- touch

// Every lower-screen touch passes here first (pointer_begin/move/end: kind 0, 1, 2). True when it is the shade's.
bool App::cc_pointer(int kind, int x, int y) {
    using Touch = cc::Ui::Touch;
    if (cc.passing) {
        return false;
    }
    const Uint32 now = s.GetTicks();
    if (kind == 3) {
        // The touch was taken away (the panel's driver cancelled it): a pull settles where it is nearest, a slider
        // lets go, and nothing is pressed.
        if (cc.touch == Touch::None) {
            return false;
        }
        if (cc.touch == Touch::Pull) {
            const bool open = cc.shade.shown >= .5;
            cc.shade.release(open, 0, 480);
            if (!preferences.animations) {
                cc.shade.snap(open);
            }
            cc.ticked = now;
        }
        brightness_drag = volume_drag = false;
        cc.touch = Touch::None;
        cc.slider = -1;
        dirty = true;
        return true;
    }
    if (kind == 0) {
        cc.touch = Touch::None;
        cc.finger.reset();
        cc.finger.add(now, y);
        cc.down_x = x;
        cc.down_y = y;
        if (!cc.shade.visible()) {
            // The top strip of the lower screen: the start of a pull, or a tap that goes to the page after all.
            if (y >= 14 || !cc_available()) {
                return false;
            }
            cc.touch = Touch::Candidate;
            cc.from_top = false;
            cc_gesture_at = now;
            return true;
        }
        cc.keys = false;
        dirty = true;
        if (cc.shade.target == 0) {
            cc.touch = Touch::Swallow; // on its way up; this touch is not the page's either
            return true;
        }
        const int top = cc_top(), ly = y - top;
        if (y >= top + 480) {
            cc.touch = Touch::Outside; // below a shade still on its way down
            return true;
        }
        if (cc.sheet != cc::Sheet::None) {
            const SDL_Rect box = cc_sheet_box(cc.sheet);
            if (!point_in(box, x, ly)) {
                cc.touch = Touch::Outside;
                return true;
            }
            if (const auto rail = cc_rail(); x >= box.x + box.w - 44 && rail.hit(ly) && !beam.menu) {
                cc.touch = Touch::Rail;
                cc.press = -1;
                cc.rail_grab = rail.grab(ly, cc.sheet_scroll);
                cc.sheet_scroll = rail.seek(ly, cc.rail_grab);
                return true;
            }
            cc.touch = Touch::Press;
            cc.press = cc_sheet_hit(x, ly);
            cc.scroll_from = cc.sheet_scroll;
            return true;
        }
        int part = 0;
        const int item = cc_hit(x, ly, part);
        cc.press = item;
        cc.part = part;
        cc.was_down = true;
        cc.pressed_at = s.GetTicks(); // held still this long, it shows what the control is (cc_update)
        if ((item == cc::Brightness && hardware.brightness) || (item == cc::Volume && hardware.volume)) {
            cc.touch = Touch::Slider;
            cc.slider = item;
            cc_slide(item, x);
            return true;
        }
        cc.touch = Touch::Press;
        return true;
    }
    if (cc.touch == Touch::None) {
        return false;
    }
    if (kind == 1) {
        cc.finger.add(now, y);
    }
    const int dx = x - cc.down_x, dy = y - cc.down_y;
    switch (cc.touch) {
    case Touch::Candidate:
        if (kind == 1) {
            if (dy > 10 && dy > std::abs(dx)) {
                cc.touch = Touch::Pull;
                cc.was_down = false;
                cc_open_prepare();
                cc.shade.hold((y + 10) / 480.0);
                dirty = true;
            } else if (std::abs(dx) > 18 || dy < -10) {
                // Sideways or up: the page's own drag after all.
                cc.touch = Touch::None;
                cc.passing = true;
                pointer_begin(cc.down_x, cc.down_y);
                pointer_move(x, y);
                cc.passing = false;
            }
            return true;
        }
        // Lifted where it began: a tap on the page.
        cc.touch = Touch::None;
        cc.passing = true;
        pointer_begin(cc.down_x, cc.down_y);
        cc.passing = false;
        return false; // and its release goes on to the page
    case Touch::Pull: {
        const double fraction = cc.was_down ? 1 + dy / 480.0 : (y + 10) / 480.0;
        if (kind == 1) {
            cc.shade.hold(fraction);
            dirty = true;
            return true;
        }
        const double speed = cc.finger.estimate(now);
        const bool open = cc.was_down ? !cc::Shade::closes(fraction, speed) : cc::Shade::opens(fraction, speed);
        cc.shade.release(open, speed, 480);
        if (!preferences.animations) {
            cc.shade.snap(open);
        }
        if (open && !cc.was_down) {
            sound_intent(MenuCue::Open);
        }
        if (!open) {
            if (cc.was_down) {
                sound_intent(MenuCue::Back);
            }
            cc.sheet = cc::Sheet::None;
        }
        cc.ticked = now;
        cc.touch = Touch::None;
        dirty = true;
        return true;
    }
    case Touch::Slider:
        if (kind == 1) {
            cc_slide(cc.slider, x);
        } else {
            brightness_drag = volume_drag = false;
            if (cc.slider == cc::Brightness) {
                brightness_changed = now; // saved a moment after the lift
            }
            cc.touch = Touch::None;
            cc.slider = -1;
        }
        dirty = true;
        return true;
    case Touch::Press:
        if (kind == 1) {
            // A list sheet scrolls under the finger; anywhere else a push up takes the shade back up with it.
            if (cc.sheet != cc::Sheet::None) {
                if (cc_list_sheet(cc.sheet) && std::abs(dy) > 10 &&
                    cc.down_y - cc_top() >= cc_list_box.y + cc_list_head) {
                    cc.touch = Touch::Scroll;
                }
            } else if (dy < -12 && -dy > std::abs(dx)) {
                cc.touch = Touch::Pull;
                cc.was_down = true;
                cc.shade.hold(1 + dy / 480.0);
            }
            if (std::abs(dx) > 16 || std::abs(dy) > 16) {
                cc.pressed_at = 0; // a drag is not a long press
            }
            if (cc.touch == Touch::Scroll) {
                cc_scroll_to(cc.scroll_from - dy);
            }
            dirty = true;
            return true;
        }
        cc.touch = Touch::None;
        if (std::abs(dx) > 16 || std::abs(dy) > 16) {
            return true; // a drag that went nowhere
        }
        if (cc.sheet != cc::Sheet::None) {
            if (cc.press >= 0 && cc_sheet_hit(x, y - cc_top()) == cc.press) {
                cc_sheet_choose(cc.press);
            }
        } else if (cc.press >= 0) {
            int part = 0;
            if (cc_hit(x, y - cc_top(), part) == cc.press) {
                cc_activate(cc.press, cc.press == cc::Music ? part : cc.part);
            }
        }
        dirty = true;
        return true;
    case Touch::Scroll:
        if (kind == 1) {
            cc_scroll_to(cc.scroll_from - dy);
        } else {
            cc.touch = Touch::None;
        }
        dirty = true;
        return true;
    case Touch::Rail:
        if (kind == 1) {
            cc.sheet_scroll = cc_rail().seek(y - cc_top(), cc.rail_grab);
        } else {
            cc.touch = Touch::None;
        }
        dirty = true;
        return true;
    case Touch::Outside:
        if (kind == 2) {
            cc.touch = Touch::None;
            if (std::abs(dx) < 16 && std::abs(dy) < 16) {
                if (cc.sheet != cc::Sheet::None) {
                    cc_close_sheet();
                } else {
                    cc_close();
                }
            }
        }
        return true;
    default:
        if (kind == 2) {
            cc.touch = Touch::None;
        }
        return true;
    }
}

// A list sheet's scrollbar, in shade coordinates: the launcher's own, at the rows' right. Beam's rows and head are
// the same heights (beam_row, beam_head).
ScrollRail App::cc_rail() {
    if (!cc_list_sheet(cc.sheet) || (cc.sheet == cc::Sheet::Nearby && nearby_card())) {
        return {};
    }
    const int view = cc_list_box.h - cc_list_head - 8;
    return ScrollRail::of(cc_list_box.y + cc_list_head + 4, cc_list_box.h - cc_list_head - 14, view,
                          cc_list_count() * cc_row_h - view);
}

void App::cc_scroll_to(int scroll) {
    const int view = cc_list_box.h - cc_list_head - 8;
    cc.sheet_scroll = std::clamp(scroll, 0, std::max(0, cc_list_count() * cc_row_h - view));
}

void App::cc_open_prepare() {
    if (cc.shade.visible()) {
        return;
    }
    cc.sheet = cc.closing = cc::Sheet::None;
    cc.arm = {};
    cc.music_part = 2;
    cc.focus.to(cc::Wifi);
    cc.keys = false;
    hold.clear();
    if (worker <= 0) {
        start_worker("device.info");
    }
    cc.ticked = s.GetTicks();
}

void App::cc_slide(int item, int x) {
    const SDL_Rect b = cc_item_box(item);
    const double v = std::clamp(double(x - b.x - 22) / double(b.w - 44), 0.0, 1.0);
    if (item == cc::Brightness) {
        brightness_drag = true;
        cc_set_brightness(5 + int(std::lround(v * 95)));
    } else {
        volume_drag = true;
        cc_set_volume(int(std::lround(v * 100)));
    }
}

// A sheet's row under (x, y) in shade coordinates: for the lists 0 the switch, 1 refresh, 2 on the networks or
// devices; -1 for none.
int App::cc_sheet_hit(int x, int y) {
    if (cc.sheet == cc::Sheet::Beam) {
        return beam_hit(x, y);
    }
    if (cc.sheet == cc::Sheet::Nearby) {
        return nearby_sheet_hit(x, y);
    }
    if (cc.sheet == cc::Sheet::About) {
        return -1; // a card to read
    }
    const SDL_Rect box = cc_sheet_box(cc.sheet);
    if (!point_in(box, x, y)) {
        return -1;
    }
    if (cc_list_sheet(cc.sheet)) {
        if (y < box.y + cc_list_head) {
            return x >= box.x + box.w - 64 ? 1 : x >= box.x + box.w - 200 ? 0 : -1;
        }
        const int row = (y - box.y - cc_list_head + cc.sheet_scroll) / cc_row_h;
        return row >= 0 && row < cc_list_count() ? 2 + row : -1;
    }
    const auto rows = cc_sheet_rows(cc.sheet);
    const int row = (y - box.y - 8) / cc_small_row;
    return row >= 0 && row < int(rows.size()) && rows[size_t(row)].second ? row : -1;
}

// The upper screen's touches (from zoom_top_touch, before the pinch and Snake's secret). A pull down from its status bar
// brings the shade down too; while it is down a tap up there puts it away. True when the touch is the shade's.
bool App::cc_top_touch(int kind, int x, int y, Uint32 now) {
    using Touch = cc::Ui::Touch;
    if (cc.shade.visible() && !(cc.touch == Touch::Pull && cc.from_top)) {
        if (kind == 0) {
            cc.touch = Touch::Swallow;
            cc.from_top = true;
            cc.down_x = x;
            cc.down_y = y;
        } else if (kind == 2 && cc.from_top && cc.touch == Touch::Swallow) {
            cc.touch = Touch::None;
            if (std::abs(x - cc.down_x) < 20 && std::abs(y - cc.down_y) < 20 && cc.shade.target > 0) {
                cc_close();
            }
        }
        return true;
    }
    if (kind == 0) {
        if (y < 56 && cc_available()) {
            cc.touch = Touch::Candidate;
            cc.from_top = true;
            cc_gesture_at = now;
            cc.down_x = x;
            cc.down_y = y;
            cc.finger.reset();
            cc.finger.add(now, y);
        }
        return false; // the pinch and the snake's secret see the press too, until it is a pull
    }
    if (!cc.from_top) {
        return false;
    }
    if (cc.touch == Touch::Candidate) {
        if (kind == 1 && y - cc.down_y > 12 && y - cc.down_y > std::abs(x - cc.down_x)) {
            cc.touch = Touch::Pull;
            cc.was_down = false;
            zoom_pinch_step(cross_pinch.touch(true, 3, x, y), now); // not half of a pinch after all
            cc_open_prepare();
            cc.finger.add(now, y);
            cc.shade.hold((y - cc.down_y) / 300.0);
            dirty = true;
            return true;
        }
        if (kind >= 2) {
            cc.touch = Touch::None;
        }
        return false;
    }
    if (cc.touch != Touch::Pull) {
        return false;
    }
    // The upper screen is a shorter run: 300 px brings it all the way down.
    const double fraction = (y - cc.down_y) / 300.0;
    if (kind == 1) {
        cc.finger.add(now, y);
        cc.shade.hold(fraction);
    } else {
        const double speed = cc.finger.estimate(now) * 480 / 300;
        const bool open = kind == 2 && cc::Shade::opens(fraction, speed);
        cc.shade.release(open, speed, 480);
        if (!preferences.animations) {
            cc.shade.snap(open);
        }
        if (open) {
            sound_intent(MenuCue::Open);
        }
        cc.touch = Touch::None;
        cc.from_top = false;
        cc.ticked = now;
    }
    dirty = true;
    return true;
}

// ---- drawing

void App::cc_airplane_icon(SDL_Renderer* r, int cx, int cy, int size, Color ink) {
    if (!preferences.rich_icons) {
        static constexpr std::string_view plane = "....##......"
                                                  "....###....."
                                                  ".....###...."
                                                  "#.....###..."
                                                  "##########.."
                                                  "###########."
                                                  "##########.."
                                                  "#.....###..."
                                                  ".....###...."
                                                  "....###....."
                                                  "....##......"
                                                  "............";
        draw_pixel_glyph(s, r, plane, cx, cy, size, ink);
        return;
    }
    cc_painted(r, 1000, cx, cy, size, ink,
               [&](SDL_Renderer* t, int x, int y, int px, Color c) { cc_plane(t, x, y, px, c); });
}

// Seen from above, nose to the right: a body, two swept wings and a small tail.
void App::cc_plane(SDL_Renderer* r, int cx, int cy, int size, Color ink) {
    const double k = size / 24.0;
    const auto X = [&](double v) {
        return cx + int(std::lround((v - 12) * k));
    };
    const auto Y = [&](double v) {
        return cy + int(std::lround((v - 12) * k));
    };
    // Plain fills only: this also paints into cc_painted's texture, where the panel-aware shapes would scale twice.
    s.SetRenderDrawColor(r, ink.r, ink.g, ink.b, 255);
    const SDL_Rect body{X(2.5), Y(10.6), std::max(3, int(std::lround(19.5 * k))),
                        std::max(2, int(std::lround(2.8 * k)))};
    s.RenderFillRect(r, &body);
    const SDL_Rect nose{body.x + body.w, body.y + 1, std::max(1, int(std::lround(1.2 * k))), std::max(1, body.h - 2)};
    s.RenderFillRect(r, &nose);
    // A wing: rows from the body out to its tip, each shorter and further back.
    auto wing = [&](double root_x, double root_w, double tip_x, double tip_w, double from_y, double to_y) {
        const int a = Y(from_y), b = Y(to_y), step = a < b ? 1 : -1;
        const int n = std::abs(b - a);
        for (int i = 0; i <= n; i++) {
            const double t = n ? double(i) / n : 0;
            const double left = root_x + (tip_x - root_x) * t, width = root_w + (tip_w - root_w) * t;
            SDL_Rect row{X(left), a + i * step, std::max(1, int(std::lround(width * k))), 1};
            s.RenderFillRect(r, &row);
        }
    };
    wing(9, 7, 6.5, 3.2, 10.6, 2.5);
    wing(9, 7, 6.5, 3.2, 13.4, 21.5);
    wing(3, 3.5, 2, 2.2, 10.6, 6.5);
    wing(3, 3.5, 2, 2.2, 13.4, 17.5);
}

// A symbol in one colour, in either icon style: the rich style's pictures are full colour and cannot light up with
// their tile.
void App::cc_symbol(SDL_Renderer* r, SettingsIcon icon, int cx, int cy, int size, Color ink) {
    if (!preferences.rich_icons && draw_pixel_icon(s, r, icon, cx, cy, size, ink)) {
        return;
    }
    draw_settings_icon(s, r, icon, cx, cy, size, ink); // rastered at the panel's pixels already
}

// A symbol drawn with plain fills (the airplane), on a larger panel (the RG DS Plus): painted once at the panel's own
// pixels into a surface by SDL's software renderer and uploaded, then copied in its colour. Fills through SDL's 1.6
// scale came out uneven. It used to be a render-target texture: a target switch in the middle of the upper panel's
// frame left that renderer drawing into a corner of the screen, black around it, while the shade was down on the
// Plus (2026-11-29). At 1x it is drawn directly.
template <class Paint>
void App::cc_painted(SDL_Renderer* r, int id, int cx, int cy, int size, Color ink, Paint&& paint) {
    const float k = panel_scale(s, r);
    if (k < 1.2f) {
        paint(r, cx, cy, size, ink);
        return;
    }
    const int px = std::clamp(int(std::lround(size * k)), size, 256);
    const auto key = std::make_tuple(r, id, px);
    auto found = cc_symbols.find(key);
    if (found == cc_symbols.end()) {
        SDL_Texture* texture = nullptr;
        if (SDL_Surface* surface = s.CreateRGBSurfaceWithFormat(0, px, px, 32, SDL_PIXELFORMAT_ARGB8888)) {
            if (SDL_Renderer* soft = s.CreateSoftwareRenderer(surface)) {
                s.SetRenderDrawBlendMode(soft, SDL_BLENDMODE_NONE);
                s.SetRenderDrawColor(soft, 255, 255, 255, 0);
                s.RenderClear(soft);
                paint(soft, px / 2, px / 2, px, Color{255, 255, 255});
                s.DestroyRenderer(soft);
                texture = s.CreateTextureFromSurface(r, surface);
                if (texture) {
                    s.SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
                }
            }
            s.FreeSurface(surface);
        }
        found = cc_symbols.emplace(key, texture).first;
    }
    if (!found->second) {
        paint(r, cx, cy, size, ink); // no software renderer here: the plain way
        return;
    }
    s.SetTextureColorMod(found->second, ink.r, ink.g, ink.b);
    s.SetTextureAlphaMod(found->second, 255);
    const float left = std::round(cx * k - px / 2.f) / k, top = std::round(cy * k - px / 2.f) / k;
    const SDL_FRect to{left, top, px / k, px / k};
    s.RenderCopyF(r, found->second, nullptr, &to);
}

// A song's cover in a box of any size, from one of the sizes the music engine keeps (44, 88, 200).
void App::cc_cover(SDL_Renderer* r, const std::string& key, SDL_Rect box, int source) {
    if (!key.empty()) {
        const fs::path file = music.folder / "art" / (key + "-" + std::to_string(source) + ".bmp");
        if (!media.ready(r, file)) {
            media.request(r, file);
        }
        if (media.draw(r, file, box, false, 255, true, control_radius)) {
            return;
        }
    }
    fill_round(r, box.x, box.y, box.w, box.h, control_radius, theme.at("slot"));
    music_glyph(r, MusicGlyph::Note, box.x + box.w / 2, box.y + box.h / 2, preferences.rich_icons ? box.w / 2 : 24,
                theme.at("muted"));
}

// A card of the shade: its body blends from the panel to the accent as it lights, a ring shows the D-pad's focus.
void App::cc_card(SDL_Renderer* r, SDL_Rect b, double lit, bool pressed, bool focused, bool enabled, int radius) {
    if (focused) {
        round_rect(r, b.x - 5, b.y - 5, b.w + 10, b.h + 10, radius + 5, "accent");
        round_rect(r, b.x - 2, b.y - 2, b.w + 4, b.h + 4, radius + 2, "background");
    }
    alpha_round(r, b.x, b.y + 3, b.w, b.h, radius, shadow_colour(), preferences.dark ? 70 : 24);
    const Color panel = theme.at("panel"), accent = theme.at("accent");
    const Color body = enabled ? blend(panel, accent, int(std::lround(std::clamp(lit, 0.0, 1.0) * 100)))
                               : blend(panel, theme.at("background"), 40);
    cc_body(r, b, radius, body, pressed);
}

// A flat body with a rim and a lit top edge: three fills, where a row-by-row
// gradient is a draw per row on the handheld's GPU and bands at the RG DS Plus's 1.6 scale.
void App::cc_body(SDL_Renderer* r, SDL_Rect b, int radius, Color body, bool pressed) {
    const Color white{255, 255, 255}, black{0, 0, 0};
    const int lum = (body.r * 3 + body.g * 6 + body.b) / 10;
    const int sink = pressed ? 2 : 0;
    b.y += sink;
    fill_round(r, b.x, b.y, b.w, b.h, radius, blend(body, black, lum > 200 ? 14 : 24));
    fill_round(r, b.x + 1, b.y + 1, b.w - 2, b.h - 2, std::max(0, radius - 1), pressed ? blend(body, black, 6) : body);
    if (b.h > 12) { // glass along the top edge, as the toasts and the DSi's cards have
        alpha_round(r, b.x + radius / 2 + 2, b.y + 1, b.w - radius - 4, 1, 0, white,
                    pressed     ? 20
                    : lum > 200 ? 160
                                : 70);
    }
}

double App::cc_lit(int slot, bool lit) {
    const Uint32 now = s.GetTicks();
    auto& motion = cc.lit[size_t(std::clamp(slot, 0, int(cc.lit.size()) - 1))];
    if (motion.set(lit, now, preferences.animations)) {
        micro_until = std::max(micro_until, now + 170);
    }
    return motion.at_time(now, preferences.animations);
}

void App::cc_wide_tile(SDL_Renderer* r, int item, int top, bool pressed, bool focused) {
    const SDL_Rect base = cc_wide[item];
    const SDL_Rect b{base.x, base.y + top, base.w, base.h};
    const bool wifi = item == cc::Wifi, beam_tile = item == cc::Beam;
    const bool supported = beam_tile || device_status[wifi ? "wifi_supported" : "bt_supported"] != "0";
    const bool enabled = supported && !cc_wireless_locked();
    const bool on = beam_tile ? beam_lit() : wifi ? cc_wifi_on() : cc_bt_on();
    const bool busy = beam_tile ? false
                      : wifi    ? cc_busy("device.wifi-") || cc_busy("device.connect")
                                : cc_busy("device.bt-on") || cc_busy("device.bt-off") || cc_busy("device.bt-pair");
    const double lit = cc_lit(item, on && enabled);
    cc_card(r, b, lit, pressed && cc.part == 0, focused, enabled, card_radius);
    const Color accent = theme.at("accent"), on_accent = theme.at("on_accent"), ink = theme.at("ink"),
                muted = theme.at("muted");
    const int amount = int(std::lround(lit * 100));
    // The symbol in a round well.
    const int wx = b.x + 12, wy = b.y + b.h / 2 - 19;
    fill_round(r, wx, wy, 38, 38, 19,
               lit > .5 ? blend(accent, Color{255, 255, 255}, preferences.dark ? 14 : 22) : theme.at("slot"));
    const Color symbol = enabled ? blend(accent, on_accent, amount) : muted;
    if (wifi) {
        cc_symbol(r, SettingsIcon::Wifi, wx + 19, wy + 19, 21, symbol);
    } else if (beam_tile) {
        beam_glyph(r, wx + 19, wy + 19, 23, symbol);
    } else {
        music_glyph(r, MusicGlyph::Bluetooth, wx + 19, wy + 19, 21, symbol);
    }
    // Its name and what it is doing.
    std::string state;
    bool data = false;
    if (beam_tile) {
        state = beam_tile_state();
        data = true; // already in the player's language, or a name
    } else if (!supported) {
        state = "Unavailable";
    } else if (cc_wireless_locked()) {
        state = "Not on this profile";
    } else if (busy) {
        state = "Working…";
    } else if (wifi) {
        if (!on) {
            state = "Off";
        } else if (device_status["wifi_connected"] == "1" && !device_status["connection"].empty()) {
            state = device_status["connection"];
            data = true;
        } else {
            state = !device_status["wifi_joining"].empty() ? "Connecting…" : "Not connected";
        }
    } else {
        state = on ? "On" : "Off";
        const int count = std::atoi(device_status["bt_count"].c_str());
        for (int i = 0; on && i < count; i++) {
            if (device_status["bt_" + std::to_string(i) + "_connected"] == "1") {
                state = device_status["bt_" + std::to_string(i) + "_name"];
                data = true;
                break;
            }
        }
    }
    // What it is connected to, or on / off: its name is the symbol (and comes with a long press).
    const Color state_ink = enabled ? blend(ink, on_accent, amount) : muted;
    const int tx = b.x + 58, room = b.w - 58 - 12, size = 17;
    const int ty = centred_label_y(data ? state : locale.text(state), size, b.y + b.h / 2);
    if (data) {
        raw_label_colour(r, state, tx, ty, size, state_ink, room);
    } else {
        label_colour(r, state, tx, ty, size, state_ink, room);
    }
    // Something waiting for an answer, or on its way: a small accent dot on the tile's corner.
    if (beam_tile && (beam.status.job == "asked" || beam.status.job == "moving")) {
        const Uint32 now = s.GetTicks();
        const double pulse = preferences.animations ? std::sin(now * .006) * .5 + .5 : 1;
        fill_round(r, b.x + b.w - 14, b.y + 6, 9, 9, 4, blend(accent, on_accent, int(pulse * 60)));
        if (preferences.animations) {
            micro_until = std::max(micro_until, now + 40);
        }
    }
}

// What a symbol in the grid shows: a toggle's look, or Settings and Power, which open something.
App::CcTileLook App::cc_item_look(int item) {
    if (item >= cc::Tile0 && item <= cc::TileLast) {
        return cc_tile_look(item - cc::Tile0);
    }
    CcTileLook look;
    look.icon = item == cc::Settings ? SettingsIcon::System : SettingsIcon::Shutdown;
    look.title = item == cc::Settings ? "Settings" : "Power";
    return look;
}

// A symbol of the grid on its card, lit in the accent while on. No words: a long press names it (cc_details).
void App::cc_grid_tile(SDL_Renderer* r, int item, int top, bool pressed, bool focused) {
    SDL_Rect b = cc_item_box(item);
    b.y += top;
    const auto look = cc_item_look(item);
    const bool toggle = item >= cc::Tile0 && item <= cc::TileLast;
    const double lit = toggle ? cc_lit(item, look.lit && look.enabled) : 0;
    cc_card(r, b, lit, pressed, focused, look.enabled, card_radius);
    const int amount = int(std::lround(lit * 100));
    const Color accent = theme.at("accent"), on_accent = theme.at("on_accent"), muted = theme.at("muted");
    Color symbol = look.enabled ? blend(accent, on_accent, amount) : muted;
    const int cx = b.x + b.w / 2, cy = b.y + b.h / 2, size = 26;
    if (look.busy && preferences.animations) {
        // Working: the symbol breathes.
        const double pulse = .5 + .5 * std::sin(s.GetTicks() * .012);
        symbol = blend(symbol, blend(theme.at("panel"), accent, amount), int(pulse * 55));
        micro_until = std::max(micro_until, s.GetTicks() + 40);
    }
    if (look.airplane) {
        cc_airplane_icon(r, cx, cy, size, symbol);
    } else {
        cc_symbol(r, look.icon, cx, cy, size, symbol);
    }
}

void App::cc_slider(SDL_Renderer* r, int item, int top, bool focused) {
    SDL_Rect b = cc_item_box(item);
    b.y += top;
    const bool bright = item == cc::Brightness, available = bright ? hardware.brightness : hardware.volume;
    const int value = bright ? system_preferences.brightness : hardware.volume_percent;
    const double v = bright ? (value - 5) / 95.0 : value / 100.0;
    const int radius = b.h / 2;
    if (focused) {
        round_rect(r, b.x - 5, b.y - 5, b.w + 10, b.h + 10, radius + 5, "accent");
        round_rect(r, b.x - 2, b.y - 2, b.w + 4, b.h + 4, radius + 2, "background");
    }
    sunken_track(r, b.x, b.y, b.w, b.h, radius);
    const int inner = b.h - 4, fill = inner + int(std::lround(std::clamp(v, 0.0, 1.0) * (b.w - 4 - inner)));
    const Color accent = available ? theme.at("accent") : theme.at("muted");
    const bool held = cc.touch == cc::Ui::Touch::Slider && cc.slider == item;
    cc_body(r, {b.x + 2, b.y + 2, fill, inner}, inner / 2, accent, held);
    // A grip at the end of the lit part.
    if (fill > inner + 8) {
        fill_round(r, b.x + 2 + fill - 14, b.y + 14, 4, b.h - 28, 2, blend(accent, Color{255, 255, 255}, 45));
    }
    const bool muted = !bright && value == 0;
    if (bright) {
        cc_symbol(r, SettingsIcon::Sun, b.x + 2 + inner / 2, b.y + b.h / 2, 22, theme.at("on_accent"));
    } else {
        music_glyph(r, MusicGlyph::Speaker, b.x + 2 + inner / 2, b.y + b.h / 2, preferences.rich_icons ? 22 : 24,
                    theme.at("on_accent"), muted ? 120 : 255);
    }
    if (muted) {
        // A stroke through the speaker.
        for (int i = -8; i <= 8; i++) {
            SDL_Rect dot{b.x + 2 + inner / 2 + i - 1, b.y + b.h / 2 + i - 1, 3, 3};
            tint_rect(r, dot.x, dot.y, dot.w, dot.h, theme.at("on_accent"));
        }
    }
    const std::string shown =
        available ? (muted ? locale.text("Muted") : std::to_string(value) + "%") : locale.text("Unavailable");
    const int tw = label_width(shown, 18, false), tx = b.x + b.w - 18 - tw;
    raw_label_colour(r, shown, tx, centred_label_y(shown, 18, b.y + b.h / 2), 18,
                     b.x + 2 + fill > tx - 6 ? theme.at("on_accent") : theme.at("muted"), 140);
}

void App::cc_music_card(SDL_Renderer* r, int top, bool pressed, int pressed_part, bool focused) {
    SDL_Rect b = cc_music;
    b.y += top;
    const bool loaded = cc_music_loaded();
    cc_card(r, b, 0, pressed && pressed_part == 0, focused && (!loaded || cc.music_part == 0), true, card_radius);
    const Color accent = theme.at("accent");
    if (!loaded) {
        fill_round(r, b.x + 10, b.y + 10, 56, 56, control_radius, theme.at("slot"));
        music_glyph(r, MusicGlyph::Note, b.x + 38, b.y + 38, preferences.rich_icons ? 28 : 24, theme.at("accent"));
        label(r, "Music", b.x + 80, b.y + 14, 20, "ink", 300);
        label(r, "Nothing playing", b.x + 80, b.y + 42, preferences.pixel ? 16 : 15, "muted", 300);
        const std::string open = locale.text("Open");
        const int w = std::max(92, label_width(open, 18, false) + 36);
        secondary_button(r, b.x + b.w - w - 14, b.y + 20, w, 36, 18, pressed);
        raw_label(r, open, b.x + b.w - 14 - w / 2 - label_width(open, 18, false) / 2,
                  centred_label_y(open, 18, b.y + 38), 18, "accent", w);
        return;
    }
    const int track = music.current_track();
    const std::string art = track >= 0 ? music.library.tracks[size_t(track)].art : std::string();
    cc_cover(r, art, {b.x + 8, b.y + 8, 60, 60}, 88);
    const std::string title = track >= 0 ? music.library.title(track) : MusicLibrary::stem(music.now.path);
    std::string artist = track >= 0 ? music.library.artist(track) : std::string();
    if (artist.empty()) {
        artist = locale.text("Unknown artist");
    }
    raw_label(r, title, b.x + 80, b.y + 12, 20, "ink", b.w - 80 - 184);
    raw_label(r, artist, b.x + 80, b.y + 40, preferences.pixel ? 16 : 15, "muted", b.w - 80 - 184);
    if (music.now.duration_ms > 0) {
        const int span = b.w - 80 - 190,
                  lit = int(std::lround(
                      span * std::clamp(double(music.now.position_ms) / double(music.now.duration_ms), 0.0, 1.0)));
        fill_round(r, b.x + 80, b.y + b.h - 10, span, 3, 1, theme.at("slot"));
        if (lit > 2) {
            fill_round(r, b.x + 80, b.y + b.h - 10, lit, 3, 1, accent);
        }
    }
    const std::array<MusicGlyph, 3> glyphs = {MusicGlyph::Previous,
                                              music.playing() ? MusicGlyph::Pause : MusicGlyph::Play, MusicGlyph::Next};
    for (int i = 0; i < 3; i++) {
        const int cx = b.x + b.w - 144 + i * 56, cy = b.y + b.h / 2, size = i == 1 ? 48 : 42;
        const bool down = pressed && pressed_part == i + 1, ring_on = focused && cc.keys && cc.music_part == i + 1;
        if (ring_on) {
            round_rect(r, cx - size / 2 - 4, cy - size / 2 - 4, size + 8, size + 8, size / 2 + 4, "accent");
        }
        if (ring_on) {
            round_rect(r, cx - size / 2 - 1, cy - size / 2 - 1, size + 2, size + 2, size / 2 + 1, "background");
        }
        raised_pill(r, cx - size / 2, cy - size / 2, size, size, size / 2, i == 1 ? accent : theme.at("panel"),
                    down ? 1 : 0);
        music_glyph(r, glyphs[size_t(i)], cx + (i == 1 && !music.playing() ? 1 : 0), cy, i == 1 ? 24 : 20,
                    i == 1 ? theme.at("on_accent") : accent);
    }
}

void App::cc_draw_sheet(SDL_Renderer* r, cc::Sheet sheet, int top, double t) {
    const SDL_Rect to = cc_sheet_box(sheet), from = cc_sheet_anchor(sheet);
    const double e = cc_ease(t);
    auto mix = [&](int a, int b) {
        return int(std::lround(a + (b - a) * e));
    };
    const SDL_Rect box{mix(from.x, to.x), mix(from.y, to.y) + top, mix(from.w, to.w), mix(from.h, to.h)};
    const bool list = cc_list_sheet(sheet);
    alpha_round(r, box.x - 2, box.y + 4, box.w + 4, box.h + 8, card_radius + 4, shadow_colour(),
                int((preferences.dark ? 90 : 40) * e));
    round_rect(r, box.x - 1, box.y - 1, box.w + 2, box.h + 2, card_radius + 1, "line");
    round_rect(r, box.x, box.y, box.w, box.h, card_radius, "panel");
    if (t < .55) {
        return; // the words come once the card has grown
    }
    SDL_Rect clip = box;
    s.RenderSetClipRect(r, &clip);
    const Uint32 now = s.GetTicks();
    const bool live = sheet == cc.sheet;
    const bool pressing = live && cc.touch == cc::Ui::Touch::Press && pointer_down;
    if (sheet == cc::Sheet::Beam) {
        beam_draw_sheet(r, box, live);
        s.RenderSetClipRect(r, nullptr);
        return;
    }
    if (sheet == cc::Sheet::Nearby) {
        nearby_draw_sheet(r, box, live);
        s.RenderSetClipRect(r, nullptr);
        return;
    }
    if (sheet == cc::Sheet::About) {
        cc_draw_about(r, box);
        s.RenderSetClipRect(r, nullptr);
        return;
    }
    if (list) {
        const bool wifi = sheet == cc::Sheet::Wifi;
        const bool on = wifi ? cc_wifi_on() : cc_bt_on();
        const bool scanning = wifi ? cc_busy("device.scan") || cc_busy("device.wifi-on")
                                   : cc_busy("device.bt-scan") || cc_busy("device.bt-on");
        // The header: name, switch, refresh.
        if (wifi) {
            cc_symbol(r, SettingsIcon::Wifi, box.x + 30, box.y + 30, 24, theme.at("accent"));
        } else {
            music_glyph(r, MusicGlyph::Bluetooth, box.x + 30, box.y + 30, 24, theme.at("accent"));
        }
        label(r, wifi ? "Wi-Fi" : "Bluetooth", box.x + 54, box.y + 16, 22, "ink", 220);
        const bool locked = cc_wireless_locked();
        const int sx = box.x + box.w - 64 - 56;
        if (live && cc.keys && cc.sheet_focus == 0) {
            round_rect(r, sx - 6, box.y + 12, 56, 40, 20, "focus");
        }
        draw_toggle(r, sx, box.y + 18, wifi ? "cc-wifi" : "cc-bt", on, !locked);
        const int rx = box.x + box.w - 34, ry = box.y + 32;
        if (live && cc.keys && cc.sheet_focus == 1) {
            round_rect(r, rx - 22, ry - 22, 44, 44, 22, "accent");
        }
        raised_pill(r, rx - 18, ry - 18, 36, 36, 18, theme.at("panel"), pressing && cc.press == 1 ? 1 : 0);
        cc_symbol(r, SettingsIcon::Refresh, rx, ry, 18, on ? theme.at("accent") : theme.at("muted"));
        if (scanning && preferences.animations) {
            // A small orbiting dot while it looks.
            const double a = now * .008;
            fill_round(r, rx + int(std::cos(a) * 15) - 2, ry + int(std::sin(a) * 15) - 2, 5, 5, 2, theme.at("accent"));
            micro_until = std::max(micro_until, now + 40);
        }
        tint_rect(r, box.x + 16, box.y + cc_list_head - 4, box.w - 32, 1, theme.at("line"));
        // The rows.
        SDL_Rect rows_clip{box.x, box.y + cc_list_head, box.w, box.h - cc_list_head - 4};
        s.RenderSetClipRect(r, &rows_clip);
        const int count = live ? cc_list_count() : 0;
        if (count == 0) {
            const std::string empty =
                locked     ? "Not on this profile"
                : !on      ? (wifi ? "Turn Wi-Fi on to find networks." : "Turn Bluetooth on to find devices.")
                : scanning ? (wifi ? "Looking for networks…" : "Looking for devices…")
                           : (wifi ? "No networks found" : "No devices found");
            const std::string words = locale.text(empty);
            raw_label(r, words, box.x + box.w / 2 - std::min(box.w - 40, label_width(words, 18, false)) / 2,
                      box.y + cc_list_head + 70, 18, "muted", box.w - 40);
        }
        // The rows end short of the scrollbar, which shows when they do not fit.
        const auto bar = count ? cc_rail() : ScrollRail{};
        const int right = box.x + box.w - (bar.shown() ? 34 : 0);
        for (int i = 0; i < count; i++) {
            const int ry0 = box.y + cc_list_head + 4 + i * cc_row_h - cc.sheet_scroll;
            if (ry0 + cc_row_h < rows_clip.y || ry0 > rows_clip.y + rows_clip.h) {
                continue;
            }
            const bool focus = live && cc.keys && cc.sheet_focus == i + 2;
            const bool down = pressing && cc.press == i + 2;
            if (focus || down) {
                round_rect(r, box.x + 10, ry0, right - box.x - 20, cc_row_h - 6, control_radius,
                           focus ? "focus" : "slot");
            }
            const auto prefix = (wifi ? "network_" : "bt_") + std::to_string(i) + "_";
            const bool connected = device_status[prefix + "connected"] == "1";
            const bool joining =
                worker > 0 &&
                (wifi ? worker_action == "device.connect" && device_status[prefix + "id"] == network_id
                      : worker_action == "device.bt-pair" && device_status[prefix + "address"] == bluetooth_address);
            std::string value;
            if (joining) {
                value = locale.text(wifi ? "Connecting…" : "Working…");
            } else if (connected) {
                value = locale.text("Connected");
            } else if (wifi) {
                value = (device_status[prefix + "saved"] == "1" ? locale.text("Saved") + " · " : std::string()) +
                        device_status[prefix + "signal"] + "%";
            } else if (device_status[prefix + "paired"] == "1") {
                value = locale.text("Paired");
            }
            const int vw = label_width(value, 16, false);
            const int cy = ry0 + (cc_row_h - 6) / 2;
            if (connected) {
                check_mark(r, box.x + 30, cy, theme.at("accent"));
            }
            const std::string name = device_status[prefix + (wifi ? "ssid" : "name")];
            raw_label(r, name, box.x + 50, centred_label_y(name, 18, cy), 18, "ink", right - box.x - 50 - vw - 60);
            if (wifi && !device_status[prefix + "security"].empty() && !connected) {
                cc_symbol(r, SettingsIcon::Key, right - vw - 40, cy, 14, theme.at("muted"));
            }
            raw_label(r, value, right - 22 - vw, centred_label_y(value, 16, cy), 16, connected ? "accent" : "muted",
                      vw + 4);
        }
        if (bar.shown()) {
            draw_scrollbar(r, box.x + box.w - 40, box.y + cc_list_head + 4, bar.height, bar.thumb,
                           bar.offset(cc.sheet_scroll), cc.touch == cc::Ui::Touch::Rail, false, 30);
        }
    } else {
        const auto rows = cc_sheet_rows(sheet);
        const int current = sheet == cc::Sheet::PowerMode ? system_preferences.power - 1
                            : sheet == cc::Sheet::Sharing ? (device_status["sharing"] != "1"           ? 0
                                                             : device_status["sharing_mode"] == "open" ? 1
                                                                                                       : 2)
                                                          : -1;
        const bool sharing_busy = sheet == cc::Sheet::Sharing && cc_busy("device.sharing-");
        for (int i = 0; i < int(rows.size()); i++) {
            const int ry0 = box.y + 8 + i * cc_small_row, cy = ry0 + cc_small_row / 2;
            const bool focus = live && cc.keys && cc.sheet_focus == i, down = pressing && cc.press == i;
            const bool armed = sheet == cc::Sheet::PowerMenu && cc.arm.armed(i, now);
            if (focus || down || armed) {
                round_rect(r, box.x + 8, ry0 + 2, box.w - 16, cc_small_row - 4, control_radius,
                           armed   ? "accent"
                           : focus ? "focus"
                                   : "slot");
            }
            const Color ink = armed                    ? theme.at("on_accent")
                              : rows[size_t(i)].second ? theme.at("ink")
                                                       : theme.at("muted");
            if (sheet == cc::Sheet::PowerMenu) {
                const SettingsIcon icon = i == 0   ? SettingsIcon::Sleep
                                          : i == 1 ? SettingsIcon::Restart
                                                   : SettingsIcon::Shutdown;
                cc_symbol(r, icon, box.x + 30, cy, 18, armed ? theme.at("on_accent") : theme.at("accent"));
            } else if (i == current) {
                check_mark(r, box.x + 30, cy, theme.at("accent"));
            }
            const std::string words = locale.text(rows[size_t(i)].first);
            label_colour(r, rows[size_t(i)].first, box.x + 52, centred_label_y(words, 18, cy), 18, ink, box.w - 64);
            if (sharing_busy && i == cc.sheet_focus && preferences.animations) {
                const double a = now * .008;
                fill_round(r, box.x + box.w - 28 + int(std::cos(a) * 8) - 2, cy + int(std::sin(a) * 8) - 2, 5, 5, 2,
                           theme.at("accent"));
                micro_until = std::max(micro_until, now + 40);
            }
        }
        if (sheet == cc::Sheet::Sharing && device_status["sharing"] == "1") {
            // Where to find it, under the choices: the address, and the login when it has one.
            const int ty = box.y + 8 + int(rows.size()) * cc_small_row + 6;
            tint_rect(r, box.x + 16, ty - 4, box.w - 32, 1, theme.at("line"));
            raw_label(r, device_status["sharing_address"], box.x + 20, ty + 6, 16, "ink", box.w - 40);
            if (device_status["sharing_mode"] == "open") {
                label(r, "No password needed: connect as Guest.", box.x + 20, ty + 32, 14, "muted", box.w - 40);
            } else {
                auto login = fields(device_status["sharing_login"]);
                raw_label(r, login["username"] + "  ·  " + login["password"], box.x + 20, ty + 32, 16, "muted",
                          box.w - 40);
            }
        }
    }
    s.RenderSetClipRect(r, nullptr);
}

// The shade's rows above the footer, `top` being where the shade's own top is; a row still above `clip_y` is not
// drawn (early in a pull most of them are).
void App::cc_rows(SDL_Renderer* r, int top, const std::array<int, 7>& lags, bool pressing, bool focus_on, int clip_y,
                  int only) {
    // The rows' lowest pixel: wide tiles, the grid's two rows, the sliders, the music card.
    static constexpr std::array<int, 6> bottoms = {84, 158, 230, 290, 346, 434};
    auto shows = [&](int row) {
        return top + lags[size_t(row)] + bottoms[size_t(row)] + 8 > clip_y;
    };
    // only: one item, or every item but the music card (CcAllButMusic)
    auto wanted = [&](int item) {
        return only == -1 || only == item || (only == CcAllButMusic && item != cc::Music);
    };
    for (int i = 0; i < 3 && shows(0); i++) {
        if (wanted(i)) {
            cc_wide_tile(r, i, top + lags[0], pressing && cc.press == i, focus_on && cc.focus.item == i);
        }
    }
    for (int slot = 0; slot < int(cc::grid.size()); slot++) {
        const int item = cc::grid[size_t(slot)], row = 1 + slot / 6;
        if (shows(row) && wanted(item)) {
            cc_grid_tile(r, item, top + lags[size_t(row)], pressing && cc.press == item,
                         focus_on && cc.focus.item == item);
        }
    }
    if (shows(3) && wanted(cc::Brightness)) {
        cc_slider(r, cc::Brightness, top + lags[3], focus_on && cc.focus.item == cc::Brightness);
    }
    if (shows(4) && wanted(cc::Volume)) {
        cc_slider(r, cc::Volume, top + lags[4], focus_on && cc.focus.item == cc::Volume);
    }
    if (shows(5) && wanted(cc::Music)) {
        cc_music_card(r, top + lags[5], pressing && cc.press == cc::Music, cc.part,
                      focus_on && cc.focus.item == cc::Music);
    }
}

// While it moves with nothing pressed or open over it, the rows are one layer drawn as it sets off and slid as strips:
// drawing every card again each frame kept the RG DS Plus at the edge of its frame budget (2026-11-29).
bool App::cc_layered() const {
    using Touch = cc::Ui::Touch;
    return cc.shade.visible() && cc.shade.moving() && cc.sheet == cc::Sheet::None && cc.closing == cc::Sheet::None &&
           cc.touch != Touch::Press && cc.touch != Touch::Slider && !cc_layer_failed && preferences.animations;
}

// What the layer shows, as a string: two that match draw the same rows. The music card and the D-pad's ring are
// left out, as the layer leaves them out (cc_draw_bottom draws them over it).
std::string App::cc_layer_signature() {
    std::string k;
    auto add = [&](const std::string& value) {
        k += value;
        k += '\x1f';
    };
    for (const char* key : {"background", "panel", "accent", "on_accent", "ink", "muted", "slot", "line"}) {
        const Color c = theme.at(key);
        add(std::to_string(c.r << 16 | c.g << 8 | c.b));
    }
    add(preferences.language);
    add(std::to_string(int(preferences.pixel) * 4 + int(preferences.rich_icons) * 2 + int(cc_wireless_locked())));
    for (const char* key : {"wifi_supported", "bt_supported", "wifi", "bt", "wifi_connected", "connection",
                            "wifi_joining", "bt_count", "sharing", "usb", "usb_supported"}) {
        add(device_status[key]);
    }
    for (int i = 0, n = std::min(16, std::atoi(device_status["bt_count"].c_str())); i < n; i++) {
        add(device_status["bt_" + std::to_string(i) + "_connected"] +
            device_status["bt_" + std::to_string(i) + "_name"]);
    }
    bool busy = cc_busy("device.wifi-") || cc_busy("device.connect") || cc_busy("device.bt-");
    add(beam_tile_state() + char('0' + beam_lit()));
    busy = busy || beam.status.job == "asked" || beam.status.job == "moving"; // its corner dot pulses
    for (int tile = 0; tile < cc::tiles; tile++) {
        const auto look = cc_tile_look(tile);
        add(look.title + char('0' + look.lit) + char('0' + look.enabled));
        busy = busy || look.busy;
    }
    const Uint32 now = s.GetTicks();
    for (const auto& lit : cc.lit) {
        add(std::to_string(int(std::lround(lit.at_time(now, preferences.animations) * 100))));
    }
    add(std::to_string(hardware.brightness) + "," + std::to_string(system_preferences.brightness) + "," +
        std::to_string(hardware.volume) + "," + std::to_string(hardware.volume_percent));
    add(cc_music_loaded() ? "music" : "");
    if (busy) {
        add(std::to_string(now)); // a busy tile pulses: never the same twice
    }
    return k;
}

// Nothing on the lower screen moves and no one has touched it for a moment: the shade's canvases can be drawn
// without a frame anyone watches waiting for the GPU. Either the shade is away or it rests all the way down.
bool App::cc_resting(Uint32 now) const {
    if (!preferences.animations || pointer_down || view_motion.running || page_drag.active() ||
        now - last_activity < 500 || int32_t(now - micro_until) < 0) {
        return false;
    }
    if (!cc.shade.visible()) {
        return cc_available();
    }
    return cc_covers() && !cc.shade.moving() && cc.sheet == cc::Sheet::None && cc.closing == cc::Sheet::None &&
           cc.touch == cc::Ui::Touch::None && now - cc.sheet_closed_at >= 250;
}

// A frame is due to draw the shade's canvases ahead (the run loop asks only while nothing animates).
bool App::cc_rest_due(Uint32 now) {
    if (now - cc_rest_at < 500 || !cc_resting(now)) {
        return false;
    }
    return (!cc_layer_failed && cc_layer_mark != cc_layer_signature()) || (!cc_page_failed && !cc_page_current());
}

// The page and the rows are drawn into their canvases before the panel's own frame begins: a switch of render target
// in the middle of a frame makes the handheld's tiled GPU write the frame out and read it back. They are drawn
// ahead, while nothing moves (cc_resting): drawn as the shade set off, the GPU took the next ~40 ms over them and the
// shade jumped three frames on the RG DS Plus (RGDS_CC_TRACE, 2026-11-29). Drawn ahead, the moving frames only copy.
void App::cc_prepare(SDL_Renderer* r) {
    const Uint32 now = s.GetTicks();
    const bool rest = cc_rest_armed && cc_resting(now);
    cc_rest_armed = false;
    if (cc_layered()) {
        if (!cc_layer_ready) {
            cc_layer_ready = !cc_layer_mark.empty() && cc_layer_mark == cc_layer_signature();
            if (!cc_layer_ready) {
                cc_late_draws += (cc_layer_ready = cc_layer_render(r));
            }
        }
    } else {
        cc_layer_ready = false;
        if (rest && !cc_layer_failed && cc_layer_mark != cc_layer_signature()) {
            cc_layer_render(r);
            cc_rest_at = now;
        }
    }
    if (!cc.shade.visible() || cc_covers() || view_motion.running || page_drag.active()) {
        cc_page_ready = false;
        if (rest && !cc_page_failed && !cc_page_current()) {
            cc_page_render(r);
            cc_rest_at = now;
        }
    } else if (!cc_page_ready && !cc_page_failed) {
        cc_page_ready = cc_page_current();
        if (!cc_page_ready) {
            cc_late_draws += (cc_page_ready = cc_page_render(r));
        }
    }
}

// The rows as they stand, on the shade's own flat colour, into a canvas at the panel's pixels: without the D-pad's ring
// or the music card, which change while it is away (the song plays on) and are drawn over it.
bool App::cc_layer_render(SDL_Renderer* r) {
    cc_layer_mark.clear();
    const std::string mark = cc_layer_signature(); // what it draws, read before drawing it
    if (!cc_layer) {
        cc_layer = panel_canvas(r, true);
    }
    if (!cc_layer || s.SetRenderTarget(r, cc_layer) != 0) {
        s.ClearError();
        cc_layer_failed = true;
        return false;
    }
    int lh = 0;
    s.GetRendererOutputSize(r, &cc_layer_width, &lh); // the canvas's own size while it is the target
    s.RenderSetLogicalSize(r, 640, 480);
    s.RenderSetClipRect(r, nullptr);
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_NONE);
    const Color sheet = blend(theme.at("background"), theme.at("panel"), preferences.dark ? 30 : 45);
    s.SetRenderDrawColor(r, sheet.r, sheet.g, sheet.b, 255);
    s.RenderClear(r);
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    cc_rows(r, 0, {}, false, false, -1000, cc_music_loaded() ? CcAllButMusic : -1); // a song is drawn over it live
    s.RenderSetClipRect(r, nullptr);
    if (s.SetRenderTarget(r, nullptr) != 0) {
        throw std::runtime_error("Could not restore the shade's layer");
    }
    s.RenderSetLogicalSize(r, 640, o.preview ? 960 : 480);
    cc_layer_mark = mark;
    cc_layer_draws++;
    return true;
}

void App::cc_draw_bottom(SDL_Renderer* r, int y) {
    if (!cc.shade.visible()) {
        return;
    }
    const Uint32 now = s.GetTicks();
    const double p = cc.shade.position();
    const int top = y + cc_top();
    SDL_Rect panel{0, y, 640, 480};
    s.RenderSetClipRect(r, &panel);
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    // The page under it dims as it comes down.
    if (top + 480 < y + 480) {
        alpha_round(r, 0, std::max(y, top + 480 - 30), 640, y + 480 - std::max(y, top + 480 - 30), 0, shadow_colour(),
                    int((preferences.dark ? 190 : 150) * p));
    }
    // The shade itself, its lower corners rounded, with a soft shadow under its edge.
    if (p < .999) {
        alpha_round(r, 0, top + 470, 640, 22, 22, shadow_colour(), int((preferences.dark ? 110 : 50) * p));
    }
    const Color background = theme.at("background"),
                sheet = blend(background, theme.at("panel"), preferences.dark ? 30 : 45);
    fill_round(r, 0, top - 30, 640, 510, 26, sheet);
    // a glassy line along the bottom edge
    alpha_round(r, 40, top + 478, 560, 1, 0, Color{255, 255, 255}, preferences.dark ? 22 : 90);
    // The rows trail a little as it opens, so it unfolds from the top.
    std::array<int, 7> lags{};
    for (int row = 0; row < 7; row++) {
        lags[size_t(row)] = -int(std::lround((1 - p) * row * 4));
    }
    using Touch = cc::Ui::Touch;
    const bool sheet_up = cc.sheet != cc::Sheet::None;
    const bool pressing = cc.touch == Touch::Press && !sheet_up;
    const bool focus_on = cc.keys && !sheet_up;
    if (cc_layered() && cc_layer_ready) {
        s.RenderSetClipRect(r, &panel);
        // Strips cut between the rows, in the layer's own pixels, put down on whole panel pixels at the same
        // height: a copy, never a resample.
        static constexpr std::array<int, 7> cuts = {0, 91, 164, 238, 296, 354, 442};
        const int lw = cc_layer_width;
        int ow = 0, oh = 0, gw = 0, gh = 0;
        s.GetRendererOutputSize(r, &ow, &oh);
        s.RenderGetLogicalSize(r, &gw, &gh);
        const float k = float(lw) / 640, kd = gw > 0 ? float(ow) / gw : 1;
        s.SetTextureBlendMode(cc_layer, SDL_BLENDMODE_NONE);
        s.SetTextureColorMod(cc_layer, 255, 255, 255);
        s.SetTextureAlphaMod(cc_layer, 255);
        for (int row = 0; row < 6; row++) {
            const int from = int(std::lround(cuts[size_t(row)] * k)), to = int(std::lround(cuts[size_t(row) + 1] * k));
            const float origin = std::round((top + lags[size_t(row)]) * kd);
            if ((origin + to * kd / k) / kd <= y) {
                continue; // still above the panel
            }
            const SDL_Rect source{0, from, lw, to - from};
            const SDL_FRect to_rect{0, (origin + from * kd / k) / kd, 640, (to - from) / k};
            s.RenderCopyF(r, cc_layer, &source, &to_rect);
        }
        // Over it, what the layer leaves out: the song as it plays now, the item the D-pad is on with its ring.
        if (cc_music_loaded()) {
            cc_rows(r, top, lags, pressing, focus_on, y, cc::Music);
        }
        const int focused = cc.focus.item;
        if (focus_on && (focused != cc::Music || !cc_music_loaded())) {
            cc_rows(r, top, lags, pressing, focus_on, y, focused);
        }
    } else {
        cc_rows(r, top, lags, pressing, focus_on, y);
    }
    // The handle: what to take hold of to push it back up.
    fill_round(r, 296, top + lags[6] + 455, 48, 6, 3, theme.at("line"));
    // A sheet over it, growing out of what opened it; the shade under it dims.
    const cc::Sheet shown = cc.sheet != cc::Sheet::None ? cc.sheet : cc.closing;
    if (shown != cc::Sheet::None) {
        double t = 1;
        if (cc.sheet != cc::Sheet::None) {
            t = preferences.animations ? std::min(1.0, (now - cc.sheet_at) / 200.0) : 1;
        } else {
            t = preferences.animations ? 1 - std::min(1.0, (now - cc.sheet_closed_at) / 160.0) : 0;
            if (t <= 0) {
                cc.closing = cc::Sheet::None;
            }
        }
        if (t > 0) {
            s.RenderSetClipRect(r, &panel);
            alpha_round(r, 0, top, 640, 480, 0, shadow_colour(), int((preferences.dark ? 120 : 70) * cc_ease(t)));
            cc_draw_sheet(r, shown, top, t);
        }
    }
    s.RenderSetClipRect(r, nullptr);
    s.SetRenderDrawBlendMode(r, o.game_menu ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
}

// The upper screen while the shade is down: the page under a veil, and a glance at the time, the battery, the
// connections and the song.
void App::cc_draw_top(SDL_Renderer* r, int y) {
    if (!cc.shade.visible()) {
        return;
    }
    const double p = cc.shade.position(), q = cc_ease((p - .25) / .75);
    s.SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    alpha_round(r, 0, y, 640, 480, 0, theme.at("background"), cc_veil());
    if (q <= .02) {
        s.SetRenderDrawBlendMode(r, o.game_menu ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
        return;
    }
    const int drop = -int(std::lround((1 - q) * 28));
    const auto a = [&](int v) {
        return int(std::lround(v * q));
    };
    rounded.opacity = a(255);
    const bool marks = q > .6; // the symbols, which do not fade, wait until the cards are mostly there
    // The time and the day on the left, the battery on the right: what a glance up is for.
    const auto now_t = std::time(nullptr);
    const std::tm local = *std::localtime(&now_t);
    static const std::array<const char*, 7> weekdays = {"Sunday",   "Monday", "Tuesday", "Wednesday",
                                                        "Thursday", "Friday", "Saturday"};
    char date[32];
    std::strftime(date, sizeof(date), date_format_patterns.at(system_preferences.date_format), &local);
    const std::string clock = time_text(local), day = locale.text(weekdays[size_t(local.tm_wday)]) + "  " + date;
    raw_label(r, clock, 40, y + 30 + drop, 36, "ink", 300);
    raw_label(r, day, 40, y + 80 + drop, 16, "muted", 320);
    const Color accent = theme.at("accent"), line = theme.at("line");
    if (hardware.battery >= 0) {
        const std::string level = std::to_string(hardware.battery) + "%";
        raw_label(r, level, 600 - label_width(level, 28, false), y + 32 + drop, 28, "ink", 160);
        const int bw = 120, bx = 600 - bw, by = y + 74 + drop, lit = std::clamp(hardware.battery, 0, 100) * bw / 100;
        alpha_round(r, bx, by, bw, 6, 3, theme.at("slot"), a(255));
        if (lit > 4) {
            alpha_round(r, bx, by, lit, 6, 3,
                        hardware.battery <= 15 && !hardware.charging ? Color{239, 129, 75} : accent, a(255));
        }
        const std::string mode = locale.text(hardware.charging ? "Charging"
                                             : hardware.power  ? power_name(system_preferences.power)
                                                               : std::string());
        raw_label(r, mode, 600 - label_width(mode, 14, false), y + 88 + drop, 14, "muted", 200);
    }
    // One quiet panel of what the handheld is connected to and has room for, a hairline between the rows.
    const int px = 24, pw = 592, py = y + 126 + drop, rh = 46;
    alpha_round(r, px, py, pw, rh * 4, card_radius, theme.at("panel"), a(preferences.dark ? 200 : 230));
    auto row = [&](int i, auto&& symbol, const std::string& name, const std::string& value, bool data) {
        const int ry = py + i * rh;
        if (i) {
            alpha_round(r, px + 48, ry, pw - 64, 1, 0, line, a(preferences.dark ? 90 : 160));
        }
        if (marks) {
            symbol(px + 26, ry + rh / 2);
        }
        label(r, name, px + 48, centred_label_y(locale.text(name), 15, ry + rh / 2), 15, "muted", 120);
        const std::string shown = data ? value : locale.text(value);
        raw_label(r, shown, px + 172, centred_label_y(shown, 17, ry + rh / 2), 17, "ink", 250);
        return ry + rh / 2; // its middle, for what trails at the right
    };
    auto trailing = [&](const std::string& words, int cy, int right) {
        raw_label(r, words, right - label_width(words, 14, false), centred_label_y(words, 14, cy), 14, "muted", 170);
        return right - label_width(words, 14, false);
    };
    const int right = px + pw - 18;
    // Wi-Fi: the network, its address and how strong it is.
    const bool wifi_up = device_status["wifi_connected"] == "1";
    int cy = row(
        0, [&](int x, int yy) { cc_symbol(r, SettingsIcon::Wifi, x, yy, 18, accent); }, "Wi-Fi",
        wifi_up        ? device_status["connection"]
        : cc_wifi_on() ? "Not connected"
                       : "Off",
        wifi_up);
    if (wifi_up) {
        const int signal = std::clamp(std::atoi(device_status["wifi_signal"].c_str()), 0, 100);
        const int bars = signal >= 75 ? 4 : signal >= 50 ? 3 : signal >= 25 ? 2 : 1;
        for (int b = 0; b < 4; b++) {
            const int h = 4 + b * 3;
            alpha_round(r, right - 4 * 6 + b * 6, cy + 7 - h, 4, h, 1, b < bars ? accent : theme.at("slot"), a(255));
        }
        trailing(device_status["ip"], cy, right - 34);
    }
    // Bluetooth: what is connected and how it sounds.
    std::string bt_value = cc_bt_on() ? "On" : "Off", bt_codec;
    bool bt_data = false;
    const int bt_count = std::atoi(device_status["bt_count"].c_str());
    for (int i = 0; cc_bt_on() && i < bt_count; i++) {
        if (device_status["bt_" + std::to_string(i) + "_connected"] == "1") {
            bt_value = device_status["bt_" + std::to_string(i) + "_name"];
            bt_codec = device_status["bt_" + std::to_string(i) + "_codec"];
            bt_data = true;
            break;
        }
    }
    if (device_status["bt_supported"] == "0") {
        bt_value = "Unavailable", bt_data = false;
    }
    cy = row(
        1, [&](int x, int yy) { music_glyph(r, MusicGlyph::Bluetooth, x, yy, 18, accent); }, "Bluetooth", bt_value,
        bt_data);
    if (!bt_codec.empty()) {
        trailing(bt_codec, cy, right);
    }
    // Nearby: the friends around, by name when it is one, with their colours.
    const auto& here = nearby.status.here;
    const bool near_on = nearby_allowed() && look_nearby_on();
    const std::string near_value = !nearby_allowed()  ? "Not on this profile"
                                   : !near_on         ? "Off"
                                   : here.empty()     ? "No friends nearby"
                                   : here.size() == 1 ? nearby_name(here[0].key)
                                                      : locale.text(std::to_string(here.size()) + " friends here");
    cy = row(
        2, [&](int x, int yy) { cc_symbol(r, SettingsIcon::People, x, yy, 18, accent); }, "Nearby", near_value,
        near_on && !here.empty());
    for (size_t i = 0; near_on && i < here.size() && i < 6; i++) {
        fill_round(r, right - 12 - int(i) * 16, cy - 6, 12, 12, 6,
                   rgds::ds_colours[size_t(std::clamp(here[i].colour, 0, 15))].rgb);
    }
    // Storage: what is left on the card, and a bar of how full it is.
    const double free_gb = std::atof(device_status["free_gb"].c_str()),
                 total_gb = std::atof(device_status["total_gb"].c_str());
    char room[32];
    std::snprintf(room, sizeof(room), "%.1f GB free", free_gb);
    cy = row(
        3, [&](int x, int yy) { cc_symbol(r, SettingsIcon::Folder, x, yy, 18, accent); }, "Storage",
        total_gb > 0 ? locale.text(room) : "—", true);
    if (total_gb > 0) {
        const int bw = 110, used = int(std::lround(bw * std::clamp(1 - free_gb / total_gb, 0.0, 1.0)));
        alpha_round(r, right - bw, cy - 2, bw, 5, 2, theme.at("slot"), a(255));
        if (used > 3) {
            alpha_round(r, right - bw, cy - 2, used, 5, 2, accent, a(255));
        }
    }
    // The song as a slim strip, or one quiet line when nothing plays.
    const int my = py + rh * 4 + 12;
    if (cc_music_loaded()) {
        const int mh = 64;
        alpha_round(r, px, my, pw, mh, card_radius, theme.at("panel"), a(preferences.dark ? 200 : 230));
        const int track = music.current_track();
        const std::string art = track >= 0 ? music.library.tracks[size_t(track)].art : std::string();
        if (marks) {
            cc_cover(r, art, {px + 10, my + 8, 48, 48}, 88);
        }
        const std::string title = track >= 0 ? music.library.title(track) : MusicLibrary::stem(music.now.path);
        std::string artist = track >= 0 ? music.library.artist(track) : std::string();
        if (artist.empty()) {
            artist = locale.text("Unknown artist");
        }
        raw_label(r, title, px + 72, my + 10, 17, "ink", pw - 72 - 60);
        raw_label(r, artist, px + 72, my + 33, 14, "muted", pw - 72 - 60);
        if (marks) {
            music_glyph(r, music.playing() ? MusicGlyph::Pause : MusicGlyph::Play, right - 10, my + mh / 2 - 4, 18,
                        accent);
        }
        if (music.now.duration_ms > 0) {
            const int span = pw - 72 - 18,
                      lit = int(std::lround(
                          span * std::clamp(double(music.now.position_ms) / double(music.now.duration_ms), 0.0, 1.0)));
            alpha_round(r, px + 72, my + mh - 9, span, 2, 1, theme.at("slot"), a(255));
            if (lit > 2) {
                alpha_round(r, px + 72, my + mh - 9, lit, 2, 1, accent, a(255));
            }
        }
    } else {
        if (marks) {
            music_glyph(r, MusicGlyph::Note, px + 26, my + 18, 18, theme.at("muted"));
        }
        label(r, "Nothing playing", px + 48, centred_label_y(locale.text("Nothing playing"), 15, my + 18), 15, "muted",
              400);
    }
    // How to put it away; with the D-pad, the name of the control it is on and the way to its details.
    if (marks && cc.keys && cc.sheet == cc::Sheet::None) {
        const auto about = cc_about(cc.focus.item);
        if (!about.name.empty()) {
            const std::string name = locale.text(about.name);
            const int w = label_width(name, 18, false);
            raw_label(r, name, 320 - w / 2, y + 394 + drop / 2, 18, "ink", 560);
        }
        key_hints(r, 320, y + 438 + drop / 2, {{"SELECT", "Close"}, {"X", "Details"}, {"B", "Back"}}, 0, 16, 560);
    } else if (marks) {
        key_hints(r, 320, y + 438 + drop / 2, {{"SELECT", "Close"}, {"B", "Back"}}, 0, 16, 560);
    }
    rounded.opacity = 255;
    s.SetRenderDrawBlendMode(r, o.game_menu ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
}
