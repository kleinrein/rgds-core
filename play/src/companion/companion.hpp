// SPDX-License-Identifier: GPL-3.0-or-later
// The second screen. It decides when to look at the game's map (on a timer,
// as the player enters a new room, after a fade), and draws what it has:
// the live map edge to edge on the map's own colour, cross-faded as it
// changes, or a title card until there is something to show.
#pragma once
#include "companion/dock.hpp"
#include "companion/map_capture.hpp"
#include "companion/party.hpp"
#include "companion/profile.hpp"
#include "companion/view.hpp"
#include "ui/canvas.hpp"
#include "ui/colour.hpp"
#include "ui/look.hpp"
#include "ui/words.hpp"

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace play {

struct CompanionStatus {
    bool has_profile = false, has_map = false, showing_map = false, showing_hud = false, hud_split = false;
    uint32_t serial = 0;
    int requests = 0, failures = 0;
    std::string last_failure;
};

class Companion {
public:
    Companion(Core& live, const Profile* profile, std::string title, std::string system_name);
    ~Companion();
    Companion(const Companion&) = delete;
    Companion& operator=(const Companion&) = delete;
    // Just before every live frame (View::before_frame).
    void before_frame(Core& live);
    // After every live frame.
    void after_frame(Core& live);
    void render(Canvas& out, const Look& look, const Font& font, const Words& words) const;
    // A finger on the second screen: the dock first, then the view shown.
    // True when the second screen must be drawn again.
    bool touch(const Touch& t);

    // The second screen's own controls (dock.hpp).
    Dock& dock() { return dock_; }

    // The colours the top screen shows the game in (the menu's Screen colours),
    // so the game's own pictures here (a status-bar band, a map) match it.
    void set_colour(const Colour& colour) { colour_ = colour; }

    // Wall-clock milliseconds, for the dock's holds and fades.
    void set_time(uint64_t ms) { dock_.set_time(ms); }

    // The game picture as the top panel shows it: with the HUD split, the
    // profile's boxes (item box, place) are put back where the player looks;
    // a Game Boy HUD band is cut off unless `whole` (a screen filter is on
    // and the bridge shades only the full-size picture: one without
    // rgds_play_screen).
    Picture compose_game(const Picture& game, bool whole = false);
    CompanionStatus status() const;
    // The HUD's `on` probes as they read now, for the log when it changes.
    std::string hud_probes(Core& live) const;
    // Changes whenever render() would draw something different, so a frontend
    // redraws and uploads the second screen only then.
    uint64_t visual_key() const;

    // A capture is being made (tools wait on this to stay deterministic).
    bool busy() const { return (capture_ && capture_->busy()) || backdrop_working_; }

    // Tools: capture right now on this thread.
    bool capture_now(Core& live);

    // Whether the second screen is shown at all. Off, the game keeps its whole
    // picture: no HUD band is cut off and no HUD is split away from it.
    void set_shown(bool shown) { shown_ = shown; }

    // What a [screens] game gets for the pad in the player's hands: a finger on the machine's own buttons, and Start
    // and Select as Game A and B (L and R, where the simulators keep them).
    uint32_t machine_buttons(uint32_t pad);
    // A finger on the top panel (its 640x480 pixels), where [screens] pointer shows the game there.
    void touch_top(const Touch& t);

    // A finger is this game's mouse on the top panel too.
    bool top_is_touched() const { return profile_ && profile_->has_screens && profile_->screens.pointer; }

    // [screens] tall: the game over both panels, one screen twice as tall (a vertical arcade game).
    bool tall_screen() const { return profile_ && profile_->has_screens && profile_->screens.tall; }

    // The tall game's lower half, for the frontend to draw on the lower panel the way it draws the upper half
    // (same texture path, scale and filter, so the two meet as one screen). Empty while the second screen shows
    // anything else (the dock open, a note, the whole picture above): render() draws that panel then.
    Picture tall_lower() const;
    // Where the dock's button sits on the second screen (w x h): drawn over the lower half from render()'s canvas.
    Box tall_button(int w, int h) const;

    // A short click in the motor as one of the machine's buttons goes down, 0-1.
    float machine_click() const { return click_frames_ > 0 || view_click_ > 0 ? 0.45f : 0; }

    // The info screen: the title card every game has before its own second screen appears, and the corner button.
    void set_info(bool info) { info_ = info; }

    bool info() const { return info_; }

    bool shown() const { return shown_; }

    // The profile's first view ([view]), if it has one this build can draw
    // (its explored map is what the session keeps beside the save).
    View* view() const { return views_.empty() ? nullptr : views_.front().get(); }

    // The view on the screen now: the first whose `on` holds (not an alternative).
    View* shown_view() const;
    // [view.x] alternative = yes: a board shown instead of the map or the team
    // when the switch (top right) is tapped, or when there is nothing else.
    View* alternative_view() const;
    bool has_switch() const;
    // Where the switch's choice is kept (beside the game's save): the screen a game was left on comes back, so a
    // ZX or C64 game played from the keyboard stays on it. Reads the file now.
    void remember_switch_in(std::string path);
    // The "keyboard first" setting: the keyboard is the screen shown, unless the game was left on the other one
    // (`force`: the setting was just chosen, which overrides that and is remembered in its place).
    void set_keyboard_first(bool on, bool force);
    bool showing_alternative() const;

    // The game's scanned manual (reader/manual.hpp), one more screen behind the switch: never shown on its own,
    // only when the switch is turned to it. While it shows, a HUD split stays in the game picture.
    void set_manual(std::unique_ptr<View> manual) { manual_ = std::move(manual); }

    bool has_manual() const { return manual_ != nullptr; }

    // A view that reads every finger (the touch pad): the player opens the panel's touch device for it.
    bool wants_fingers() const {
        for (const auto& v : views_) {
            if (v->wants_fingers()) {
                return true;
            }
        }
        return false;
    }

    bool showing_manual() const;
    // Every finger on the second screen (a pinch on the manual); true when it must be drawn again.
    bool fingers(const std::vector<std::pair<int, int>>& down);
    // The lights to draw over the second screen now (the touch pad's finger: View::touch_marks), none while the dock
    // or another screen is up.
    void touch_marks(std::vector<TouchMark>& out) const;

    // The touch pad's mouse: the game's pixels to a pixel of the screen it is shown on (View::set_pointer_scale).
    void set_pointer_scale(double x, double y) {
        for (auto& v : views_) {
            v->set_pointer_scale(x, y);
        }
    }

private:
    void take(MapImage img);
    void update_hud(Core& live);
    bool render_hud(Canvas& out, const Look& look) const;

    // Game Boy HUD band ([hud] strip): cut from the picture, drawn under the rest.
    // [screens]: the panels show rectangles of one picture.
    bool screens_mode() const { return profile_ && profile_->has_screens; }

    void update_screens(Core& live);
    void render_screens(Canvas& out) const;
    std::vector<uint32_t> lower_;
    Rect lower_rect_;               // the part of the picture lower_ holds
    int lower_w_ = 0, lower_h_ = 0; // the picture's size
    // The panels' pixels, as last drawn (1024x768 on an RG DS Plus): where touches come in.
    mutable int panel_w_ = 640, panel_h_ = 480;
    bool picture_matches(int w, int h) const;
    bool menu_over_game_ = false;
    Core* finger_core_ = nullptr;
    uint64_t lower_hash_ = 0;
    uint32_t finger_ = 0; // the buttons a finger holds on the machine
    uint32_t held_ = 0;   // what the machine had last frame
    int click_frames_ = 0;
    int view_click_ = 0; // frames left of a view's own tick (View::take_click)

    bool strip_mode() const { return profile_ && profile_->has_hud && !profile_->hud.strip.empty(); }

    void update_strip(Core& live);
    void render_with_strip(Canvas& out, const Look& look, const Font& font) const;
    void render_strip_filled(Canvas& out, const Look& look) const;
    // What the second screen shows besides a HUD: the map, the team, a view, or the title card.
    void render_content(Canvas& out, const Look& look, const Font& font) const;
    uint64_t content_key() const;
    // What the companion itself shows, without the dock.
    void render_screen(Canvas& out, const Look& look, const Font& font) const;
    uint64_t screen_key() const;

    const Profile* profile_;
    bool shown_ = true, info_ = false;
    std::string title_, system_name_;
    std::unique_ptr<MapCapture> capture_;
    std::unique_ptr<Party> party_;
    bool party_shown_ = false;
    std::vector<std::unique_ptr<View>> views_;
    std::vector<bool> alternative_;
    mutable Colour colour_;
    mutable std::vector<uint32_t> tint_a_, tint_b_;
    const uint32_t* shown(const uint32_t* px, int w, int h, std::vector<uint32_t>& buffer) const;
    uint32_t shown_px(uint32_t v) const;
    bool alt_ = false;
    std::unique_ptr<View> manual_;
    bool manual_on_ = false;
    // The screens the switch steps through (0 the game's own, 1 the alternative, 2 the manual) and the next one.
    int screen_now() const;
    int screen_next() const;

    bool hud_allowed() const { return shown_ && !showing_manual(); }

    std::string alt_file_;
    bool alt_known_ = false;
    Box switch_box(int w) const;
    void save_switch() const;
    void render_layers(Canvas& out, const Look& look, const Font& font) const;
    uint64_t main_key() const;
    bool hud_covered() const;
    Dock dock_;
    // The companion under the dock while only the dock moves (its circle opening, its button fading).
    mutable Canvas screen_cache_;
    mutable uint64_t screen_cache_key_ = 0;
    uint64_t touch_serial_ = 0; // bumped by a touch that changed a view
    MapImage current_, previous_;
    bool has_current_ = false, has_previous_ = false;
    uint64_t frame_ = 0, due_ = 30, next_periodic_ = 0, shown_at_ = 0;
    uint64_t room_key_ = 0;
    bool in_fade_ = false, menu_ = false;
    int requests_ = 0;
    // HUD split
    const Core* live_ = nullptr;
    bool hud_on_ = false, hud_shown_ = false, moves_ = false;
    int hud_frames_ = 0, hud_w_ = 0, hud_h_ = 0;
    uint32_t hud_key_ = 0;
    unsigned hud_layers_ = 0;
    std::vector<uint32_t> hud_image_, composed_;
    std::vector<uint8_t> strip_sprites_; // the lower picture's sprite table (hud.extend_sprites), read each frame
    std::vector<std::array<double, 2>> strip_places_; // and the exact places of what it shows (hud.extend_places)
    HudPicture hud_picture_;                          // the HUD for views that lay it out themselves
    std::vector<Rect> drawn_;                         // per panel: where the HUD has drawn since it came on
    uint64_t strip_hash_ = 0;
    // The scenery behind the HUD, drawn by a shadow copy without the HUD and sprites.
    void make_backdrop(Core& live);
    // Built on its own thread (a state load and a frame, ~10 ms on the A55),
    // so the game's frame never waits for it.
    std::unique_ptr<Core> backdrop_shadow_;
    std::thread backdrop_thread_;
    mutable std::mutex backdrop_lock_;
    std::vector<uint32_t> backdrop_;
    int backdrop_w_ = 0, backdrop_h_ = 0;
    uint32_t backdrop_serial_ = 0;
    std::atomic<bool> backdrop_working_{false};
    uint64_t backdrop_due_ = 0;
    // The backdrop scaled and dimmed to the panel, made again only when it changes.
    mutable Canvas backdrop_panel_;
    mutable uint32_t backdrop_panel_serial_ = 0;
    static constexpr int crossfade_frames = 12;
};

} // namespace play
