#include "launcher/model.hpp"
#include "platform/tanuki_scale.hpp"
#include "platform/switch_game.hpp"
#include "platform/vice_city.hpp"
#include "launcher/games_card.hpp"
#include "../../play/src/ui/frame_styles.hpp" // the frames per system (shared with the player)
#include "../../play/src/ui/gb_palettes.hpp"  // the Game Boy palettes and corrections (shared with the player)
#include "launcher/photo_play_sources.hpp"    // the player's canvas and console frames, for photo mode
#include "launcher/photo_mode.hpp"
#include "launcher/rewind_play_sources.hpp" // the player's Rewind screen, for the game menu's
#include "platform/sdl_dynamic.hpp"
#include "platform/canvas_fill.hpp"
#include "platform/event_wait.hpp"
#include "platform/wayland_role.hpp"
#include "platform/ui_trace.hpp"
#include "platform/system_controls.hpp"
#include "platform/lid_sleep.hpp"
#include "platform/power_key.hpp"
#include "launcher/settings.hpp"
#include "launcher/world_arcade.hpp"
#include "launcher/i18n.hpp"
#include "launcher/collection_filter.hpp"
#include "launcher/keyboard.hpp"
#include "launcher/library_summary.hpp"
#include "launcher/passport.hpp"
#include "launcher/battery_health.hpp"
#include "launcher/stick_calibration.hpp"
#include "launcher/settings_visual.hpp"
#include "launcher/pixel_icons.hpp"
#include "launcher/font.hpp"
#include "launcher/panel_scale.hpp"
#include "launcher/pixel_text.hpp"
#include "launcher/line_break.hpp"
#include "launcher/kinetics.hpp"
#include "launcher/library_zoom.hpp"
#include "launcher/carousel.hpp"
#include "launcher/view_motion.hpp"
#include "launcher/menu_audio.hpp"
#include "launcher/accent.hpp"
#include "launcher/ds_profile.hpp"
#include "platform/alsa_mixer.hpp"
#include "platform/haptics.hpp"
#include "platform/crash_record.hpp"
#include "platform/net_probe.hpp"
#include "launcher/library_viewport.hpp"
#include "launcher/scroll_rail.hpp"
#include "launcher/media.hpp"
#include "launcher/game_options.hpp"
#include "launcher/pocket_native.hpp"
#include "launcher/shader_preview.hpp"
#include "launcher/library_cache.hpp"
#include "launcher/profile_pictures.hpp"
#include "launcher/profile_store.hpp"
#include "launcher/addon_reader.hpp"
#include "launcher/game_info.hpp"
#include "launcher/dual_screen.hpp"
#include "launcher/manual_mark.hpp"
#include "launcher/pictochat_app.hpp"
#include "launcher/voice_toy_ui.hpp"
#include "launcher/toast.hpp"
#include "launcher/control_center.hpp"
#include "launcher/cc_glyphs.hpp"
#include "launcher/beam.hpp"
#include "launcher/nearby.hpp"
#include "launcher/music_ui.hpp"
#include "platform/touch.hpp"
#include "platform/uinput_pointer.hpp"
#include "platform/scanout_mirror.hpp"
#include "platform/volume_keys.hpp"
#include "launcher/repeat.hpp"
#include "launcher/draw_count.hpp"
#include "launcher/render_target.hpp"
#include "platform/overlay_frame.hpp"
#include "platform/control_mapping.hpp"
#include "platform/mainline_controls.hpp"
#include <array>
#include <csignal>
#include <ctime>
#include <iostream>
#include <iomanip>
#include <optional>
#include <random>
#include <functional>
#include <sstream>
#include <set>
#include <unordered_map>
#include <chrono>
#include <cstdio>
#include <fcntl.h>
#include <sys/wait.h>
#include <sys/statvfs.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <poll.h>
#include <unistd.h>

using namespace rgds;
static volatile sig_atomic_t stopping = 0;

static void on_signal(int) {
    stopping = 1;
}

// Opt-in startup evidence. Buffer milestones and write once after presentation;
// logging must not add disk IO between SDL/window/font initialization stages.
struct LaunchProfile {
    struct Mark {
        const char* stage;
        uint64_t us;
        int panel;
    };

    std::array<Mark, 32> marks{};
    size_t count = 0;
    bool enabled = false, finished = false;
    uint64_t began = 0;

    static uint64_t clock() {
        timespec now{};
        clock_gettime(CLOCK_MONOTONIC, &now);
        return uint64_t(now.tv_sec) * 1000000 + now.tv_nsec / 1000;
    }

    void start() {
        const char* option = std::getenv("RGDS_LAUNCH_PROFILE");
        enabled = option && std::string(option) == "1";
        if (enabled) {
            began = clock();
        }
    }

    void mark(const char* stage, int panel = -1) {
        if (enabled && !finished && count < marks.size()) {
            marks[count++] = {stage, clock() - began, panel};
        }
    }

    void finish(bool menu) {
        if (!enabled || finished) {
            return;
        }
        mark("first-present");
        finished = true;
        std::ostringstream output;
        output << "{\"type\":\"rgds-launch-profile\",\"pid\":" << getpid()
               << ",\"game_menu\":" << (menu ? "true" : "false") << ",\"milestones\":[";
        for (size_t i = 0; i < count; i++) {
            if (i) {
                output << ',';
            }
            output << "{\"stage\":\"" << marks[i].stage << "\",\"elapsed_us\":" << marks[i].us
                   << ",\"panel\":" << marks[i].panel << '}';
        }
        output << "]}\n";
        std::cerr << output.str();
    }
};

static LaunchProfile launch_profile;

// Sleep until a child exits instead of waking the CPU every 10 ms while an
// emulator owns the screens. Signals still interrupt poll(2).
static void wait_child_exit(pid_t pid, int timeout_ms) {
#if defined(__linux__) && defined(SYS_pidfd_open)
    if (pid > 0) {
        int fd = int(syscall(SYS_pidfd_open, pid, 0));
        if (fd >= 0) {
            pollfd item{fd, POLLIN, 0};
            poll(&item, 1, timeout_ms);
            ::close(fd);
            return;
        }
    }
#endif
    (void)pid;
    (void)timeout_ms;
    usleep(10000);
}

// UI reads may materialize an empty optional field. Missing and empty fields
// render identically, so that must not turn an unchanged status file into a repaint.
static bool same_fields(const std::map<std::string, std::string>& a, const std::map<std::string, std::string>& b) {
    for (const auto& pair : a) {
        if (!pair.second.empty()) {
            auto found = b.find(pair.first);
            if (found == b.end() || found->second != pair.second) {
                return false;
            }
        }
    }
    for (const auto& pair : b) {
        if (!pair.second.empty()) {
            auto found = a.find(pair.first);
            if (found == a.end() || found->second != pair.second) {
                return false;
            }
        }
    }
    return true;
}

static bool same_hardware(const SystemStatus& a, const SystemStatus& b) {
    return a.brightness == b.brightness && a.power == b.power && a.sleep == b.sleep && a.lid == b.lid &&
           a.charging == b.charging && a.external_power == b.external_power &&
           a.brightness_percent == b.brightness_percent && a.battery == b.battery && a.volume == b.volume &&
           a.volume_percent == b.volume_percent && a.poweroff == b.poweroff;
}

struct Section {
    const char* title;
};

static const std::array<Section, 13> sections = {{{"Theme"},
                                                  {"Power"},
                                                  {"Library"},
                                                  {"Sound"},
                                                  {"Connectivity"},
                                                  {"System"},
                                                  {"Controls"},
                                                  {"Statistics"},
                                                  {"Power off"},
                                                  {"Updates"},
                                                  {"Display"},
                                                  {"Profiles"},
                                                  {"Files"}}};

struct Options {
    bool independent = false, mainline = false;
    bool rgds_os = false; // RG DS OS (RGDS_OS=1 from its session): no stock firmware beside us to boot into
    bool preview = false, probe = false, allow_launch = false, watch_assets = false, settings = false,
         game_menu = false, game_switcher = false, port_menu = false, home = false, library = false,
         boot_warning = false, boot_startup = false, usb_drive_screen = false, first_run = false, card_problem = false;
    int frames = 0, seconds = 0, boot_ready_fd = -1;
    bool until_idle = false;
    fs::path player; // the active profile's folder (launcher/profiles.hpp); data itself for the owner
    std::string top = "DSI-1", bottom = "DSI-2";
    fs::path theme, themes, screenshot, app, data, state, preferences, system_preferences, input_script, cache_report,
        touch_recording;
    std::string mode, font, section;
    std::vector<fs::path> roots;
    std::vector<std::pair<std::string, fs::path>> system_roots; // --system-dir gba=PATH: RG DS Play's games
    std::vector<fs::path> music_dirs;                           // --music-dir PATH: where the music player looks
    fs::path games_card; // --games-card FILE: the second card's state, /run/rgds/games-card.ini (games_card.hpp)
    fs::path game_rom;
    fs::path keyboard_frame, keyboard_response;
    int keyboard_max_units = 256, keyboard_validation = 0, keyboard_parent = 0;
    bool keyboard_masked = false, keyboard_must_answer = false; // no Cancel button in the game's own keyboard
    std::string keyboard_hint;
    std::string game_system; // from the runtime, which also looks inside a .zip and at the folder
    std::string game_core = "dsperate";
    fs::path executable;
};

struct Surface {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    Uint32 id = 0;
    SDL_Surface* bitmap = nullptr;
};

class App {
    Sdl s;
    MenuAudio sounds{s};
    // The vibration motor (platform/haptics.hpp): menu cues and the touch
    // detents below play on it alongside the sounds, also when muted.
    Haptics haptics;
    Uint32 edge_felt_at = 0;
    bool hold_felt = false, charge_seen = false, was_plugged = false;
    void configure_haptics();

    // A detent while a finger drags through a list, a carousel or a slider.
    void haptic_detent() {
        if (!bench_off("haptics")) {
            haptics.play(Haptic::Detent);
        }
    }

    Options o;
    Model model;
    bool session_initialized = false, library_ready = false, boot_displayed = false, boot_touch_candidate = false,
         boot_touch_wait_release = false, boot_hardware_ready = false, boot_work_begun = false;
    Uint32 boot_displayed_at = 0, boot_scene_at = 0;
    std::set<SDL_Keycode> boot_blocked_keys;
    std::set<std::pair<SDL_JoystickID, Uint8>> boot_blocked_buttons;
    pid_t library_child = -1;
    int library_pipe = -1;
    bool library_eof = false, library_scan_started = false;
    std::string games_signature_seen; // what the games folders looked like at the last scan (see watch_games)
    Uint32 games_checked_at = 0;
    bool auto_scrape_pending = false; // watch_games found new games: fetch their artwork once the index step ends
    bool worker_quiet = false;        // the running worker started by itself (auto artwork): its failure is not news
    fs::path games_keep_selected;     // the game to stay on after a scan that watch_games started
    std::string games_signature() const;
    void watch_games(Uint32 now);
    // The second card (games_card.hpp): the roots the session named, the card its folders were added from, and the
    // state file's text then. apply_games_card runs before every library scan.
    std::vector<fs::path> own_roots;
    std::vector<std::pair<std::string, fs::path>> own_system_roots;
    bool own_roots_kept = false, games_card_ejected = false; // ejected: its own message says so, not a toast
    std::optional<GamesCard> games_card;
    std::string games_card_seen;
    void apply_games_card();
    void rescan_quietly();

    bool games_card_changed() const {
        return !o.games_card.empty() && games_card_text(o.games_card) != games_card_seen;
    }

    double games_card_used_fraction() const;
    std::string library_bytes;
    std::vector<Game> all_games;
    // Show all systems: the DS games as scanned, the systems listed on the Systems
    // page (the DS first, then the others that have games) and whose games All shows.
    std::vector<Game> ds_games;
    std::vector<std::string> listed_systems = {"nds"};
    std::string shown_system = "nds";
    // The Systems step: Home > Games with Show all systems on. It is the library's
    // carousel (as Home's and the cartridges'), its tiles the systems with games.
    bool systems_menu = false;
    size_t systems_selected = 0;

    struct SystemStats {
        size_t games = 0;
        uint64_t sessions = 0, seconds = 0;
        bool played_ready = false; // sessions and seconds read, once the card is shown
        size_t played_next = 0;    // next all_games index to read; the read is spread over frames
    };

    std::vector<SystemStats> system_stats;
    const SystemStats& system_stats_for(size_t index);
    int play_fit = 0, play_second = 0;              // RG DS Play's view of the running game (play.ini)
    std::string play_scale = tanuki::default_scale; // a 3DS game's 3D resolution, or "auto"
    std::string play_frame = "off";

    // What a system's games share until a game says otherwise (userdata/system-defaults/<system>.ini): the same
    // choices as a game's play.ini, as indexes, plus the shader (-1: the system's own screen or the library's).
    struct SystemView {
        int fit = 0, second = 0, palette = 0, correction = 0, filter = -1;
        std::string frame = "off";
        int start = -1; // how its games start (start_screen.hpp): -1 as every system, 0 continue, 1 ask, 2 over
    };

    SystemView play_default;             // the running game's system
    std::string defaults_system = "gba"; // Library > System defaults: the system being edited
    bool shader_defaults = false;        // the shader picker is choosing that system's default
    mutable std::map<std::string, SystemView> system_views;
    int play_palette = 0, play_correction = 0; // Game Boy colours (play.ini): palette for GB, correction for GBC
    GameOptions game_preferences;
    std::vector<Shader> shaders;
    std::vector<int> shader_choices;
    bool shader_per_game = false;
    int shader_core = 0;
    Page shader_return = Page::LibraryOptions;
    int shader_preview_scene = 0;
    ShaderPreviewMode shader_preview_mode = ShaderPreviewMode::Split;
    float shader_preview_split = .5f;
    // The picker reuses the Home carousel and rail, with its own position.
    Carousel shader_carousel;
    bool shader_drag = false, shader_thumbs_pending = false;
    ControlMapping edited_controls;
    Page controls_return = Page::Settings;
    bool controls_per_game = false, controls_inherit = false, control_capture = false;
    int capture_logical = -1;
    Uint32 capture_started = 0, capture_clock = 0;
    std::string controls_notice;
    Uint32 pointer_at = 0, release_at = 0, launch_at = 0, feedback_frame_at = 0;
    int contact_x = 0, contact_y = 0;
    bool touch_tail = false, options_ready = false, launching = false, launch_preview = false;
    unsigned launching_core = 0;
    int launch_drawn_head = -1;
    enum class LaunchPhase {
        None,
        Waiting,
        Preparing,
        Exiting,
        Playing
    };
    LaunchPhase launch_phase = LaunchPhase::None;
    pid_t launch_child = -1;
    int launch_channel = -1, launch_result = 0;
    std::string launch_refusal; // why the player would not start the last game, as the cover line shows it
    bool launch_cancelled = false, launch_handoff = false;
    Uint32 launch_exit_at = 0, launch_cancel_at = 0;
    double launch_exit_opacity = 1;
    Carousel carousel;
    ViewMotion view_motion;
    int view_touch_dx = 0, view_touch_dy = 0;
    MotionHits motion_hits;
    // Touch kinetics (kinetics.hpp): lists coast after a flick and give at their ends, a focus change glides,
    // and the page follows an edge gesture before it flies away.
    ScrollMotion list_motion, picker_motion, filter_motion, browser_motion;
    PageDrag page_drag;
    SDL_Texture* gesture_canvas = nullptr;
    bool gesture_canvas_failed = false;

    // What the drawing adds to each list's clamped scroll: the rubber band, a bounce or a glide in progress.
    int list_shift() const { return int(std::lround(list_motion.stretch(list_scroll))); }

    int picker_shift() const { return int(std::lround(picker_motion.stretch(picker_scroll))); }

    int filter_shift() const { return int(std::lround(filter_motion.stretch(filter_scroll))); }

    int browser_shift() const { return int(std::lround(browser_motion.stretch(browser_list.scroll))); }

    bool kinetics_update(Uint32 now);
    // Library zoom (library_zoom.hpp): a finger on each screen pinches the library out to a wall of games.
    TouchDevice top_touch;
    CrossPinch cross_pinch;
    LibraryZoom zoom;
    ScrollMotion zoom_motion;
    std::array<int, LibraryZoom::deepest + 1> zoom_scroll{};
    size_t zoom_revealed = SIZE_MAX;
    bool zoom_owned = false, zoom_finger = false, zoom_dragged = false, zoom_rail = false;
    int zoom_grab = 0; // where the finger holds the wall's scrollbar
    int zoom_down_x = 0, zoom_down_y = 0, zoom_down_scroll = 0;
    void open_top_touch();
    bool zoom_allowed();
    size_t zoom_focus();
    void zoom_centre();
    void zoom_go(int level, Uint32 now);
    void zoom_pinch_step(bool changed, Uint32 now);
    void zoom_top_touch(int kind, int x, int y, Uint32 now);
    bool zoom_bottom_touch(int kind, int x, int y, Uint32 now);
    bool zoom_pointer(int kind, int x, int y);
    bool zoom_action(int code);
    bool zoom_update(Uint32 now);
    SDL_Rect zoom_rest_rect(size_t index);
    SDL_Rect zoom_wall_rect(int level, size_t index, int shift);
    void zoom_tile(SDL_Renderer* r, size_t index, SDL_Rect box, bool selected, bool cover, double level);
    bool zoom_render(SDL_Renderer* r, int y, bool prepass = false);
    int zoom_sprite_builds = 0; // counted for RGDS_FRAME_LOG
    void zoom_prepare();
    void zoom_sprites_warm(SDL_Renderer* r);
    // The Systems step as a grid (systems_grid.hpp).
    ScrollMotion systems_grid_motion;
    int systems_grid_scroll = 0, systems_grid_down_x = 0, systems_grid_down_y = 0, systems_grid_down_scroll = 0;
    size_t systems_grid_revealed = SIZE_MAX;
    bool systems_grid_finger = false, systems_grid_dragged = false, systems_grid_rail = false;
    int systems_grid_grab = 0;
    static constexpr int wall_rail_x = 612, wall_rail_w = 28;
    int systems_grid_from = 0, systems_grid_from_scroll = 0, systems_grid_pinch_base = 0;
    Uint32 systems_grid_changed_at = 0;
    bool systems_grid() const;
    bool systems_grid_morphing() const;
    static constexpr Uint32 systems_glide_ms = 280;
    ZoomWall systems_wall() const;
    ZoomWall systems_wall_at(int level) const;
    void systems_grid_set(int level);
    void systems_grid_pinch(Uint32 now);
    bool systems_grid_pointer(int kind, int x, int y);
    bool systems_grid_action(int code);
    bool systems_grid_update(Uint32 now);
    bool systems_grid_render(SDL_Renderer* r, int y, bool prepass = false);
    std::unordered_map<std::string, SDL_Texture*> systems_sprites; // systems_grid.hpp: one texture a tile at rest
    SDL_Texture* systems_sprite(SDL_Renderer* r, size_t index, int size, double icon_share, int& budget);
    void systems_sprites_clear();
    void systems_sprites_warm(SDL_Renderer* r);

    // Each wall tile drawn once to a texture of its own and copied from then on (library_zoom_screen.hpp).
    struct ZoomSprite {
        SDL_Texture* texture = nullptr;
        int pick = -2;      // the picture it shows (zoom_pick)
        bool final = false; // no better picture is still on its way
        Uint32 checked = 0;
        uint64_t used = 0;
    };

    std::unordered_map<std::string, ZoomSprite> zoom_sprites;
    uint64_t zoom_sprite_clock = 0;
    int zoom_pick(SDL_Renderer* r, size_t index, bool cover, bool& final);
    void zoom_paint(SDL_Renderer* r, size_t index, SDL_Rect box, bool selected, double level, int pick);
    SDL_Texture* zoom_sprite(SDL_Renderer* r, size_t index, int size, bool cover, int level, int& budget);
    void zoom_sprites_clear();
    bool zoom_restored = false;
    bool zoom_button_shown();
    void zoom_button(SDL_Renderer* r, int y, SDL_Rect bounds);
    void cartridge_icon(SDL_Renderer* r, const Game& game, int x, int y, int size);
    void page_drag_follow(int x, int y);
    void draw_dragged_page(SDL_Renderer* renderer, int y);
    // The upper screen travels with the lower one. Every upper frame is drawn to a canvas and copied to the panel,
    // so the frame before a transition is at hand without drawing anything twice (a texture belongs to one
    // renderer, and the panels may have one each).
    SDL_Texture *top_canvas = nullptr, *top_previous = nullptr;

    // A canvas for one panel's page. The upper panel's (`native`) is at the panel's own pixels: every upper frame is
    // drawn into one and copied to the panel (animated_top), so it must be as sharp as the panel; it is only redrawn
    // when the upper screen changes. The lower panel's, used during a view transition or a page drag, stay at the
    // layout's 640x480: 1024x768 ones cost the RG DS Plus's GPU 7-22 ms a frame (2026-11-25, RGDS_FRAME_LOG and a
    // scripted run), and a page in motion does not need them. Drawing the upper panel straight to the screen with a
    // capture on input instead was tried twice (2026-10-28, 2026-11-25) and misbehaved on the handheld both times.
    // RGDS_PANEL_CANVAS=1 (developers, for measuring) makes every canvas panel-sized.
    SDL_Texture* panel_canvas(SDL_Renderer* renderer, bool native = false, int* out_w = nullptr, int* out_h = nullptr) {
        int w = 0, h = 0;
        s.GetRendererOutputSize(renderer, &w, &h);
        static const bool all =
            std::getenv("RGDS_PANEL_CANVAS") && std::string(std::getenv("RGDS_PANEL_CANVAS")) == "1";
        const int width = (native || all) && panel_part("canvas") ? std::clamp(w, 640, 4096) : 640,
                  height = width * 480 / 640;
        if (out_w && out_h) {
            *out_w = width;
            *out_h = height;
        }
        return s.CreateTexture(renderer, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, width, height);
    }

    bool top_previous_ready = false, top_canvas_failed = false;
    uint64_t top_animation_frames = 0, kinetic_frames = 0, gesture_frames = 0, sheet_frames = 0;
    uint64_t top_fade_reversals = 0; // the upper crossfade stepped backwards within one transition: never
    Uint32 top_fade_at = 0;
    double top_fade_seen = 0;
    bool top_fading = false;
    // The Home tile the library was entered from, and whether through the Systems step: Back returns there, not to
    // the tile of whatever collection is showing now.
    size_t home_origin = SIZE_MAX;
    bool systems_origin = false;
    ViewTravel view_route = ViewTravel::Forward;
    bool motion_touch = false, drawing_elements = false;
    int element_origin_y = 0;
    Uint32 view_drawn_at = 0;
    uint64_t element_moves = 0, back_transitions = 0;

    // Animations page: four 72 px cards. Share choice geometry with touch input.
    int motion_pitch() const { return std::clamp(row_pitch(), 76, 84); }

    int motion_row(int index) const { return 100 + index * motion_pitch(); }

    static int motion_stride(int row) { return row == 2 ? 76 : 112; }

    static int motion_segment_x(int row, int index) { return (row == 2 ? 148 : 270) + index * motion_stride(row); }

    static int motion_width(int row) { return motion_stride(row) - (row == 2 ? 4 : 8); }

    bool view_transitions_enabled() const {
        return preferences.animations && preferences.view_animations && !probe && !launching &&
               !lite_home() && !lite_settings() &&
               settings.page != Page::BootWarning &&
               (!world_visible() || (!revealing && settings.page != Page::PinPad));
    }

    void motion_input(int code);
    void move_element(uint32_t id, int& x, int& y, int width, int height, bool focused, int clip_top = 0,
                      int clip_bottom = 480, int clip_left = 0, int clip_right = 640);
    SDL_Texture* tile_canvas = nullptr;
    SDL_Texture* breeze_canvas = nullptr;
    std::optional<std::pair<size_t, int>> breeze_subject;
    Uint32 breeze_started = 0;
    SDL_Texture* view_canvas = nullptr;
    int view_width = 640, view_height = 480;
    SDL_Texture *view_previous = nullptr, *view_presented = nullptr;
    bool view_snapshot_ready = false, view_previous_ready = false;
    // The running view motion came from an edge gesture whose card is the transition: the lower panel stays still.
    bool view_motion_from_gesture = false;
    bool world_destination_ready = false;

    bool world_slide() const {
        return world_visible() && preferences.view_style == ViewStyle::Spring && !embedded_menu && !o.game_menu &&
               !o.port_menu && !revealing && settings.page != Page::PinPad;
    }

    void world_bottom(SDL_Renderer* renderer, int y);
    ViewStyle last_view_style = ViewStyle::Spring;
    std::vector<std::pair<int, int>> view_levels;
    uint64_t push_animation_frames = 0;
    void clear_view_canvases();
    void start_view_motion(Uint32 now, ViewTravel route = ViewTravel::Forward);

    SDL_Renderer* bottom_renderer() { return surfaces.size() > 1 ? surfaces[1].renderer : surfaces[0].renderer; }

    uint64_t view_capture_frame = ~uint64_t(0);
    // The outgoing image for a Push transition, captured once per displayed
    // frame when an input arrives. Idle frames never render offscreen.
    void capture_view_for_input(const SDL_Event& e);
    bool view_canvas_failed = false, view_seen = false;
    std::tuple<int, bool, int, int, bool, std::string, int> last_view;
    uint64_t view_transitions = 0, view_animation_frames = 0;
    void sync_view_motion(Uint32 now);

    // PictoChat is a level of its own over the page it was opened from, so opening and closing it travels, and its
    // Lobby, Room and name entry are levels of that stack. So is the music player.
    // The music player's own pages are levels of the same stack: a library level, then the player, then the queue
    // or the equaliser, so going in travels forward and Back travels out, as between the launcher's pages.
    int music_view_depth() const {
        switch (mu.view) {
        case MusicUi::View::Browse:
            // Videos and Books: the folders opened; the sections themselves are side by side (sync_view_motion).
            if (mu.section != 0) {
                return int(std::min<size_t>(mu.shelves[mu.section == 2 ? 1 : 0].path.size(), 40));
            }
            return int(std::min<size_t>(std::max<size_t>(mu.levels.size(), 1) - 1, 40));
        case MusicUi::View::Player:
            return 50;
        case MusicUi::View::Queue:
            return 60;
        case MusicUi::View::Equaliser:
            return 61;
        }
        return 0;
    }

    int view_page() const {
        return int(settings.page) + (playing_world() ? 4000 : 0) + (chat_open ? 1000 + 100 * int(chat.view) : 0) +
               (music_open ? 2000 + music_view_depth() : 0) + (vt.open ? 3000 : 0);
    }

    struct SoundState {
        Page page;
        bool home, picker;
        int view, layout, focus, pick, row, col, volume, brightness;
        size_t game, text;
        unsigned toggles;
        bool favourite, launch;
        int bar; // Home's bottom-bar button under the D-pad, or -1
    };

    unsigned sound_toggles() const {
        return unsigned(preferences.dark) | (unsigned(preferences.pixel) << 1) |
               (unsigned(preferences.animations) << 2) | (unsigned(preferences.view_animations) << 3) |
               (unsigned(preferences.touch_indicator) << 4) | (unsigned(preferences.auto_load) << 5) |
               (unsigned(preferences.auto_save) << 6) | (unsigned(preferences.menu_sounds) << 7) |
               (unsigned(system_preferences.lid) << 8);
    }

    SoundState sound_state() const;
    unsigned sound_depth = 0;
    int sound_code = 2;
    SoundState sound_before{};
    std::optional<MenuCue> explicit_sound;
    std::string menu_sound_action, departure_action;
    Uint32 departure_at = 0;
    bool departure_dispatch = false, sleep_audio_parked = false;
    void configure_sounds();
    // Every new sink can reset the RK817 DAC, including the boot screen. The
    // menu sink stays paused until the saved level is back; a direct control
    // write avoids a helper process on each reopen. Status may not exist yet.
    void restore_dac_level();
    bool emit_sound(MenuCue cue, int direction = 0);
    void sound_intent(MenuCue cue);
    void finish_sound_action();

    struct SoundAction {
        App& app;

        SoundAction(App& value, int code) : app(value) {
            if (!app.sound_depth++) {
                app.sound_before = app.sound_state();
                app.sound_code = code;
                app.explicit_sound.reset();
            } else if (code == 3) {
                app.sound_code = 3;
            }
        }

        ~SoundAction() { app.finish_sound_action(); }
    };

    void menu_sounds_action(int code);
    void haptics_action(int code);
    TouchDevice touchscreen;
    VolumeKeys volume_keys;
    HoldRepeat hold;
    Theme theme;
    std::vector<World> worlds{World{}};
    static constexpr std::array<const char*, world_appearance.size()> appearance_symbols = {"globe", "grid", "motion",
                                                                                            "type", "palette"};

    int theme_rows() const {
        return world_index ? int(world_appearance.size()) - int(worlds[world_index].variations.empty()) : 11;
    }

    size_t world_index = 0;

    WorldArcade arcade;

    struct WorldPlay {
        bool open = false, playing = false, study = true, missed = false, won = false;
        int cursor = 0, progress = 0, length = 3, step = 0, tempo = 120;
        Uint32 next = 0, seed = 1;
        Uint32 last_tick = 0;
        int phase = 0, switches = 0;

        int needle() const { return 560 - std::abs(phase / 1000 - 480); }

        int band() const { return 46 - progress * 5; }

        int target() const { return 160 + 64 * sequence[progress % 6]; }

        std::array<int, 8> sequence{};
        std::array<unsigned, 4> notes{0x11, 0x44, 0xAA, 0x80};
    } toy;

    static constexpr SDL_Rect world_play_button{370, 420, 150, 48};

    bool playing_world() const {
        return toy.open && world_visible() && home_menu && settings.page == Page::Library && !o.game_menu &&
               !o.port_menu && !music_open && !chat_open && !vt.open && !launching && !picker_open;
    }

    pictochat::Box world_chat_room(int i) const;
    void world_controls(SDL_Renderer* r, SDL_Rect b, Color base, double press);
    using QuickLabels = std::pair<std::array<std::string, 16>, std::array<SettingsIcon, 16>>;
    QuickLabels quick_labels();
    std::vector<int> world_quick_items();
    SDL_Rect world_quick_box(int slot, int count) const;
    bool world_quick_move(int code);
    void world_quick_panel(SDL_Renderer* r, int y, bool lower);
    void toy_result(SDL_Renderer* r, int cy);
    void puzzle_panel(SDL_Renderer* r, int y, bool lower);
    void puzzle_key(int code);
    SDL_Rect puzzle_box(int slot) const;
    int puzzle_count() const;
    void puzzle_setup();
    void challenge_panel(SDL_Renderer* r, int y, bool lower);
    void challenge_key(int code);
    void toy_start();
    void toy_round();
    void toy_key(int code);
    void toy_touch(int x, int y);
    void toy_tick(Uint32 now);
    void toy_panel(SDL_Renderer* r, int y, bool lower);
    void world_fish(SDL_Renderer* r, int cx, int cy, int size, int tint, bool right);
    SDL_Rect toy_pad(int i) const;
    void toy_pearl(SDL_Renderer* r, int x, int y, int size, int n, bool focus);

    std::string motion_scope() const {
        const auto& w = world();
        return w.variation_id.empty() ? w.id : w.id + "." + w.variation_id;
    }

    std::string motion_choice() const {
        const auto saved = preferences.motions.find(motion_scope());
        if (saved != preferences.motions.end()) {
            return saved->second;
        }
        const auto legacy = preferences.signatures.find(world().id);
        return legacy == preferences.signatures.end() ? "default" : legacy->second;
    }

    int signature_index() const {
        const auto choice = motion_choice();
        if (choice != "default") {
            for (size_t i = 0; i < theme_motions.size(); ++i) {
                if (theme_motions[i].key() == choice) {
                    return int(i) + 1;
                }
            }
        }
        return 0;
    }

    const ThemeMotion& signature_at(int index) const {
        return index ? theme_motions.at(size_t(index - 1)) : theme_motion(world().id);
    }

    const ThemeMotion& active_signature() const { return signature_at(signature_index()); }

    bool signature_picker() const { return picker_open && picker_title == "Theme motion"; }

    SDL_Texture* preview_night = nullptr;
    ViewMotion signature_preview;
    int preview_choice = -1;
    Uint32 preview_frames = 0;
    void show_signatures();
    void replay_signature();
    void signature_scene(SDL_Renderer* r, int y, bool night);
    void signature_top(SDL_Renderer* r, int y);
    void draw_reveal(SDL_Renderer* r, SDL_Texture* front, int width, int height, SDL_Rect area,
                     const ViewMotion& motion, Uint32 now);

    bool gallery_sheet() const { return picker_title == "CORE Worlds"; }

    struct GalleryTab {
        std::string name;
        std::vector<int> items;
        int focus = 0, scroll = 0;
    };

    std::vector<GalleryTab> gallery_tabs;
    int gallery_tab = 0;
    void open_gallery_picker();
    void gallery_switch(int tab);

    int gallery_world(int slot) const { return gallery_tabs[gallery_tab].items.at(size_t(slot)); }

    int gallery_tab_start() const { return std::clamp(gallery_tab - 2, 0, std::max(0, int(gallery_tabs.size()) - 5)); }

    SDL_Rect gallery_tab_box(int tab) const;

    int gallery_offset() const { return picker_scroll + picker_shift(); }

    int gallery_first() const { return picker_columns() * (std::max(0, gallery_offset()) / picker_stride()); }

    int gallery_end() const {
        const int rows = (gallery_offset() + picker_height() + picker_stride() - 1) / picker_stride();
        return std::min(picker_columns() * rows, int(picker_options.size()));
    }

    SDL_Rect gallery_card(int index, int top) const;
    void gallery_bottom(SDL_Renderer* r, int y, int top);

    bool world_gallery() const {
        return picker_open && gallery_sheet() && !probe && !o.game_menu && size_t(picker_focus) < worlds.size();
    }

    void draw_top_panel(SDL_Renderer* r, int y);
    Uint32 world_frame = 0;

    const World& resolved_world(size_t index) const {
        const auto& pack = worlds[index];
        const auto saved = preferences.variations.find(pack.id);
        if (saved != preferences.variations.end()) {
            for (const auto& variant : pack.variations) {
                if (variant.variation_id == saved->second) {
                    return variant;
                }
            }
        }
        return pack;
    }

    const World& world() const { return resolved_world(world_index); }

    bool world_visible() const { return world_index && !probe; }

    bool world_stage() const;

    bool world_board() const {
        return world_visible() && !o.game_menu &&
               (settings.page == Page::Settings || settings.page == Page::Appearance);
    }

    bool world_tiles_vertical() const {
        const auto layout = world_screen().layout;
        return layout == ScreenLayout::Native ? world().bubbles
                                              : layout == ScreenLayout::Island || layout == ScreenLayout::Cove;
    }

    int board_columns() const {
        if (settings.page == Page::Appearance || paged_board()) {
            return 1;
        }
        using M = World::MenuView;
        switch (world().menu_view) {
        case M::Splash:
        case M::Postal:
            return 2;
        case M::Court:
        case M::Garage:
        case M::Contact:
            return 3;
        case M::Playhouse:
        case M::Bamboo:
        case M::Observatory:
        case M::Stereo:
        case M::Market:
            return 4;
        case M::Console:
        case M::Cabinet:
            return 2;
        case M::Mixer:
            return 6;
        case M::Binder:
            return 3;
        default:
            break;
        }
        if (world().finish == World::Finish::LCD || world().finish == World::Finish::Leather) {
            return 3;
        }
        return world_tiles_vertical() ? 4 : 2;
    }

    int board_slot() const;

    int board_count() const { return settings.page == Page::Settings ? int(section_order.size()) : theme_rows(); }

    void board_focus(int slot);
    bool board_move(int code);
    SDL_Rect board_box(int slot) const;
    void board_draw(SDL_Renderer* r, int y);
    std::pair<std::string, std::string> board_item(int slot);
    void board_top(SDL_Renderer* r, int y);
    void library_tile(SDL_Renderer* r, int index, int cx, int y, double distance, bool selected);
    void library_info(SDL_Renderer* r, int y, const fs::path& box, const std::string& developer);
    void detail_surface(SDL_Renderer* r, SDL_Rect box, bool focused, World::MenuView style);
    bool wall_styled() const;
    std::string wall_look_key() const;
    SDL_Rect wall_face(SDL_Renderer* r, SDL_Rect box, bool selected, bool cover, int& corner);
    void wall_rows(SDL_Renderer* r, int y, const ZoomWall& wall, int scroll, size_t count, int alpha);
    void world_game(SDL_Renderer* r, int y, const fs::path& box, const std::string& developer);
    void world_summary(SDL_Renderer* r, int y, SettingsIcon symbol, const std::string& heading,
                       const std::string& message);
    void world_layers(SDL_Renderer* r, int y, bool lower, bool launch, double opacity, bool unlock = false);
    static constexpr Uint32 reveal_ms = 720;
    bool revealing = false;
    Uint32 reveal_at = 0, reveal_age = 0;
    int reveal_frames = 0;
    void world_level(SDL_Renderer* r, int left, int cy, int width, int position, bool held, bool available);
    void reveal_after_pin();

    void end_reveal() {
        if (revealing) {
            revealing = false;
            top_seen.clear();
            dirty = true;
        }
    }

    void reveal_panel(SDL_Renderer* r, int y, bool lower);
    void world_motion(SDL_Renderer* r, int y, double t);
    void world_characters(SDL_Renderer* r, int y, int opacity);
    void world_background(SDL_Renderer* r, int y, int height, bool lower);
    void world_caption(SDL_Renderer* r, int y, const std::string& title);
    Theme light_theme = default_theme(), dark_theme = default_dark_theme();
    RoundedFont rounded;
    Media media;
    ShaderPreview shader_preview;
    LibraryCache library_cache;
    Uint32 library_poll = 0;
    uint64_t rendered_frames = 0, render_file_reads = 0, render_stamp_checks = 0;
    UiTrace ui_trace;
    CollectionFilter collection_filter, search_preview;
    std::vector<Game> search_matches;
    bool search_preview_waiting = false, search_preview_loading = false;
    Uint32 search_preview_at = 0;
    LibrarySummary library_summary;
    LibrarySummary::Result summary;
    bool summary_ready = false;
    bool collection_loading = false;
    std::string collection_selection;
    Preferences preferences;
    Locale locale;
    Settings settings;
    SystemControls system;
    SystemStatus hardware;
    OverlayFrame overlay;
    bool embedded_menu = false;
    bool port_lease = false; // RG DS OS: the port helper alone on the bottom panel's DRM lease, nothing behind it
    bool home_menu = true, scroll_drag = false, scroll_hover = false, list_touch = false, list_swipe = false,
         tap_pending = false;
    int gesture_scroll = 0, scroll_grab = 0;
    Uint32 scroll_cue_at = 0;
    bool picker_open = false, picker_detail = false, detail_drag = false, detail_rail = false;
    // The Storage sheet (storage_view.hpp) rides the detail rails: picker_detail is true while it is up.
    bool picker_storage = false;
    int storage_focus = 0;
    Uint32 storage_frame_at = 0, storage_opened_at = 0;
    bool storage_intro = false;
    std::array<double, 8> storage_shown{}, storage_drawn{};
    std::vector<std::string> detail_lines;
    int detail_scroll = 0;
    std::string picker_title;
    std::vector<std::string> picker_options;
    std::vector<int> gallery_shuffle;
    // Set after show_picker when the options are games: each row then shows its game's icon (Nearby's Play with).
    std::vector<Game> picker_games;
    std::vector<std::string> picker_notes; // a value or a remark at each row's right end, set after show_picker
    int picker_focus = 0, picker_selected = 0;
    int picker_scroll = 0, picker_grab = 0, picker_scroll_start = 0;
    bool picker_rail = false, picker_swipe = false;
    Uint32 picker_at = 0, picker_closed_at = 0;
    bool picker_was_open = false;

    // The sheet leaves with a short slide; input already belongs to the page.
    // Sheets follow the view Speed setting, like the page transitions.
    float sheet_in_ms() const { return float((world_visible() ? 210 : 280) * view_pace(preferences.view_speed)); }

    float sheet_out_ms() const { return float((world_visible() ? 175 : 240) * view_pace(preferences.view_speed)); }

    bool picker_closing() const {
        return preferences.animations && !picker_open && picker_closed_at &&
               float(s.GetTicks() - picker_closed_at) < sheet_out_ms();
    }

    // Closed since the last frame, or still sliding away.
    bool sheet_leaving() const {
        return (picker_was_open && !picker_open) || picker_closing() || (filter_was_open && !filter_sheet_open) ||
               filter_sheet_closing();
    }

    std::function<void(int)> picker_apply;

    struct ToggleMotion {
        bool value = false;
        float from = 0;
        Uint32 at = 0;
    };

    std::map<std::pair<int, std::string>, ToggleMotion> toggle_motion;
    Uint32 micro_until = 0;

    // A segmented control's lit pill glides to the new choice instead of
    // jumping (160 ms ease-out, as the switches), keyed by page and row like the switches.
    struct SegmentMotion {
        int value = -1;
        float from = 0;
        Uint32 at = 0;
    };

    std::map<std::pair<int, int>, SegmentMotion> segment_motion;

    float segment_position(int row, int value) {
        const auto now = s.GetTicks();
        auto& motion = segment_motion[{int(settings.page), row}];
        auto position = [&]() {
            float t = preferences.animations ? std::min(1.f, (now - motion.at) / 160.f) : 1.f;
            t = 1 - (1 - t) * (1 - t) * (1 - t);
            return motion.from + (float(motion.value) - motion.from) * t;
        };
        if (motion.value < 0) {
            motion = {value, float(value), now - 200};
        } else if (motion.value != value) {
            motion.from = position();
            motion.value = value;
            motion.at = now;
            micro_until = std::max(micro_until, now + 170);
        }
        return position();
    }
    enum class LibraryPress {
        None,
        Back,
        View,
        Options,
        Search,
        Clear,
        Zoom,
        LeftArrow,
        RightArrow,
        Horizontal,
        Vertical,
        Row
    };
    LibraryPress library_press = LibraryPress::None;
    std::array<RailPress, 3> rail_press; // Left, right, captured thumb.
    bool rail_feedback_active = false;
    int library_press_row = -1;
    Uint32 library_press_at = 0;
    size_t home_selected = 1;
    std::vector<Game> switch_games;
    int list_scroll = 0, list_focus = -1;
    Page list_page = Page::Library;
    static constexpr int list_top = 96, list_height = 316, list_stride = 82;
    // Files lists like a desktop file manager: short rows packed edge to edge (files_screen.hpp).
    static constexpr int files_row_height = 38;

    int file_height() const {
        return world_visible() && world_screen().layout != ScreenLayout::Native ? world_screen().pitch - 28
                                                                                : files_row_height;
    }

    int list_row_height() const { return settings.page == Page::Files ? file_height() : 66; }

    int row_pitch() const {
        if (settings.page == Page::Files) {
            return file_height();
        }
        return world_visible() ? world_screen().pitch : list_stride;
    }

    // Sound and brightness: the slider's vertical span (touch and drawing agree). On Sound it is the first
    // row of the shared list, so it scrolls with it.
    std::pair<int, int> slider_band() const {
        return settings.page == Page::Sound
                   ? std::make_pair(list_top - list_scroll - list_shift(), list_top - list_scroll - list_shift() + 66)
                   : std::make_pair(163, 285);
    }

    bool slider_hit(int x, int y) const {
        if (settings.page != Page::Display && settings.page != Page::Sound) {
            return false;
        }
        const auto band = slider_band();
        if (settings.page == Page::Sound && (y < list_top || y >= list_top + list_height)) {
            return false;
        }
        return x >= 44 && x <= 596 && y >= band.first && y <= band.second;
    }

    // Sound is a shared list: row 0 is the volume slider itself (Left and Right only act there); under it
    // Mute (1), Test microphone (2), Sounds & music (3) and Vibration (4).
    // The launcher adds Play with the lid closed (5) and Sound toy (6).
    static constexpr int sound_track_x = 60, sound_track_width = 504;

    int sound_row_count() const { return o.game_menu || probe ? 5 : 7; }

    // Settings > Sound's last row: whether Home has the Sound toy.
    int sound_toy_row() const { return 6; }

    int list_count() const {
        switch (settings.page) {
        case Page::Settings:
            return int(section_order.size());
        case Page::Sound:
            return sound_row_count();
        case Page::MenuSounds:
            return 5;
        case Page::Haptics:
            return 6;
        case Page::Cheats:
            return int(cheat_rows.size());
        case Page::GameSwitcher:
            return int(switch_games.size()) + (home_switcher ? 0 : 1); // in a game: Game menu
        case Page::Graphics:
            return 9;
        case Page::Power:
            return int(power_rows.size());
        case Page::LibraryOptions:
            return library_row_count();
        case Page::Appearance:
            return theme_rows();
        case Page::DisplayOptions:
            return 3;
        case Page::Scraper:
            return 7;
        case Page::Achievements:
            return 2;
        case Page::Album:
            return int(album.size());
        case Page::Journal:
            return journal_count();
        case Page::Files:
            return int(files_rows.size());
        // Device information: a fifth row, the second card's, while one is in
        case Page::DeviceInfo:
            return games_card ? 5 : 4;
        case Page::System:
            return o.rgds_os ? 8 : 9; // last rows: Touch to continue, Run setup again
        case Page::StickCalibration:
            return sticks.step != StickCalibration::Idle ? 2 : 4;
        case Page::GameOptions:
            return game_remove_row() + (game_removable() ? 1 : 0) + (game_visibility_row() >= 0 ? 1 : 0) +
                   (game_home_row() >= 0 ? 1 : 0);
        case Page::ProfileEdit:
            return int(profile_edit_rows().size());
        case Page::ProfileGames:
            return int(games_rows.size());
        case Page::ProfileGameRules:
            return int(profiles.profiles().size());
        case Page::GameArtwork:
            return 3;
        case Page::Maintenance:
            return 8;
        case Page::Network:
            return 10; // the last row opens Nearby
        case Page::SaveGallery:
            return gallery_has_auto() ? 10 : 9; // row 10 is the auto-save
        case Page::PortFiles:
            return beam_files ? 4 : 3;
        case Page::DSControls:
            return 6;
        case Page::PlayTogether:
            return play_together_rows();
        case Page::Nearby:
            return nearby_rows();
        case Page::EmulatorOptions:
            return 9;
        case Page::ShaderPicker:
            return int(shader_choices.size());
        case Page::Controls:
            return controls_count();
        case Page::Wifi:
            return std::max(
                0, std::atoi(device_status.count("network_count") ? device_status.at("network_count").c_str() : "0"));
        case Page::Bluetooth:
            return std::max(0, std::atoi(device_status.count("bt_count") ? device_status.at("bt_count").c_str() : "0"));
        case Page::Homebrew:
            // rows only for the shelf on screen: a list still on its way from the previous shelf shows nothing
            if (!device_status.count("hb_system") || device_status.at("hb_system") != homebrew_system) {
                return 0;
            }
            return std::max(0, std::atoi(device_status.count("hb_count") ? device_status.at("hb_count").c_str() : "0"));
        case Page::Timezone:
            return int(timezones.size());
        case Page::PlayGraphics:
            if (play_system() == "switch") {
                return 1; // Eden draws its own picture: only the size is a choice
            }
            return (play_colour_kind() ? 6 : 5) + (play_system() == "3ds" ? (checkpoints_shown() ? 3 : 1) : 0) +
                   vice_city_shown();
        case Page::SystemDefaults:
            return defaults_colour_kind() ? 6 : 5;
        case Page::StartingGames:
            return 2 + int(start_systems().size());
        case Page::GameAddons:
            return int(addon_rows.size());
        case Page::Store:
            return store_rows();
        default:
            return 0;
        }
    }

    // Settings > Library: "Scan for games" (row 10) and "Show all systems" (row 9) are shown first, the others in their
    // order below them. Rows 0 (Default emulator) and 6 (DraStic backend) are retired: DSCore is the only DS engine.
    // Settings > Library, as shown: Scan, Systems, then Games opens (12) while other systems are on, then the rest.
    // Since the 2026-11-11 regroup (docs/UI.md#settings) the rest run Browser layout, then the per-system rows (System
    // defaults, Default shader, Artwork sources), then saves (Auto-load, Auto-save, Back up all saves).
    int library_row(int shown) const {
        // RetroAchievements (13) comes last, in a group of its own. Album (14) and Files (15) were the two rows after
        // it until they became Home apps (2026-11-24); their ids stay unused.
        // Starting games (2) holds Auto-save (3) since 2026-11-29: its id stays unused. Rewind (16) since 2026-12-07.
        static constexpr int rest[] = {5, 11, 4, 1, 2, 16, 8, 13};
        if (shown == 0) {
            return 10;
        }
        if (shown == 1) {
            return 9;
        }
        if (preferences.show_systems) {
            return shown == 2 ? 12 : rest[std::clamp(shown - 3, 0, 7)];
        }
        return rest[std::clamp(shown - 2, 0, 7)];
    }

    int library_row_count() const { return preferences.show_systems ? 11 : 10; }

    // With Games opens all games: the one system the filter sheet narrowed the list to, or empty for every game.
    std::string browse_system;

    // The first collection's name: the system being browsed, or every game.
    std::string all_view_name() const {
        if (games_all_view()) {
            return browse_system.empty() ? "All games" : std::string(system_info(browse_system).name);
        }
        return preferences.show_systems ? std::string(system_info(shown_system).name) : "All games";
    }

    // Games straight to every game, sorted by title; the Systems step stays a tile away in the filter sheet.
    bool games_all_view() const { return preferences.show_systems && preferences.all_games; }

    int list_selected() const {
        return settings.page == Page::Settings ? section_row(settings.section) : settings.focus;
    }

    // Back: the row you left `target` from, kept within its current list.
    static constexpr SDL_Rect rail_left_bounds() { return {0, 409, RailGeometry::left, 71}; }

    static constexpr SDL_Rect rail_right_bounds() {
        return {RailGeometry::left + RailGeometry::width, 409, 640 - RailGeometry::left - RailGeometry::width, 71};
    }

    void back_to(Page target) {
        settings.page = target;
        int row = settings.recall(target);
        int count = list_count();
        settings.focus = count > 0 ? std::clamp(row, 0, count - 1) : row;
    }

    // Group captions (docs/UI.md#settings): the caption drawn above `row` on the current page, "" for a plain gap
    // between groups, nullptr when the row carries on the group above. Captions are not rows: focus never lands on
    // them, and row numbers (focus, remembered rows, tests) are the same as without them.
    const char* list_group(int row) const {
        switch (settings.page) {
        case Page::Settings: {
            const int id = section_order[size_t(std::clamp(row, 0, int(section_order.size()) - 1))];
            return id == 0 ? "Look & sound" : id == 2 ? "Games" : id == 4 ? "Device" : id == 8 ? "" : nullptr;
        }
        case Page::LibraryOptions: {
            const int id = library_row(row);
            return row == 0 ? "Games" : id == 11 ? "Per system" : id == 2 ? "Saves" : id == 13 ? "" : nullptr;
        }
        case Page::Power: {
            const int id = power_rows[size_t(std::clamp(row, 0, int(power_rows.size()) - 1))];
            return row == 0 ? "Battery" : id == 2 ? "Sleep" : id == 4 ? "" : nullptr;
        }
        case Page::System:
            return row == 0 ? "Language & region" : row == 5 ? "Device" : nullptr;
        case Page::Album:
            return album_group(row);
        case Page::Journal:
            return journal_group(row);
        case Page::Store:
            return store_group(row);
        default:
            return nullptr;
        }
    }

    static constexpr int group_caption = 30, group_gap = 14;

    bool grouped_rows() const {
        switch (settings.page) {
        case Page::Settings:
        case Page::LibraryOptions:
        case Page::Power:
        case Page::System:
        case Page::Album:
        case Page::Journal:
        case Page::Store:
            return true;
        default:
            return false;
        }
    }

    // A row's card top inside the list's content, captions included (index * list_stride on an ungrouped page).
    int row_top(int row) const {
        int top = row * row_pitch();
        if (!grouped_rows()) {
            return top;
        }
        for (int i = 0; i <= row; i++) {
            if (const char* group = list_group(i)) {
                top += *group ? group_caption : group_gap;
            }
        }
        return top;
    }

    // The row whose card holds content offset `local`, or -1 for a gap or a caption.
    int row_at(int local) const {
        if (local < 0) {
            return -1;
        }
        if (!grouped_rows()) {
            const int pitch = row_pitch();
            return local % pitch < list_row_height() && local / pitch < list_count() ? local / pitch : -1;
        }
        for (int i = 0, count = list_count(); i < count; i++) {
            const int top = row_top(i);
            if (local < top) {
                return -1;
            }
            if (local < top + list_row_height()) {
                return i;
            }
        }
        return -1;
    }

    // Walk captions once, stop at the lower clip and skip straight to the first visible flat row.
    template <typename Draw> void visible_rows(int count, Draw draw) const {
        const int pitch = row_pitch(), scroll = list_scroll + list_shift();
        const bool groups = grouped_rows();
        const int height = list_row_height(), margin = groups ? group_caption : 0;
        const int first = groups ? 0 : std::max(0, (scroll - height) / pitch);
        int top = first * pitch - scroll;
        for (int i = first; i < count && top <= list_height + margin; ++i, top += pitch) {
            const char* group = groups ? list_group(i) : nullptr;
            if (group) {
                top += *group ? group_caption : group_gap;
            }
            if (top + height >= -margin && top <= list_height + margin) {
                draw(i, top, group);
            }
        }
    }

    int list_content() const {
        const int count = list_count();
        return count > 0 ? row_top(count - 1) + list_row_height() : 0;
    }

    int list_max_scroll() const { return std::max(0, list_content() - list_height); }

    void sync_list() {
        if (settings.page != list_page) {
            list_page = settings.page;
            list_scroll = 0;
            list_focus = -1;
        }
        int focus = list_selected();
        if (focus != list_focus) {
            const int before = list_scroll;
            list_focus = focus;
            // A row that opens a group brings its caption into view with it.
            const char* group = list_group(focus);
            int bottom = row_top(focus) + list_row_height(),
                top = row_top(focus) - (group && *group ? group_caption : 0);
            if (top < list_scroll) {
                list_scroll = top;
            }
            if (bottom > list_scroll + list_height) {
                list_scroll = bottom - list_height;
            }
            list_scroll = std::clamp(list_scroll, 0, list_max_scroll());
            // Moved by a key: the rows glide there instead of jumping.
            if (list_scroll != before) {
                list_motion.glide(s.GetTicks(), before, list_scroll, preferences.animations);
            }
        }
        list_scroll = std::clamp(list_scroll, 0, list_max_scroll());
    }

    void scroll_to(int y) {
        int content = list_content();
        int thumb =
            content > 0 ? std::max(54, list_height * list_height / std::max(list_height, content)) : list_height;
        list_scroll = std::clamp(int(std::round((y - list_top - scroll_grab) * double(list_max_scroll()) /
                                                std::max(1, list_height - thumb))),
                                 0, list_max_scroll());
        dirty = true;
    }

    // Home tiles: Settings, Games, Favourites, Recents, then the console's PictoChat and, when Settings > Sound >
    // Music player is on, Music. The two optional tiles take the places after Recents in that order, so a profile
    // without PictoChat has Music in its place (music_tile). The DSi column adds the last played game.
    // The Album (2026-11-24, out of Settings > Library) follows Music, and the Store (store_screen.hpp) comes last, in
    // the place the Sound toy had until it moved onto the Apps shelf (2026-11-30). (Files left Library for the Settings root instead: Home stays for everyday things.) The last played game is past every positional tile; the state file keeps the old numbers (see
    // save_state).
    static constexpr size_t home_count = 10, pictochat_tile = 4, last_played_tile = 9;

    size_t album_tile() const { return 4 + (pictochat_hidden() ? 0 : 1) + (app_slot() ? 1 : 0); }

    size_t store_tile() const { return album_tile() + 1; }

    size_t home_shown() const { return store_tile() + (store_available() ? 1 : 0); }

    bool album_at(size_t tile) const { return tile == album_tile(); }

    bool store_at(size_t tile) const { return store_available() && tile == store_tile(); }

    // The tiles after Recents, in order: PictoChat, Music, Album, Store (those this profile has).
    std::vector<size_t> home_apps() const {
        std::vector<size_t> apps;
        if (!pictochat_hidden()) {
            apps.push_back(pictochat_tile);
        }
        if (app_slot()) {
            apps.push_back(music_tile());
        }
        apps.push_back(album_tile());
        if (store_available()) {
            apps.push_back(store_tile());
        }
        return apps;
    }

    // What Home shows, in order: the player's own tiles (home_tiles.hpp), or the theme's standard ones. Tiles after
    // home_count are the player's: a game, a system or a Settings page.
    static constexpr size_t home_pin_base = 100, home_page_size = 9;
    std::vector<size_t> home_list() const;
    std::vector<size_t> home_default() const;
    std::optional<size_t> home_tile_id(const HomePin& pin) const;
    std::string home_target(size_t tile) const;
    const HomePin* home_pin(size_t tile) const;
    std::optional<Game> home_game(size_t tile) const;
    std::string home_system(size_t tile) const;
    int home_section(size_t tile) const;
    std::string home_note(size_t tile);

    size_t home_tiles() const { return home_list().size(); }

    size_t home_position() const;
    // The column and most worlds have room for nine tiles; more of them make pages. Covers, LCD strips and the
    // carousel are one endless row instead.
    bool home_paged() const;
    std::vector<size_t> home_page() const;
    int home_page_count() const;
    bool home_turn(int direction, SDL_Rect from);
    void home_page_dots(SDL_Renderer* r, int y);
    void home_loop();
    void open_home_pin(size_t tile);
    // Editing: X or a held finger on a tile, or Theme > Home tiles.
    void home_edit_begin();
    void home_edit_done(const std::string& select = {});
    void home_add_game();
    void home_add_games(const std::string& system);
    void home_put(HomePin pin);
    void home_remove(const std::string& target);
    void home_renamed(const std::string& name);
    bool home_hold() const;
    int game_home_row() const;
    bool game_on_home() const;
    void toggle_game_on_home();
    void home_pin_top(SDL_Renderer* r, int y);

    // The editor (home_editor.hpp): a board to drag tiles on, a tray to add from, the theme's own Home above.
    struct HomeEditor {
        enum class Touch {
            None,
            Button,
            Tile,
            Board,
            Tab,
            Strip,
            Slide
        } touch = Touch::None;

        bool open = false, preview = false; // preview: the upper screen is drawing Home as it will be
        bool from_tray = false, by_key = false, armed = false, in_tray = false;
        std::optional<HomePin> held;
        std::string pressed, landed, source;
        int press_x = 0, press_y = 0, finger_x = 0, finger_y = 0, button = -1;
        double scroll = 0, scroll_to = 0, scroll_from = 0, slide = 0, slide_from = 0, slide_speed = 0;
        FingerSpeed finger;
        std::map<std::string, std::pair<double, double>> seats; // where each tile is drawn, on its way to its place
        int tab = 0, item = 0, puff_x = 0, puff_y = 0;
        std::vector<HomePin> items, before, saved;
        std::vector<std::vector<HomePin>> undo;
        Uint32 opened_at = 0, ticked_at = 0, drawn_at = 0, landed_at = 0, puff_at = 0;
        unsigned revision = 0;
    } he;

    bool home_editing() const;
    void home_editor_open();
    void home_editor_grab();
    void home_editor_close();
    void home_editor_changed();
    void home_editor_select(const std::string& target);
    void home_editor_remove(const std::string& target);
    void home_editor_button(int button);
    void home_editor_action(int code);
    void home_editor_press(int x, int y);
    void home_editor_drag(int x, int y);
    void home_editor_release(int x, int y);
    void home_editor_tick(Uint32 now);
    void home_editor_top(SDL_Renderer* r, int y);
    void home_editor_bottom(SDL_Renderer* r, int y);
    std::vector<HomePin> home_board_pins() const;
    double home_board_limit() const;
    double home_board_reveal(int slot) const;
    int home_board_slot(const std::string& target) const;
    void home_place(const HomePin& pin, int slot);
    void home_lift(const std::string& target);
    void home_lift_tray(int item);
    void home_hover();
    void home_drop(bool keep);
    void home_puff(int x, int y);
    void home_tray_open(int tab);
    std::string home_tray_source() const;
    void home_tray_refresh();
    int home_tray_lead() const;
    double home_tray_limit() const;
    void home_tray_tap(int place);
    std::string home_pin_title(const HomePin& pin);
    void home_pin_icon(SDL_Renderer* r, const HomePin& pin, int x, int y, int size);
    void home_card(SDL_Renderer* r, const HomePin& pin, SDL_Rect b, int icon, bool lifted, bool selected);
    mutable std::map<std::string, size_t> home_ids; // a target keeps its tile id for as long as the launcher runs
    mutable std::vector<std::string> home_targets;
    mutable std::optional<std::set<std::string>> home_present; // which pinned games the player's library holds
    unsigned library_revision = 0;                             // what this profile sees of the library changed
    bool home_browsing = false, home_swipe = false;
    int home_page_shift = 0;
    Uint32 home_page_at = 0;

    // A Kid profile without PictoChat has no tile for it; the carousel ends at Recents, the column widens Recents.
    bool pictochat_hidden() const;

    size_t music_tile() const { return pictochat_hidden() ? 4 : 5; }

    bool pictochat_at(size_t tile) const { return tile == pictochat_tile && !pictochat_hidden(); }

    bool music_at(size_t tile) const { return music_available() && !media_available() && tile == music_tile(); }

    // RG DS Media (media_launch.hpp) takes Music's place when it is installed: one tile, with Videos, Books and Music
    // inside (its Music tab comes back here to the music player).
    bool media_available() const;

    bool media_at(size_t tile) const { return media_available() && tile == music_tile(); }

    bool app_slot() const { return music_available() || media_available(); }

    size_t home_fit(size_t index) const {
        const auto list = home_list();
        if (std::find(list.begin(), list.end(), index) != list.end()) {
            return index;
        }
        if (!preferences.home_tiles.empty()) {
            return std::find(list.begin(), list.end(), 1) != list.end() ? 1 : list.front();
        }
        return preferences.home_layout == 1 ? 3 : list.back();
    }

    size_t navigation_count() const {
        return home_menu ? home_tiles() : systems_menu ? listed_systems.size() : model.games.size();
    }

    // The library's layout; the Systems step is the carousel, or its own grid (systems_grid.hpp) drawn over it.
    int browse_layout() const { return systems_menu ? 0 : preferences.layout; }

    void home_layout_changed() {
        home_selected = home_fit(home_selected);
        carousel.reset(navigation_selected());
        cancel_navigation();
    }

    size_t navigation_selected() const {
        return home_menu ? home_position() : systems_menu ? systems_selected : model.selected;
    }

    void select_navigation(size_t index, bool animate = true) {
        if (systems_menu) {
            systems_selected = std::min<size_t>(index, listed_systems.size() - 1);
            selected_at = s.GetTicks();
            if (animate && preferences.animations) {
                carousel.select(systems_selected, selected_at);
            } else {
                carousel.reset(systems_selected);
            }
            dirty = true;
            return;
        }
        if (!home_menu) {
            select_game(index, animate);
            return;
        }
        const auto list = home_list();
        select_tile(list[std::min(index, list.size() - 1)], animate);
    }

    void select_tile(size_t tile, bool animate = true) {
        home_selected = home_fit(tile);
        home_bar_focus = -1;
        selected_at = s.GetTicks();
        home_loop();
        if (animate && preferences.animations) {
            carousel.select(home_position(), selected_at);
        } else {
            carousel.reset(home_position());
        }
        dirty = true;
    }

    // Pages where a held Left/Right (keys, d-pad, stick, L/R) repeats: the
    // Home rail, sliders and the shader carousel.
    bool horizontal_hold_page() const {
        return settings.page == Page::Library || settings.page == Page::Display || settings.page == Page::Sound ||
               settings.page == Page::ShaderPicker || settings.page == Page::Timezone ||
               settings.page == Page::Photo; // held Left/Right keeps the drawing cursor or the strip moving
    }

    void cancel_navigation() {
        dirty = true;
        touch_tail = false;
        options_ready = false;
        pointer_down = false;
        pointer_source = PointerSource::None;
        carousel.dragging = false;
        browser_list.moving = false;
        scroll_drag = false;
        picker_rail = picker_swipe = false;
        detail_drag = detail_rail = info_rail = false;
        list_touch = list_swipe = tap_pending = false;
        browser_list_touch = browser_rail = false;
        shader_drag = false;
        shader_carousel.dragging = false;
        rail_press = {};
        hold.clear();
    }

    void load_library(std::vector<Game> games);
    void stop_library_scan();
    void begin_library_scan();
    void poll_library_scan();
    void begin_boot_work();
    void start_boot_session();
    void continue_boot();
    void snapshot_boot_input();
    std::set<SDL_JoystickID> menu_held_hats;
    // A fresh pause menu would read the game's held controls as new presses:
    // SDL posts every joystick button already down on its first update, and a
    // stylus resting on the panel decodes as a new contact. A held A (accelerate),
    // B, Start, Select or Menu, or a stylus over Resume, would close the menu at
    // once, so each control held at open is ignored until it is released.
    void snapshot_menu_input();
    // The column's top tile: straight back into the last game.
    void open_last_played();
    void open_category();
    // ---- Show all systems (Settings > Library): other systems' games are played by
    // RG DS Play. Games opens the Systems page; Favourites and Recents span every system.
    bool other_system_selected() const;
    void refresh_other_systems();
    std::vector<Game> view_source(int view) const;
    size_t system_games(const std::string& id) const;
    void open_systems();
    void choose_system(size_t index);
    // A system's tile: a cartridge and its badge, drawn in the space a game's icon takes.
    void system_icon(SDL_Renderer* r, size_t index, int x, int y, int size);
    void system_icon(SDL_Renderer* r, const std::string& system, int x, int y, int size);

    // RG DS Play's view of the running game, as the runtime stores it beside game.ini.
    fs::path play_view_path() { return player_item_folder(0) / "play.ini"; }

    void load_play_view();
    // What RG DS Play can draw around the game, by their play.ini names: its own styles for the game's system
    // (play/src/ui/frame_styles.hpp), then the owner's picture frames, userdata/frames/<system>/<name>.png.
    std::string play_system() const;
    fs::path play_frames_folder();
    std::vector<std::string> play_frame_choices(std::string system = {}) const;

    fs::path system_defaults_path(const std::string& system) const {
        return o.player / "system-defaults" / (system + ".ini");
    }

    SystemView system_view(const std::string& system) const;
    void save_system_view(const std::string& system, const SystemView& view);
    int default_shader(
        const std::string& system) const; // what Default draws: the system's choice, its screen, or the library's

    int shader_current() const {
        return shader_defaults   ? system_view(defaults_system).filter
               : shader_per_game ? game_preferences.filter
                                 : preferences.filter;
    }

    std::vector<std::string> default_systems() const;

    int defaults_colour_kind() const { return defaults_system == "gb" ? 1 : defaults_system == "gbc" ? 2 : 0; }

    void system_defaults_action(int code);
    void open_system_defaults();
    void open_system_default_shader();
    int
    play_graphics_row(int shown) const; // the row a shown line stands for (the colours row is only for Game Boy games)
    void save_play_default();
    std::string play_frame_label(const std::string& frame) const;
    void apply_play_view(int fit, int second, const std::string& frame);
    void apply_play_scale(const std::string& scale);
    std::string play_scale_used() const;
    std::string play_scale_label() const;
    const char* play_fit_name(int fit) const;
    const char* play_second_name(int second, const std::string& system = {}) const;
    void play_graphics_action();
    void ctr_options(bool display, int focus = 0);
    // Vice City (PS2): how far away it draws detailed models, for the next start of the game.
    bool vice_city_shown() const;
    std::string vice_city_distance();
    void choose_vice_city_distance();
    std::string switch_size();
    void choose_switch_size();
    int play_colour_kind() const; // the colour row of the Graphics page: 0 none, 1 palette (GB), 2 correction (GBC)
    void apply_play_colour(int palette, int correction);
    void return_home();
    // PortMaster ports (port_menu.hpp): the helper's companion view and its switch to the menu.
    bool port_idle = true;
    std::string port_state_token, port_volume_token;
    std::map<std::string, std::string> port_status;
    int port_volume = 0;
    Uint32 port_poll_at = 0, port_volume_at = 0;

    bool port_game() const { return o.game_core == core_ids[portmaster_core]; }

    void port_poll(Uint32 now);
    void port_go_idle();
    void port_companion(SDL_Renderer* r, int y);
    // A port's second screen is the info screen RG DS Play shows (play/src/companion/dock.hpp):
    // the game switcher on a tap, Return home held, brightness, screen off.
    enum class PortItem {
        None,
        GameMenu,
        Switcher,
        Home,
        Bright,
        Touch,
        Off
    };
    PortItem port_held = PortItem::None;
    Uint32 port_held_at = 0, port_touched_at = 0, port_began = 0, port_note_at = 0, port_bright_at = 0;
    bool port_fired = false, port_dragging = false, port_off = false;
    int port_bright = -1; // the second screen's brightness, shared with RG DS Play (-1 until read)
    std::string port_note;

    bool port_info_shown() const {
        return o.port_menu && port_idle && !port_manager() &&
               (!port_status.count("message") || port_status.at("message").empty());
    }

    static SDL_Rect port_box(PortItem item);
    int port_shown_brightness(Uint32 now) const;
    void port_info(SDL_Renderer* r, int y);
    void port_touch(const TouchPoint& point, Uint32 now);
    void port_info_tick(Uint32 now);
    void port_trigger(const char* name);
    // Touch screen mode: the bottom panel is an absolute mouse on the top one (platform/uinput_pointer.hpp).
    // A touch that stays put is a right click after a moment; one that moves drags with the left button.
    UinputPointer port_pointer;
    // The top panel's picture under the pad, read from the display controller a few times a second.
    ScanoutMirror port_mirror;
    SDL_Texture* port_mirror_texture = nullptr;
    SDL_Renderer* port_mirror_renderer = nullptr;
    int port_mirror_w = 0, port_mirror_h = 0;
    bool port_mirror_shown = false;
    Uint32 port_mirror_at = 0, port_touch_since = 0;
    bool port_touch_mode = false, port_exit_held = false;
    int port_touch_phase = 0; // 0 nothing, 1 down and waiting, 2 dragging, 3 right click sent
    int port_touch_x = 0, port_touch_y = 0, port_touch_x0 = 0, port_touch_y0 = 0;
    Uint32 port_touch_down_at = 0, port_exit_at = 0;
    // A click is held for a few frames: a game that reads the button once a frame misses a 0 ms click.
    Uint32 port_release_at = 0;
    int port_release_button = 0;
    void port_click(int button, Uint32 now);
    void port_release_click();

    static SDL_Rect port_exit_box() { return {488, 424, 140, 46}; }

    void port_set_touch_mode(bool on, bool remember = true);
    void port_touch_pointer(const TouchPoint& point, Uint32 now);
    void port_touch_tick(Uint32 now);
    void port_touch_pad(SDL_Renderer* r, int y);
    uint64_t port_info_key = 0;
    // PortMaster itself (runtime/portmaster_files/entry/PortMaster.sh) is the tool ports come from: pinned
    // first in Ports, no game count or stats, and a two-choice sheet instead of the game menu.
    std::optional<Game> port_entry;

    static bool is_port_entry(const fs::path& path) {
        return path.filename() == "PortMaster.sh" && path.parent_path().filename() == "entry";
    }

    // The Sound toy (voice_toy_screen.hpp) is built in, not an app: pinned first on the Apps shelf, opened in place.
    std::optional<Game> toy_entry;

    static bool is_toy_entry(const fs::path& path) {
        return path.filename() == "sound-toy" && path.parent_path().filename() == "builtin";
    }

    // Android itself (runtime/android_files/entry/Android.apk): gets it, then opens its home screen. Pinned first.
    std::optional<Game> android_entry;

    static bool is_android_entry(const fs::path& path) {
        return path.filename() == "Android.apk" && path.parent_path().filename() == "entry";
    }

    // The one pinned entry of a shelf, if it has one: PortMaster in Ports, the Sound toy in Apps, Android in Android.
    const std::optional<Game>& pinned_entry(const std::string& shelf) const {
        static const std::optional<Game> none;
        return shelf == "ports" ? port_entry : shelf == "apps" ? toy_entry : shelf == "android" ? android_entry : none;
    }

    bool port_manager() const { return port_game() && is_port_entry(o.game_rom); }

    bool port_entry_shown() const { return !model.games.empty() && is_tool_entry(model.games[0].path); }

    // The games a library view lists: PortMaster's pinned entry is not one of them.
    size_t listed_games() const { return model.games.size() - (port_entry_shown() ? 1 : 0); }

    void port_manager_menu(SDL_Renderer* r, int y);
    // Add game files (port_files_screen.hpp): runtime/port_files.py serves a web page while the page is open.
    bool beam_files = false, beam_hotspot = false, beam_join = false;
    pid_t beam_restoring = -1;
    void beam_hotspot_switch();
    bool beam_show_code = false;
    Uint32 beam_arrival_at = 0;
    void beam_transfer_top(SDL_Renderer* r, int y);
    void beam_transfer_bottom(SDL_Renderer* r, int y);
    SDL_Rect beam_transfer_button(int index) const;
    void beam_transfer_action(int code);
    std::string beam_files_ip;
    void beam_files_open();
    Game port_files_game;
    std::map<std::string, std::string> port_files_details, port_files_status;
    std::vector<std::string> port_files_qr;
    std::string port_files_token;
    pid_t port_files_child = -1;
    Uint32 port_files_poll_at = 0;
    bool port_needs_files(const Game& game);
    void port_files_open(const Game& game, bool browser = false);
    void port_files_start();
    void port_files_close();
    void port_files_poll(Uint32 now);
    int port_files_added();
    void port_files_top(SDL_Renderer* r, int y);
    void port_files_row(SDL_Renderer* r, int y, int i);
    void port_files_action(int code);
    void port_manager_action(int code);
    void port_manager_touch(int x, int y);
    SystemPreferences system_preferences;
    bool system_configuration_loaded = false;
    int boot_start_tries = 0, confirmed_power = 0, confirmed_lid = 0;
    Uint32 network_after = 0; // the first network probe waits until Home has been up a moment
    Uint32 last_activity = 0, system_poll = 0, system_retry = 0, lid_poll = 0, brightness_changed = 0,
           connection_poll = 0;
    Uint32 idle_busy_at = 0; // last time something kept the idle sleep away (music, a helper, a copy)
    int brightness_applied = 60;
    bool brightness_unsaved = false;
    int volume_applied = 25;
    bool volume_unsaved = false;
    pid_t return_control_child = -1;
    std::optional<int> return_volume, return_brightness, return_power, return_lid, active_return_volume,
        active_return_brightness;
    bool return_status_needed = false, return_audio_failed = false;
    Uint32 return_controls_at = 0; // when the controls a game or film left began to be put back
    bool return_writes_pending() const;
    // Said on screen only when putting them back is slow: the usual second after a game is not news.
    bool return_writes_slow() const;
    void begin_return_controls();
    void poll_return_controls(bool wait = false);
    void flush_return_controls();
    LidSleep lid_sleep;
    PowerKey power_key;
    // A Bluetooth headset's address while playback goes to it (RG DS OS, /usr/libexec/rgds/bt-audio): the menu's
    // sink is reopened when it changes, so the sound follows the headset.
    std::string bt_sink;
    Uint32 bt_sink_poll = 0;
    // The radio is up (hci0 exists between `bt on` and `bt off`): the status bar shows the rune beside Wi-Fi. The
    // desktop preview shows it with RGDS_PREVIEW_BLUETOOTH set.
    bool bluetooth_on = false;
    Uint32 bluetooth_poll = 0;
    bool font_ready = true, font_checked = false;
    void check_fonts(bool first_frame = false);
    BreezeMotion breeze_motion;
    Uint32 breeze_frame = 0;
    int pearl_shift = 0;
    Uint32 pearl_at = 0;
    Uint32 selected_at = 0, page_at = 0, service_poll = 0, clock_poll = 0;
    Uint32 cover_motion_at = 0;   // Only a changed selection animates the top-screen cover.
    std::time_t drawn_second = 0; // the column's clock ticks once a second
    std::string drawn_status_stamp;
    int drawn_charge_phase = -1;
    pid_t worker = -1;
    bool worker_ok = false;
    Uint32 input_guard_until = 0;
    std::string worker_action, username, password, edit_buffer, service_notice;
    int edit_field = 0, key_row = 0, key_col = 0, key_layer = 0;
    bool secret_shown = false; // a password field (edit_field 1 or 2) shows its characters: L or the Show pill
    bool key_caps = false;
    size_t edit_cursor = 0;
    bool service_loaded = false;
    std::map<std::string, std::string> service;
    std::string screenscraper_user; // signed in to ScreenScraper as this (scraper/account.ini), else empty
    // RetroAchievements (Settings > Library > RetroAchievements): the account name from achievements/account.ini,
    // the last sign-in's outcome (achievements/status.ini), and the name typed in edit field 12 while the password
    // (field 13) is asked for. Kept apart from ScreenScraper's username/password so the two never mix.
    std::string achievements_user, achievements_name;
    std::map<std::string, std::string> achievements_status;

    // `--game-keyboard`: this process is only the keyboard a 3DS game asked for (tools/tanuki3ds/rgds-keyboard.patch).
    // It shares --game-menu's drawing, and nothing of the menu's: not its pages, its status or its sleep files.
    bool game_keyboard() const { return !o.keyboard_response.empty(); }

    // What is typed so far, beside the answer: the game menu closes this process, and the next one goes on from here.
    // The engine puts the game's own starting text there first.
    std::string keyboard_draft;

    fs::path keyboard_draft_path() const { return o.keyboard_response.string() + ".draft"; }

    void begin_game_keyboard();
    void keep_keyboard_draft();

    // The keyboard fields that hide what is typed: ScreenScraper's (1), Wi-Fi's (2) and RetroAchievements' (13).
    bool secret_field() const {
        return o.keyboard_masked || edit_field == 1 || edit_field == 2 || edit_field == 13 || edit_field == 18;
    }

    bool pointer_down = false;
    enum class EdgeGesture {
        None,
        Bottom,
        Left,
        Right
    }; // Back answers from either side edge, as on phones
    EdgeGesture edge_gesture = EdgeGesture::None;
    void gesture_intro();
    Uint32 gesture_flash_at = 0;
    int gesture_flash_kind = 0; // 0 Home, 1 Back from the left, 2 Back from the right
    // The handle at the bottom edge, the Home pill that rises with the finger,
    // the Back disc that slides in from the left, and a ring where one fired.
    void gesture_cues(SDL_Renderer* r, int y);
    bool gestures_available() const;
    // A swipe that started on an edge and travelled far enough: act once, then swallow the rest of the touch.
    // Back acts mid-swipe; Home decides when the finger lifts, from how far and how fast it was thrown.
    bool edge_gesture_move(int x, int y);
    bool home_gesture_release(int y);
    bool edge_gesture_commit(bool home, bool from_right);
    FingerSpeed home_finger;
    bool home_armed = false;
    double home_fling = 0;
    enum class PointerSource {
        None,
        Mouse,
        SDL,
        Raw
    };
    PointerSource pointer_source = PointerSource::None;
    Uint32 raw_touch_at = 0, sdl_touch_at = 0;
    bool raw_touch_seen = false, sdl_touch_seen = false;
    SDL_FingerID active_finger = 0;
    int down_x = 0, down_y = 0;
    size_t pressed_game = 0;
    std::map<std::string, std::string> menu_status;
    std::map<std::string, std::string> device_status, update_status;
    bool update_health_sent = false;
    uint64_t update_health_at = 0, update_health_started = 0;
    bool device_loaded = false;
    std::string network_signature;
    int probed_signal = -1;
    Uint32 device_info_at = 0;
    // Spawn the full status helper only for a changed link, an open network
    // page or a five-minute safety refresh. Quality comes from the kernel.
    void refresh_network(Uint32 now);
    std::string network_id, bluetooth_address, confirmation;
    std::string startup_mode = "rgds";
    bool startup_warning = true;
    Page confirm_return = Page::System;
    Uint32 menu_poll = 0;
    unsigned menu_sequence = 0;
    std::string menu_pending_token;
    Uint32 menu_request_at = 0;
    void confirm(const std::string& operation, Page parent);
    void save_startup();
    void change_startup(int direction, bool toggle);
    void wifi_choose();
    void bluetooth_choose();
    // Homebrew shelves (network_menu.hpp, homebrew_screen.hpp): the shelf shown (nds, gba, nes) and a list request
    // that waits while another job (artwork indexing after boot) holds the worker
    std::string homebrew_system = "nds";
    std::optional<std::string> homebrew_queued;
    void homebrew_open(const std::string& system);
    std::vector<std::string> homebrew_shelves() const; // the shelves with a games folder here: nds, gba, nes
    void homebrew_step(int delta);                     // L / R: the previous or next shelf
    void homebrew_kick();
    void homebrew_choose();

    // a shelf is on its way: its rows are not here yet
    bool homebrew_loading() const {
        return settings.page == Page::Homebrew && list_count() == 0 &&
               (homebrew_queued || (worker > 0 && worker_action == "device.homebrew-browse"));
    }

    // Game info's X: the game file leaves the card (its saves stay); not for disc sets, ports or the demo
    bool game_removable() const;
    void remove_game();

    // Game options' rows up to DS controls; Remove game follows them when the game can be removed:
    // Favourite, Shader, Controls, Artwork, (DS: 3D resolution), Game info, Save gallery, DS controls.
    int game_options_base() const {
        return other_system_selected() ? 7 : 8; // other systems: DS controls reads Unavailable
    }

    // After the base rows: Play together (DS games), then Remove game and Visible to... when they apply.
    int game_play_row() const { return other_system_selected() ? -1 : game_options_base(); }

    int game_remove_row() const {
        return game_options_base() + (game_play_row() >= 0 || addons_row >= game_options_base() ? 1 : 0);
    }

    fs::path homebrew_folder(const std::string& system) const;
    void homebrew_top(SDL_Renderer* r, int y);
    std::string homebrew_row_value(int i);

    // ---- the app store (store_screen.hpp; runtime/app_store.py's st_ fields) ----
    // Home's Store tile (where the Sound toy was), one list on the lower screen and the focused entry on the upper
    // one. Hidden on Little kid profiles, and on Kid profiles unless the owner allows it. The list is every entry
    // (app_store.py's "all"), grouped by category under list captions; L and R jump between the groups. (Until
    // 2026-12-01 each category was a tab of its own: seven tabs for a handful of apps.)
    static const char* store_group_name(const std::string& category) {
        return category == "tools"          ? "Tools"
               : category == "create"       ? "Create"
               : category == "play"         ? "Play"
               : category == "watch-listen" ? "Watch & listen"
               : category == "connect"      ? "Connect"
               : category == "look"         ? "Look"
                                            : "Other";
    }

    const char* store_group(int row) const;
    int store_groups() const;
    bool store_queued = false;                   // the list waiting for the worker
    std::string store_job, store_job_id;         // "get" or "remove" in flight, and its app's id
    std::vector<std::string> store_update_queue; // Update all: the ids still to fetch, one after another
    int store_update_count = 0;                  // st_updates, kept while other device jobs rewrite the status
    bool store_checked = false;                  // the one background store-check after boot
    std::optional<bool> toy_note_due;            // the one-time "Sound toy moved" toast (ui.ini toy_moved)

    struct StoreFlight {
        fs::path cover;
        int row = -1;
        Uint32 at = 0;
        SDL_Rect from{};
    } store_flight; // an installed app's cover crossing the hinge onto its row

    static constexpr Uint32 store_flight_ms = 720;
    SDL_Rect store_art_box{}; // where the upper screen drew the focused entry's picture
    Uint32 store_frame_at = 0;
    bool store_available() const;

    std::string store_value(const std::string& key) const {
        const auto found = device_status.find(key);
        return found == device_status.end() ? std::string() : found->second;
    }

    std::string store_field(int entry, const char* key) const {
        return store_value("st_" + std::to_string(entry) + "_" + key);
    }

    bool store_listed() const { return store_value("st_section") == "all"; }

    bool store_blocked() const { return store_value("st_feed") == "untrusted" || store_value("st_feed") == "none"; }

    bool store_update_all_row() const { return store_update_count > 0 && store_listed() && !store_blocked(); }

    int store_entries() const {
        return store_listed() && !store_blocked() ? std::max(0, std::atoi(store_value("st_count").c_str())) : 0;
    }

    int store_rows() const { return store_entries() + (store_update_all_row() && store_entries() > 0 ? 1 : 0); }

    int store_entry(int row) const { return row - (store_rows() > store_entries() ? 1 : 0); } // -1: Update all

    bool store_loading() const {
        return settings.page == Page::Store && store_rows() == 0 &&
               (store_queued || (worker > 0 && worker_action == "device.store-browse"));
    }

    bool store_downloading(int entry) const {
        return worker > 0 && worker_action == "device.store-get" && entry >= 0 &&
               store_value("st_get") == store_field(entry, "id") && !store_value("st_get").empty();
    }

    // No list to show because it is missing, unverified or did not arrive: the lower screen offers Try again.
    bool store_retry() const {
        const bool failed = worker <= 0 && worker_action == "device.store-browse" && store_value("state") == "error";
        return store_rows() == 0 && !store_loading() && (store_blocked() || failed);
    }

    static constexpr SDL_Rect store_retry_box{200, 214, 240, 56};
    int store_max_age() const;
    void store_open();
    void store_browse();
    void store_kick();
    void store_action(int code);
    bool store_touch(int x, int y);
    void store_choose();
    void store_get(const std::string& id);
    void store_remove();
    // A calm card in place of the list or the entry: an icon (SettingsIcon, or the bag for -1), a title, a line.
    void store_note(SDL_Renderer* r, SDL_Rect card, int icon, const std::string& title, const std::string& line);
    bool store_launch(const std::string& id);
    void store_tick(Uint32 now);
    void store_top(SDL_Renderer* r, int y);
    void store_bottom(SDL_Renderer* r, int y);
    void store_footer(SDL_Renderer* r, int y);
    void store_home_top(SDL_Renderer* r, int y);
    void store_row(SDL_Renderer* r, int y, int row);
    void store_glyph(SDL_Renderer* r, int cx, int cy, int size, Color ink);
    void store_badge(SDL_Renderer* r, int right, int top, int size);
    void store_flight_draw(SDL_Renderer* r, int y, int panel);

    // Tools listed among games (PortMaster in Ports): no counts, options or switcher place.
    static bool is_tool_entry(const fs::path& path) {
        return is_port_entry(path) || is_toy_entry(path) || is_android_entry(path);
    }

    bool game_is_app() const {
        return !model.games.empty() && model.selected < model.games.size() &&
               model.games[model.selected].system == "apps";
    }

    void bluetooth_forget();
    std::string menu_input = "no input";
    void note_menu_input(const SDL_Event& e);
    void menu_request(const std::string& action);
    std::map<std::string, std::string> slots, experience;
    // The slot page is opened for one purpose: saving, loading, or (from the
    // library) exporting. That purpose names the page and the A button.
    enum class GalleryMode {
        Save,
        Load,
        Manage
    };
    GalleryMode gallery_mode = GalleryMode::Manage;
    Page gallery_return = Page::GameOptions, ds_return = Page::GameOptions;
    int gallery_core = 1, discovery_filter = 0, resume_core = -1;
    std::string search_query;
    // Library filters from the game information (game_facets.hpp), and the counts that fill their pickers.
    Facets discovery_facets;
    FacetIndex facet_index;

    // The Filter sheet (filter_sheet.hpp): tiles for the collection, browser layout and search, then chips for
    // played state and the facets, over the lower screen.
    struct FilterChip {
        int facet = -1;  // -1: the played state; otherwise a facet_rows() index
        int slider = -1; // 0 players, 1 release year: a range slider instead of a chip
        int tile = -1;   // 0-8: a library_choice_icon() tile (collection, layout, jump, search, clear)
        int section = 0, title_y = 0;
        std::string label, value;
        int count = -1; // games with this value, shown after the label; -1: none
        bool selected = false, more = false;
        SDL_Rect box{};
    };

    struct FilterTitle {
        std::string text;
        int y;
    };

    // A slider's span (the library's own extent) and where its two handles are.
    struct FilterSlider {
        int low_bound = 0, high_bound = 0, low = 0, high = 0;
        const FacetIndex::Histogram* histogram = nullptr;
    };

    struct FilterLayout {
        std::vector<FilterChip> chips;
        std::vector<FilterTitle> titles;
        int height = 0;
        bool loading = false;
    };

    bool filter_sheet_open = false, filter_was_open = false, sheet_underlay = false;
    Uint32 filter_opened_at = 0, filter_closed_at = 0;

    bool filter_sheet_closing() const {
        return !filter_sheet_open && settings.page == Page::Library && filter_closed_at &&
               float(s.GetTicks() - filter_closed_at) < sheet_out_ms();
    }

    // How much of the sheet is up (0 below the panel, 1 in place), with the view Speed.
    double filter_sheet_shown(Uint32 now) const {
        if (!preferences.animations) {
            return filter_sheet_open ? 1 : 0;
        }
        const float t = filter_sheet_open ? std::min(1.f, (now - filter_opened_at) / sheet_in_ms())
                                          : 1.f - std::min(1.f, (now - filter_closed_at) / sheet_out_ms());
        return t * t * t * (t * (6 * t - 15) + 10);
    }

    bool filter_sheet_animating(Uint32 now) const {
        return preferences.animations && settings.page == Page::Library &&
               ((filter_sheet_open && float(now - filter_opened_at) < sheet_in_ms() + 10) || filter_sheet_closing());
    }

    int filter_focus = 0, filter_scroll = 0;
    bool filter_pin = false;     // opened on the filters: the first section stays on top while the counts load
    int filter_thumb = 0;        // which handle of the focused slider the arrow keys move
    int filter_drag = -1;        // the slider a finger is on or dragging, or -1
    bool filter_armed = false;   // that finger has not yet moved far enough to be a drag or a scroll
    int filter_slider_grab = 0;  // the handle's offset from the finger when the drag began
    bool filter_touch = false;   // a finger is down on the sheet
    bool filter_rail = false;    // ... on its scrollbar, holding the thumb
    int filter_grab = 0;         // where on the thumb
    int filter_scroll_start = 0; // the scroll when the finger went down
    bool filter_slider(int slider, FilterSlider& out) const;
    void filter_slider_set(int slider, int low, int high);
    void filter_slider_move(int slider, int thumb, int delta);
    std::string filter_slider_caption(int slider) const;
    bool filter_slider_press(int x, int y);
    void filter_slider_drag(int x);
    void filter_drag_scroll(int y);
    void filter_rail_metrics(const FilterLayout& layout, int& thumb, int& max) const;
    int filter_max_scroll();
    bool filter_rail_press(int x, int y);
    void filter_seek(int y);
    void filter_draw_slider(SDL_Renderer* r, const FilterChip& item, int top, bool focused);
    void filter_draw_tile(SDL_Renderer* r, const FilterChip& item, int x, int top, bool focused);
    bool filter_sheet_active() const;
    // to_filters: scroll straight to the filter chips instead of starting on the collection tiles.
    void open_filter_sheet(bool to_filters = false);
    void filter_tile(int tile);
    void reset_filters();
    void facet_picker(int facet);
    FilterLayout filter_layout();
    void filter_scroll_to_focus(const FilterLayout& layout);
    void filter_activate(const FilterChip& chip);
    void filter_sheet_key(int code);
    void filter_sheet_touch(int x, int y);
    void filter_sheet_render(SDL_Renderer* r, int y);
    Page search_return = Page::Library;
    Uint32 automatic_update_at = 0;
    bool resume_checked = false, resume_launch = false;

    fs::path gallery_root() { return player_item_folder(model.selected) / "slots" / core_ids[gallery_core]; }

    void save_experience(const std::string& key, int value) {
        std::ostringstream body;
        body << "{\"action\":\"settings\",\"" << key << "\":" << value << '}';
        start_worker("device.library", body.str());
        experience[key] = std::to_string(value);
        dirty = true;
    }

    void open_gallery(GalleryMode mode = GalleryMode::Manage);
    void slot_worker(const std::string& action, int slot, const std::string& file = "", bool overwrite = false);
    // Checkpoint slots: the same three verbs on every slot. A does what the page
    // was opened for (save here, load, or export from the library), X deletes,
    // Y holds the rare actions. Anything that replaces progress asks once first,
    // with Cancel selected.
    const char* gallery_title() const;
    SettingsIcon gallery_icon() const;
    bool slot_occupied(int slot) const;
    // The automatic checkpoint, taken when a game is left, is the tenth row while loading from the game menu.
    // It is not a numbered slot: it cannot be saved over, deleted or exported.
    static constexpr int auto_slot = 9;

    bool gallery_has_auto() const {
        return o.game_menu && gallery_mode == GalleryMode::Load && slot_occupied(auto_slot);
    }

    bool slot_primary_enabled(int slot) const { return gallery_mode == GalleryMode::Save || slot_occupied(slot); }

    const char* slot_primary_name() const;
    const char* slot_hint(bool occupied) const;
    std::string slot_question(const char* verb, int slot) const;
    void slot_primary();
    void slot_delete();
    void slot_import(int slot);
    void slot_more();
    pid_t microphone_worker = -1;
    int microphone_pipe = -1, microphone_level = 0, microphone_peak = 0, microphone_db = -60;
    std::string microphone_bytes, microphone_state;
    Uint32 microphone_update = 0;
    void stop_microphone();
    void open_microphone();
    void poll_microphone(Uint32 now);
    void microphone_screen(SDL_Renderer* r, int y);
    void launcher_search_shortcut();
    void launcher_switcher_shortcut();
    void leave_for_shortcut();
    void save_switcher_library();
    void load_switcher();
    // The Anbernic button outside a game: the game switcher over the recent games, as in a game.
    bool home_switcher = false;
    Page switcher_return = Page::Library;
    int switcher_return_focus = 0;
    void open_home_switcher();
    void close_home_switcher();
    // Starts a game from wherever the launcher is (Last played, the home switcher).
    void play_game(Game game);

    bool discovery_active() const { return !search_query.empty() || discovery_filter != 0 || discovery_facets.any(); }

    // Favourites or Recents with nothing in it yet (a new profile has played nothing): the bottom screen says why and
    // offers a way back to the games (or the Systems step).
    bool favourites_empty() const {
        return !home_menu && !systems_menu && (preferences.view == 1 || preferences.view == 2) && model.games.empty() &&
               library_ready && !collection_loading && !discovery_active() && !visibility_loading;
    }

    void browse_from_favourites() {
        if (preferences.show_systems && !games_all_view()) {
            open_systems();
        } else {
            library_view(0);
        }
    }

    std::string discovery_filter_name() const;
    // What the list is filtered by, apart from the search words: "Unplayed  ·  Puzzle  ·  2 players".
    std::string discovery_filters_text() const;
    std::string discovery_description() const;
    void apply_discovery();
    void clear_discovery();
    void quick_search();

    static std::string trimmed_query(const std::string& value) {
        auto first = value.find_first_not_of(" \t\r\n"), last = value.find_last_not_of(" \t\r\n");
        return first == std::string::npos ? "" : value.substr(first, last - first + 1);
    }

    void search_changed();
    void poll_search_preview(Uint32 now);

    void open_ds_controls() {
        ds_settings = fields(player_item_folder(model.selected) / "ds-input.ini");
        ds_return = settings.page;
        settings.page = Page::DSControls;
        settings.focus = 0;
        dirty = true;
    }

    std::map<std::string, std::string> ds_settings;

    bool ds_supported() {
        int core = o.game_menu                 ? active_engine()
                   : game_preferences.core < 0 ? int(preferences.core)
                                               : game_preferences.core;
        return core == 1 || core == 3 || core == 4;
    }

    void ds_controls_row(SDL_Renderer* r, int y, int i);
    void ds_controls_action();
    void ds_apply_in_game(const std::string& key);

    // Play together (game_settings.hpp): the session the engine reports through the bridge, and the page.
    struct NetPlayer {
        std::string name;
        int ping = 0;
        bool me = false;
    };

    std::map<std::string, std::string> net_session;
    std::vector<NetPlayer> net_players;
    Page play_together_return = Page::GameOptions;
    fs::file_time_type net_session_stamp{};
    void load_net_session();
    bool net_session_live() const;
    void open_play_together(Page back);
    int play_together_rows() const;
    void play_together_row(SDL_Renderer* r, int y, int i);
    void play_together_action();
    void play_together_top(SDL_Renderer* r, int y);
    void leave_session();
    void show_online_picker();
    std::vector<std::string> online_names() const;
    int ds_online();

    void save_ds_setting(const std::string& key, int value) { save_ds_setting(key, std::to_string(value)); }

    void save_ds_setting(const std::string& key, const std::string& value);
    bool scan_stay = false; // a scan from Scan for games keeps the Library page open
    void rescan_games(bool stay = false);
    bool backup_requested = false; // Back up all saves was chosen; its outcome shows on the Library page
    void confirm_reset_state();

    // Cheats: the Action Replay codes DSCore loaded for this game, from the list
    // the bridge writes beside the control file (session/emulator.control.cheats)
    // when the menu opens and after each toggle. Databases run to hundreds or
    // thousands of codes (Mario Kart DS 483 in 31 groups, Pokémon HeartGold
    // 1174 in 55), so the page opens on the groups, lists one group at a time
    // with Left/Right stepping between groups, and offers a search (X) and the
    // codes that are on (Y). The preview shows a sample set.
    struct CheatCode {
        std::string name, description;
        int group = -1, state = 0;
    }; // state: -1 a note, 0 off, 1 on

    struct CheatGroup {
        std::string name;
        bool exclusive = false;
    };

    struct CheatRow {
        bool header;
        int index;
    }; // the groups overview: a group (-1 = codes outside any group); otherwise a code (into cheat_codes)
    // The tabs: All (with X's search as its filter), Groups (an overview, then one group) and On.
    enum class CheatView {
        Groups,
        Group,
        All,
        On
    };
    std::vector<CheatCode> cheat_codes;
    std::vector<CheatGroup> cheat_groups;
    std::vector<CheatRow> cheat_rows;
    std::vector<int> cheat_group_order; // groups in order of first appearance; -1 for codes outside any group
    CheatView cheat_view = CheatView::Groups;
    int cheat_group = -1, cheat_groups_focus = 0;
    std::string cheat_query;
    bool cheats_held = false; // the engine left them off: the last run stopped with them on
    // Game menu layout: Resume and the switcher on top, a 3x3 grid, the Cheats bar under it.
    static constexpr int quick_top = 96, quick_wide_height = 52, quick_grid_top = 156, quick_grid_pitch = 68,
                         quick_tile_height = 60, quick_bottom_top = 360;
    int cheats_on() const;
    int cheats_in(int group, bool only_on = false) const;

    bool cheats_engine() const { return experimental_game() || (o.game_menu && o.game_core == "rgds-play"); }

    bool cheats_available() const { return cheats_engine() && !cheat_codes.empty(); }

    // Two or more groups get the overview; a flat database opens on its codes.
    bool cheat_overview() const { return cheat_group_order.size() > 1; }

    bool cheat_togglable(int row) const;
    std::string cheats_note() const;
    std::string cheat_group_name(int group) const;
    // The header's title: the tabs say which view is open, so only a group names itself.
    std::string cheats_title() const;
    // What the view holds, for the top screen.
    std::string cheats_context() const;

    static std::string lowered(std::string value) {
        for (auto& c : value) {
            if (c >= 'A' && c <= 'Z') {
                c = char(c + 32);
            }
        }
        return value;
    }

    static bool cheat_matches(const CheatCode& code, const std::string& query) {
        return lowered(code.name).find(query) != std::string::npos ||
               lowered(code.description).find(query) != std::string::npos;
    }

    int cheat_match_count(const std::string& text) const;
    void build_cheat_rows();
    void show_cheat_view(CheatView view, int group = -1);

    void cheat_home_view() { show_cheat_view(cheat_overview() ? CheatView::Groups : CheatView::All); }

    // The tab strip: All, Groups (when the database has any) and On, in that order.
    std::vector<CheatView> cheat_tabs() const;

    static const char* cheat_tab_name(CheatView view) {
        return view == CheatView::All ? "All" : view == CheatView::On ? "On" : "Groups";
    }

    int cheat_tab() const;
    // Opening a tab leaves the search behind: the filter belongs to All while it is open.
    void cheat_tab_select(int index);
    void cheat_tab_step(int direction);
    void load_cheats();
    void open_cheats();
    void cheat_move(int step);
    // Left/Right on the pad: the previous or next group while a group is open;
    // a page of rows in All or On, where one list can run long. L and R change tabs.
    void cheat_side(int direction);
    // B goes up one step: a group to the overview, a search to all codes, else the menu.
    void cheat_back();
    // A, Select or a tap opens a group from the overview, or flips the code. The
    // engine applies it (cheat:<index>:<0|1>) and the list comes back with its answer.
    void cheat_action(int code);
    // The header: the title, the tab strip standing on the header's rule and
    // the search key at the right end. Fixed columns, right to left: the search
    // key (X and its label, or the query while one filters All), a 12 px gap,
    // then the tabs, 72 px each, ending where the search key begins.
    static constexpr int cheat_search_x = 500, cheat_search_w = 116, cheat_tab_w = 72;

    int cheat_tabs_left() const { return cheat_search_x - 12 - int(cheat_tabs().size()) * cheat_tab_w; }

    bool cheat_header_hit(int x, int y) const { return y >= 24 && y <= 77 && x >= cheat_tabs_left(); }

    // A tab strip: folder tabs with rounded tops standing on a rule, the open
    // one taller and in accent glass with the rule turning accent under it,
    // the others in panel glass a step lower. `rule` is the rule's own line.
    void tab_strip(SDL_Renderer* r, int x, int rule, int w, const std::vector<std::string>& names, int selected,
                   int pressed = -1);
    void cheat_header(SDL_Renderer* r, int y);

    // The Homebrew shelves' strip: 72 px tabs ending at the right margin, standing on the header's rule.
    int homebrew_tabs_left() const { return 616 - int(homebrew_shelves().size()) * 72; }

    bool homebrew_header_hit(int x, int y) const {
        return homebrew_shelves().size() > 1 && y >= 24 && y <= 77 && x >= homebrew_tabs_left() && x < 616;
    }

    void cheat_header_tap(int x);
    void cheat_row(SDL_Renderer* r, int y, int i);
    // The top screen: where you are, the focused group or code with its
    // description, the totals and the keys that move around.
    void cheats_top(SDL_Renderer* r, int y);

    // A legend bar: a sunken track split into equal cells, each an accent key badge and what the key does.
    template <class Keys> void key_bar(SDL_Renderer* r, int x, int y, int w, int h, const Keys& keys) {
        sunken_track(r, x, y, w, h, 13);
        const int cells = int(keys.size()), cell = (w - 8) / std::max(1, cells);
        for (int i = 0; i < cells; i++) {
            const int left = x + 4 + i * cell;
            if (i) {
                rect(r, left, y + 10, 1, h - 20, "line");
            }
            const std::string key = keys[size_t(i)].key, value = locale.text(keys[size_t(i)].text);
            const int badge = key_group(nullptr, 0, 0, key),
                      text = std::min(cell - badge - 30, label_width(value, 16, false));
            const int start = left + (cell - badge - 10 - text) / 2;
            key_group(r, start, y + h / 2, key);
            raw_label(r, value, start + badge + 10, centred_label_y(value, 16, y + h / 2), 16, "ink", text + 4);
        }
    }

    // The top screen while typing a cheat search: the live match count and the first names.
    void cheat_search_top(SDL_Renderer* r, int y);

    // Return home normally takes a checkpoint first; with auto-save on, Y also offers to leave without one (the last
    // auto-save stays).
    bool can_return_without_saving() const { return preferences.auto_save && !port_game(); }

    // Y is Return home's own button, like B for Resume and X for Emulator: it works from any tile, not only once
    // Return home is focused (the tile wears the Y badge). A picker confirms, so a stray press never ends the game.
    void return_home_key() {
        if (menu_status["state"] == "busy") {
            return;
        }
        settings.focus = 8;
        dirty = true;
        std::vector<std::string> options{"Cancel", "Return home"};
        if (can_return_without_saving()) {
            options.push_back("Return without saving");
        }
        show_picker("Return home", options, 1, [this](int choice) {
            if (menu_status["state"] == "busy") {
                return; // a save or state action started while the picker was up
            }
            if (choice == 1) {
                settings.focus = 8;
                quick_action(); // as the tile itself: a checkpoint first, or the Leave game page after an error
            } else if (choice == 2) {
                menu_request("quit-discard");
            }
        });
    }

    void quick_action() {
        if (menu_status["state"] == "busy") {
            return;
        }
        if (port_game() && !port_tile(settings.focus)) {
            status = "Not available";
            emit_sound(MenuCue::Error);
            dirty = true;
            return;
        }
        if (port_game() && (settings.focus == 7 || settings.focus == 8)) {
            menu_request(settings.focus == 7 ? "restart" : "quit"); // no checkpoint: the port saves itself
            dirty = true;
            return;
        }

        if (settings.focus == 0) {
            menu_request("resume");
        } else if ((settings.focus == 1 || settings.focus == 2) && net_session_live()) {
            if (settings.focus == 1) {
                open_play_together(Page::QuickMenu);
            } else {
                leave_session();
            }
        } else if (settings.focus == 1 || settings.focus == 2) {
            open_gallery(settings.focus == 1 ? GalleryMode::Save : GalleryMode::Load);
        } else if (settings.focus == 3) {
            game_preferences = library_cache.reload_options(model.games[0]);
            if (active_engine() == play_core) {
                load_play_view();
                settings.page = Page::PlayGraphics;
                settings.focus = 0;
                status.clear();
            } else if (experimental_game()) {
                settings.page = Page::Graphics;
                settings.focus = 0;
                status.clear();
            } else {
                open_shader_picker(true);
                shader_return = Page::QuickMenu;
            }
        } else if (settings.focus == 4) {
            open_emulator_options();
        } else if (settings.focus == 5) {
            settings.section = 3;
            settings.page = Page::Sound;
            settings.focus = 0;
        } else if (settings.focus == 6) {
            settings.section = 10;
            settings.page = Page::Display;
        } else if (settings.focus == 7) {
            menu_request("restart");
        } else if (settings.focus == 9) {
            open_controls(true, Page::QuickMenu);
        } else if (settings.focus == 10) {
            load_switcher();
            settings.page = Page::GameSwitcher;
            settings.focus = 0;
        } else if (settings.focus == 11) {
            open_cheats();
        } else if (settings.focus == 12) {
            menu_request("screenshot");
        } else if (settings.focus == 14) {
            if (manual_tile_shown()) {
                menu_request(manual_reading_open() ? "manual:0" : "manual:1");
            }
        } else if (settings.focus == 15) {
            if (companion_tile_shown()) {
                menu_request(companion_open() ? "companion:0" : "companion:1");
            }
        } else if (settings.focus == 13) {
            if (rewind_available()) {
                open_rewind();
            } else {
                status = "Not available";
                emit_sound(MenuCue::Error);
            }
        } else if (menu_status["state"] == "error") {
            settings.page = Page::LeaveGame;
            settings.focus = 0;
        } else {
            menu_request("quit");
        }
        dirty = true;
    }

    // The game menu tiles a port can use: Resume, Sound, Brightness, Restart, Return home, Game switcher.
    static bool port_tile(int tile) {
        return tile == 0 || tile == 5 || tile == 6 || tile == 7 || tile == 8 || tile == 10;
    }

    int active_engine() const {
        return int(std::find(std::begin(core_ids), std::end(core_ids), o.game_core) - std::begin(core_ids));
    }

    void open_emulator_options() {
        game_preferences = library_cache.reload_options(model.games[0]);
        status.clear();
        settings.page = Page::EmulatorOptions;
        settings.focus = 0;
        dirty = true;
    }

    std::string active_graphics_name() const {
        auto found = menu_status.find("active_scale");
        if (found == menu_status.end()) {
            return "Waiting for renderer";
        }
        int scale = std::atoi(found->second.c_str());
        if (scale == 25) {
            return "2.5x Vulkan / 640 x 480";
        }
        scale = std::clamp(scale, 1, 5);
        return scale == 1 ? "Native / software"
                          : std::to_string(scale) + "x Vulkan / " + std::to_string(scale * 256) + " x " +
                                std::to_string(scale * 192);
    }

    void apply_experimental_graphics(const GameOptions& next) {
        if (!o.game_menu || o.preview) {
            apply_game_preferences(next, o.game_menu ? "Graphics applied (preview)." : "Graphics saved.");
            if (o.game_menu) {
                menu_status["active_scale"] = std::to_string(next.rgds_scale ? next.rgds_scale : 2);
                menu_status["active_smooth"] = std::to_string(next.rgds_smooth);
                menu_status["active_filter2d"] = std::to_string(next.rgds_2d);
            }
            return;
        }
        menu_request("graphics:" + std::to_string(next.rgds_scale) + ":" + std::to_string(next.rgds_smooth) + ":" +
                     std::to_string(std::max(0, next.frameskip)));
    }

    // Graphics > Whole pixels: DSCore's video.integer_scale off, under, over.
    static std::string integer_scale_name(int mode) {
        return mode == 1 ? "Fit (2x, borders)" : mode == 2 ? "Fill (3x, cropped)" : "Off";
    }

    static std::string filter2d_name(int mode) {
        return mode == 3 ? "Crisp" : mode == 4 ? "HD" : mode == 5 ? "HD soft" : "Off";
    }

    void apply_filter2d(int mode) {
        auto next = game_preferences;
        next.rgds_2d = mode;
        if (!o.game_menu || o.preview) {
            apply_game_preferences(next, o.game_menu ? "2D scaling applied (preview)." : "2D scaling saved.");
            if (o.game_menu) {
                menu_status["active_filter2d"] = std::to_string(mode);
            }
            return;
        }
        menu_request("filter2d:" + std::to_string(mode));
    }

    void apply_adaptive(bool on) {
        // In a game the engine switches live (adaptive:N); the runtime saves the
        // choice once it is applied. Outside, or in a preview, only save it.
        if (!o.game_menu || o.preview) {
            auto next = game_preferences;
            next.rgds_adaptive = on;
            apply_game_preferences(next, o.game_menu ? "Heavy 3D scenes applied (preview)." : "Heavy 3D scenes saved.");
            return;
        }
        menu_request(std::string("adaptive:") + (on ? "1" : "0"));
    }

    void graphics_action() {
        if (settings.focus == 0) {
            show_experimental_resolution_picker();
        } else if (settings.focus == 1) {
            show_picker("3D edge smoothing", {"Sharp", "Smooth (3x and above)"}, game_preferences.rgds_smooth,
                        [this](int n) {
                            auto next = game_preferences;
                            next.rgds_smooth = n;
                            apply_experimental_graphics(next);
                        });
        } else if (settings.focus == 2) {
            show_picker("Heavy 3D scenes (2x and above)", {"Adaptive (holds 60 fps)", "Always sharp"},
                        game_preferences.rgds_adaptive ? 0 : 1, [this](int n) { apply_adaptive(n == 0); });
        } else if (settings.focus == 3) {
            show_picker("2D scaling", {filter2d_name(0), filter2d_name(3), filter2d_name(4), filter2d_name(5)},
                        game_preferences.rgds_2d ? game_preferences.rgds_2d - 2 : 0,
                        [this](int n) { apply_filter2d(n ? n + 2 : 0); });
        } else if (settings.focus == 4) {
            open_shader_picker(true);
            shader_return = Page::Graphics;
        } else if (settings.focus == 5) {
            show_picker("Frameskip", {"Off (smooth)", "1 frame", "2 frames", "3 frames"},
                        std::max(0, game_preferences.frameskip), [this](int n) {
                            auto next = game_preferences;
                            next.frameskip = n;
                            apply_experimental_graphics(next);
                        });
        } else if (settings.focus == 6) {
            show_picker("Whole pixels", {integer_scale_name(0), integer_scale_name(1), integer_scale_name(2)},
                        game_preferences.integer_scale, [this](int n) {
                            // DSCore places its screens at start: saved here, used from the next start.
                            auto next = game_preferences;
                            next.integer_scale = std::clamp(n, 0, 2);
                            apply_game_preferences(next, o.game_menu ? "Whole pixels saved. Save & restart to use it."
                                                                     : "Whole pixels saved.");
                        });
        } else if (settings.focus == 8) {
            menu_request("restart");
        }
        dirty = true;
    }

    // RG DS Play's Frameskip for a PSP game: -1 (Automatic) keeps PPSSPP's own default.
    bool psp_frameskip() const { return active_engine() == play_core && play_system() == "psp"; }

    // Game FPS, Fast-forward, Power profile, Threaded 3D, 3D resolution, Frameskip, Save & restart,
    // DS controls, Reset state.
    bool emulator_option_enabled(int row) {
        // RG DS Play: no DS to control.
        if (active_engine() == play_core && row == list_count() - 2) {
            return false;
        }
        if (row >= 6 && row < list_count()) {
            return true;
        }
        if (row == 2) {
            return hardware.power;
        }
        if (row == 3) {
            return false; // DSCore threads its 3D itself
        }
        if (row == 5 && active_engine() == play_core) {
            return psp_frameskip(); // PPSSPP's frameskip, passed by the runtime as --frameskip
        }
        if (row == 4 || row == 5) {
            return active_engine() == dscore_core;
        }
        return row >= 0 && row < 2;
    }

    void change_emulator_option(int direction) {
        if (settings.focus == list_count() - 1) {
            confirm_reset_state();
            return;
        }
        if (settings.focus == list_count() - 2) {
            open_ds_controls();
            return;
        }
        if (!emulator_option_enabled(settings.focus)) {
            return;
        }
        int row = settings.focus - 1;
        if (row < 0) {
            if (o.preview) {
                menu_status["fps"] = menu_status["fps"] == "1" ? "0" : "1";
                dirty = true;
            } else {
                menu_request(menu_status["fps"] == "1" ? "fps:0" : "fps:1");
            }
            return;
        }
        if (row == 0) {
            menu_request("fast-forward");
            return;
        }
        if (row == 1) {
            change_system(0, direction);
            return;
        }
        auto next = game_preferences;
        if (row == 4) {
            if (!direction) {
                return;
            }
            // a PSP game also has -1, Automatic (PPSSPP's own default); DSCore starts from Off
            const int lowest = psp_frameskip() ? -1 : 0;
            next.frameskip = std::clamp(std::max(lowest, next.frameskip) + direction, lowest, 3);
        } else if (row == 5) {
            menu_request("restart");
            return;
        } else {
            return;
        }
        if (experimental_game()) {
            apply_experimental_graphics(next);
        } else {
            apply_game_preferences(next, "Saved. Save & restart applies this change.");
        }
    }

    void watch_menu(Uint32 now);
    void start_worker(const std::string& operation, const std::string& payload = "");

    // start_worker would run a device operation now: nothing is running, or only what it stops for one
    bool worker_yields() const {
        return worker <= 0 || worker_action == "device.info" || worker_action == "device.update-auto" ||
               worker_action == "index";
    }

    // Powering off or restarting cuts any other worker short, as the system's own shutdown would, except one that
    // writes the system itself.
    bool worker_stops_for_shutdown() const {
        return worker <= 0 || (worker_action != "device.update-apply" && worker_action != "device.rollback" &&
                               worker_action != "device.poweroff" && worker_action != "device.reboot");
    }

    void request_shutdown(const std::string& kind);
    void stop_worker();
    Uint32 worker_finished_at = 0;
    void poll_service(Uint32 now);
    void select_game(size_t index, bool animate = true);
    void navigate(int delta);

    // A held Left or Right steps one game at a time; from 2.4 s on its stride
    // doubles every 600 ms, so a card of thousands of games is crossed in a
    // few seconds. The run stops at either end instead of wrapping round.
    static int hold_stride(unsigned held, size_t count) {
        if (held < 2400 || count < 24) {
            return 1;
        }
        const int cap = int(std::clamp<size_t>(count / 40, 1, 128));
        return std::min(cap, 1 << std::min(7u, 1 + (held - 2400) / 600));
    }

    void hold_navigate(int direction, unsigned held);
    void library_view(int view);
    void poll_collection();
    void open_game_options();
    bool apply_game_preferences(const GameOptions& next, const char* message);
    void change_game_option(int delta, bool toggle = false);

    // Game options > 3DS engine (a 3DS game, in the DS controls row): Tanuki3DS or the game's Pocket Native build.
    bool engine_3ds_row() const { return engine_row >= 0; }

    std::string engine_3ds_name();
    void show_engine_3ds_picker();

    // Game options > Updates & mods (addons_screen.hpp). The two 3DS rows of Game options (-1: not there) are set as
    // the page opens: addons_row is in the DS controls row, or after 3DS engine where that one is shown.
    struct AddonRow {
        enum Kind {
            Update,
            Extra,
            Mod,
            Add
        } kind;

        std::string name;
        ctr_content::Fault fault = ctr_content::Fault::None;
    };

    int addons_row = -1, engine_row = -1;
    mutable std::map<std::string, bool> engine_3ds_features;
    AddonReader addon_reader;
    Game addons_game;
    ctr_content::Addons addons_found;
    ctr_content::Choices addons_choices;
    std::vector<AddonRow> addon_rows; // empty while the card is read
    void ctr_options_opened();
    bool engine_3ds_has(const std::string& feature) const;
    void read_addons(const Game& game);
    void poll_addons();
    static bool addon_named(const AddonRow& row);
    bool addon_on(const AddonRow& row) const;
    std::string addons_value();
    void addons_option_row(SDL_Renderer* r, int y, int i);
    void open_addons();
    void addons_row_draw(SDL_Renderer* r, int y, int i);
    SettingsIcon addons_row_icon(int i) const;
    std::string addons_heading();
    std::string addons_tip() const;
    static std::string addon_fault_text(const std::string& fault);
    void addons_action(int code);
    void addon_arrived(std::map<std::string, std::string>& status);
    std::string shader_name(int value);

    std::string inherited_label(const std::string& resolved) { return locale.text("Default") + " (" + resolved + ")"; }

    bool experimental_game() const;
    std::string experimental_resolution_name() const;
    void show_experimental_resolution_picker();

    void show_power_picker() {
        show_picker("Power mode", {power_names[0], power_names[1], power_names[2]}, system_preferences.power - 1,
                    [this](int n) { change_system(0, n + 1 - system_preferences.power); });
    }

    void open_shader_picker(bool per_game);
    // The system of the game a shader is picked for (Settings' default is the DS games').
    std::string shader_system = "nds";
    std::string picker_game_system();

    // A screen preset is made for one system: DS screens for DS games, GBA screens for GBA games, and so
    // on. LCD 3x and CRT Fast adapt to any system's grid (see runtime/play_options.py).
    static bool shader_fits_system(int id, const std::string& system) {
        const int family = shader_family(id), own = shader_system_screens(system.c_str());
        if (family == 0 || id == 35 || id == 36) {
            return true;
        }
        if (system == "nds" || system == "3ds" || system == "psp") {
            return std::string(shader_family_names[family]).find(" screens") == std::string::npos || family == own;
        }
        return family == own;
    }

    void close_shader_picker();
    fs::path shader_preview_folder() const;
    int preview_shader() const;
    void change_shader_preview(int code);
    int shader_choice_family(int index) const;
    void focus_shader(int index);
    // Up/Down, L/R and the group chips jump to the first preset of a group.
    void shader_family_jump(int family);
    void shader_family_step(int direction);
    // A chip per group this carousel has (a system's screens are only offered for its own games).
    std::vector<int> shader_families_shown();

    static SDL_Rect shader_chip(int place) { return {24 + place * 99, 86, 95, 32}; }

    // Touch on the carousel or its rail. Taps elsewhere use the shared tap path.
    bool shader_pointer_down(int x, int y);
    fs::path controls_file(bool per_game);

    static std::string control_title(int source) {
        static const std::array<const char*, 17> labels = {
            "A",    "B",    "X",     "Y",  "L",  "R",          "Start",       "Select",    "Up",
            "Down", "Left", "Right", "L2", "R2", "Left stick", "Right stick", "Unassigned"};
        return source >= 0 && source < int(labels.size()) ? labels[source] : "Unassigned";
    }

    // Controls rows 19-26: what each stick direction presses in systems without a stick.
    // Controls rows: 17 fast-forward, 18 its style, 19 and 20 the checkpoint buttons, then the stick directions.
    static constexpr int controls_stick_row = 21, controls_rows = controls_stick_row + 8;

    // Stick calibration belongs to the handheld: a row of the all-games list, not of one game's or the game menu's. It
    // is shown fifth, ahead of the buttons; the rows after it keep their numbers.
    static constexpr int controls_calibration_row = controls_rows, controls_calibration_place = 4;

    bool controls_has_calibration() const { return !o.game_menu && !controls_per_game; }

    int controls_count() const { return controls_rows + int(controls_has_calibration()); }

    int controls_row_at(int place) const {
        if (!controls_has_calibration() || place < controls_calibration_place) {
            return place;
        }
        return place == controls_calibration_place ? controls_calibration_row : place - 1;
    }

    // The handheld's button a row sets (0 fast-forward, 1 save, 2 load checkpoint), or -1.
    static constexpr int controls_action_of(int row) { return row == 17 ? 0 : row == 19 ? 1 : row == 20 ? 2 : -1; }

    static constexpr std::array<const char*, 8> stick_row_names = {
        "Left stick up",  "Left stick down",  "Left stick left",  "Left stick right",
        "Right stick up", "Right stick down", "Right stick left", "Right stick right"};
    void load_controls_editor();
    void open_controls(bool per_game, Page parent = Page::Settings);
    void close_controls();
    bool save_controls_editor();
    void capture_control(int source);
    std::string controls_row_name(int row);
    std::string controls_row_value(int row);
    void controls_action(int code);
    void render_shader_preview(SDL_Renderer* r, int y);
    void render_shader_carousel(SDL_Renderer* r, int y);
    void choose_shader();
    // The Game info page (game_info_screen.hpp): facts, description and the pictures kept for the selected game.
    GameFacts info_facts;
    GameAchievements info_achievements; // <player>/library/<game>/achievements.tsv, written by rgds-play
    std::vector<GalleryPicture> info_pictures;
    int info_picture = 0, info_scroll = 0, info_scroll_max = 0, info_grab = 0;
    ScrollRail info_bar; // as last drawn
    bool info_rail = false;
    Page info_return = Page::GameArtwork;
    void open_game_info(Page back);
    void game_info_key(int code);
    void game_info_touch(int x, int y);
    void game_info_step_picture(int step);
    void game_info_scroll_by(int delta);
    void game_info_top(SDL_Renderer* r, int y);
    void game_info_bottom(SDL_Renderer* r, int y);
    void game_info_achievements(SDL_Renderer* r, int at, int view_top, int view_h, int inner_x, int inner_w);
    std::string achievement_date(long long when) const;
    // The Playtime page (playtime_screen.hpp).
    PassportCursor passport;
    Uint32 passport_at = 0;
    void passport_touch(int x, int y);
    bool journal_from_passport = false;
    void open_passport();
    void passport_action(int code);
    void passport_top(SDL_Renderer* r, int y);
    void passport_bottom(SDL_Renderer* r, int y);
    void playtime_top(SDL_Renderer* r, int y);
    void playtime_bottom(SDL_Renderer* r, int y);
    // Settings > Power > Battery health (battery_screen.hpp); battery_refresh reads the gauge and the history.
    BatteryReport battery;
    Uint32 battery_read_at = 0;
    void open_battery_health();
    void battery_refresh();
    // Library > Starting games (start_screen.hpp)
    int start_choice = 0;        // the launch under way: 0 as the settings say, 1 continue its checkpoint, 2 start over
    int pending_start = 0;       // the answer the start question gave, for the launch it asked about
    bool start_plain = false;    // this launch uses no updates and mods (a 3DS game that stopped at once with them)
    bool start_together = false; // a launch by invitation: no question
    std::string picker_note;     // a picker's sentence on the upper screen, set after show_picker
    void start_note_top(SDL_Renderer* r, int y);

    int global_start() const { return !preferences.auto_load ? 2 : preferences.ask_start ? 1 : 0; }

    int start_mode(const std::string& system) const;
    std::string start_name(int mode) const;
    std::vector<std::string> start_systems() const;
    void open_starting_games();
    void starting_games_action(int code);
    bool ask_how_to_start(bool from_home);
    std::string battery_status_line();
    void battery_top(SDL_Renderer* r, int y);
    void battery_bottom(SDL_Renderer* r, int y);
    StickCalibration sticks;
    fs::path stick_file() const;
    void open_stick_calibration();
    void read_sticks();
    void apply_stick_calibration();
    void stick_tick();
    void store_sticks(const rgds_stick_cal& next, int chosen, const char* done);
    void stick_action(int code);
    void stick_row(SDL_Renderer* r, int y, int i);
    SettingsIcon stick_row_icon(int i) const;
    void stick_top(SDL_Renderer* r, int y);
    std::string playtime_days(int days);
    // An anti-aliased ring piece (start/amount in turns, clockwise from the top), cached as a texture.
    void smooth_arc(SDL_Renderer* r, int cx, int cy, int radius, int thickness, double start, double amount, Color ink,
                    int alpha = 255, bool round_caps = true);
    std::map<std::tuple<SDL_Renderer*, int, int, int, int, bool>, SDL_Texture*> arc_textures;
    Page artwork_return = Page::GameOptions;
    std::string artwork_match;
    std::map<std::string, std::string> artwork_result;
    void open_game_artwork(Page back = Page::GameOptions);
    bool save_artwork_match(const std::string& title);
    void review_artwork();
    void game_artwork_action();

    void open_achievements() {
        settings.section = 2;
        settings.library_rows = library_row_count();
        settings.remember(Page::LibraryOptions, library_row_count() - 1);
        settings.page = Page::Achievements;
        settings.focus = 0;
        service_notice.clear();
        // Read now: the service poll may not have run yet (a deep link right after boot).
        achievements_user = fields(o.data / "achievements/account.ini")["user"];
        dirty = true;
    }

    void achievements_action(int code);

    // Screenshots and the Album (album_screen.hpp).
    struct AlbumShot {
        std::string path, key, title, system, date;
    };

    std::vector<AlbumShot> album;
    pid_t album_child = -1;
    std::string album_task;
    bool album_viewing = false, shot_requested = false;
    bool album_view_pending = false; // a View asked for while another screenshots.py command ran: album_poll starts it
    bool album_from_journal = false; // Back from the Album returns to the Journal, not Home
    Uint32 shutter_at = 0, launcher_menu_at = 0;
    bool launcher_menu_held = false, launcher_menu_chorded = false, launcher_r_held = false;
    fs::path album_root() const;
    void load_album();
    void open_album();
    bool album_helper(const std::vector<std::string>& command, const std::string& tag);
    void album_poll();
    void take_launcher_screenshot();
    void service_launcher_screenshot();
    bool shutter_active() const;
    void shutter_overlay(SDL_Renderer* r);
    bool album_chord(const SDL_Event& e, bool menu_button);
    std::string album_time(const AlbumShot& shot) const;
    std::string album_date(const AlbumShot& shot) const;
    fs::path album_thumb(const AlbumShot& shot) const;
    const char* album_group(int row) const;
    void album_action(int code);
    void album_view();
    void album_delete();
    void album_more();
    void album_screens();
    void album_top(SDL_Renderer* r, int y);
    void album_row(SDL_Renderer* r, int y, int i);
    void album_warm();
    // The play journal (journal_screen.hpp): the summary's sittings by day, the year's recap first in Dec/Jan.
    std::vector<std::string> journal_captions; // per row: the day it starts, empty when it carries on the day above
    void open_journal();
    int journal_count() const;
    bool journal_recap_row(int row) const;
    const JournalEntryT<Game>* journal_entry(int row) const;
    std::string journal_month(long long when, bool with_year) const;
    std::string journal_day(long long when) const;
    std::string journal_since(const JournalEntryT<Game>& entry) const;
    std::string journal_detail(const JournalEntryT<Game>& entry) const;
    void journal_refresh();
    const char* journal_group(int row) const;
    int journal_day_step(int delta) const;
    void journal_action(int code);
    void journal_open_photo(const std::string& thumb);
    void journal_row(SDL_Renderer* r, int y, int i);
    void journal_recap_top(SDL_Renderer* r, int y);
    void journal_top(SDL_Renderer* r, int y);
    void journal_warm();

    struct LeftOff {
        Game game;
        bool shown = false;
        std::string title, when, detail;
        fs::path frame; // last-frame.bmp when it belongs to the checkpoint the game starts on
    };

    LeftOff left_off; // "Where you left off" for the game being launched (prepare_left_off)
    void prepare_left_off(const Game& game, const std::string& core);
    std::string left_off_note() const;
    void left_off_card(SDL_Renderer* r, int y);

    // Files (files_screen.hpp, runtime/files.py).
    struct FileRow {
        std::string name;
        bool dir = false;
        uintmax_t size = 0;
        std::time_t mtime = 0;
        std::string download_path; // A server can identify a game independently of the name shown in Files.
    };

    struct FilesRoot {
        std::string name;
        fs::path path;
        std::string source, kind; // a network place's id in network/sources.ini ("+": none added yet)
        FilesRoot() = default;

        FilesRoot(std::string name, fs::path path, std::string source = "", std::string kind = "")
            : name(std::move(name)), path(std::move(path)), source(std::move(source)), kind(std::move(kind)) {}
    };

    // Adding a network place, one step at a time (files_setup_next).
    struct FilesSetup {
        enum Step {
            None,
            Finding,
            Choosing,
            Host,
            User,
            Password,
            Key,
            Shares,
            Share,
            Path,
            Adding,
            Testing
        };

        Step step = None;
        std::string kind, name, host, port, user, password, share, path, key, added;
    };

    FilesSetup files_setup;
    std::string files_remote, files_list_error, files_select_after, files_net_task, files_clip_source,
        files_transfer_serial;
    fs::path files_net_out;
    std::vector<std::string> files_clip_remote;
    std::vector<std::vector<std::string>> files_found;
    std::map<std::string, std::string> files_transfer;
    pid_t files_net_child = -1, files_queue_child = -1;
    bool files_loading = false, files_net_waiting = false, files_queue_answered = false;
    Uint32 files_transfer_at = 0;
    bool files_remote_root() const;
    bool files_romm_folders() const;
    fs::path files_root_named(const std::string& name) const;
    void files_open_root(int index);
    void files_remote_enter(const std::string& relative, const std::string& select = "");
    std::vector<std::vector<std::string>> files_answer(const fs::path& path, std::string& error);
    void files_net_run(std::vector<std::string> command, const std::string& task, const std::string& input = "");
    void files_net_done();
    std::vector<std::string> files_remote_selection() const;
    void files_queue(const std::string& source, const std::vector<std::string>& paths, const std::string& to);
    void files_remote_more();
    void files_setup_begin();
    void files_setup_next();
    void files_show_place(const std::string& source);
    bool files_transfer_strip(SDL_Renderer* r, int y);
    // The desktop-style lower screen: path bar, places sidebar, columns (files_bottom).
    int files_sort = 0; // 0 name, 1 size, 2 modified; folders always first
    bool files_sort_down = false;
    uintmax_t files_free = 0;
    std::vector<std::pair<SDL_Rect, int>> files_crumbs; // the path bar's parts as drawn, and their depth
    void files_bottom(SDL_Renderer* r, int y);
    void files_path_bar(SDL_Renderer* r, int y);
    void files_sidebar(SDL_Renderer* r, int y);
    int files_place_top(int index) const;
    bool files_touch(int x, int y);
    void files_go_up(bool leave);
    void files_jump(int depth);
    void files_sort_rows();
    void files_set_sort(int column, bool title = true);
    int files_tapped = -1; // the row the last tap chose: a tap on it again opens it
    std::string files_kind(const FileRow& row, const Game* game) const;
    SettingsIcon files_place_icon(const FilesRoot& root) const;
    std::vector<FilesRoot> files_roots;
    int files_root = 0;
    fs::path files_dir, files_edit_target, files_peeked, files_peek_wanted;
    std::vector<FileRow> files_rows;
    std::set<std::string> files_marked;
    std::map<std::string, std::string> files_memory; // each folder's selected name, for coming back to it
    std::vector<fs::path> files_clip;
    bool files_clip_move = false, files_peek_picture = false, files_library_changed = false;
    pid_t files_child = -1, files_peek_child = -1;
    std::string files_task, files_edit_seed;
    std::vector<std::string> files_command, files_peek_lines;
    std::map<std::string, std::string> files_progress;
    Uint32 files_poll_at = 0;
    void files_setup_roots();
    void open_files();
    bool files_at_root() const;
    void files_enter(const fs::path& dir, const std::string& select = "");
    void files_load(const std::string& select = "");
    const FileRow* files_focused() const;
    std::vector<fs::path> files_selection() const;
    const Game* files_game(const fs::path& path) const;
    static std::string files_size(uintmax_t bytes);
    void files_action(int code);
    void files_more();
    void files_edited(bool commit);
    void files_run(std::vector<std::string> command, const std::string& task, bool confirmed = false);
    void files_poll(Uint32 now);
    void files_peek_request();
    void files_peek_read();
    std::string files_place() const;
    void files_top(SDL_Renderer* r, int y);
    SettingsIcon files_icon(const std::string& name) const;
    SettingsIcon files_row_icon(int index) const;
    void files_row(SDL_Renderer* r, int y, int i);
    void files_warm();
    // Photo mode (photo_screen.hpp). A stitched screenshot is two pages, [0] its upper screen and [1] its lower one,
    // saved back as one stitched picture; a one-screen shot is page 0 only.
    std::array<photo::Editor, 2> photo_editors;

    photo::Editor& photo_editor() { return photo_editors[size_t(photo_page)]; }

    std::unique_ptr<play::Font> photo_font;
    // Textures per panel: slot 0 and 1 the pages, 2 the picture a lens, frame or undo fades away from.
    std::map<std::pair<SDL_Renderer*, int>, SDL_Texture*> photo_textures;
    std::map<std::pair<SDL_Renderer*, int>, uint32_t> photo_uploaded;
    std::array<uint32_t, 3> photo_versions{};
    uint32_t photo_version = 0; // bumped on every change: the page's own version follows it
    AlbumShot photo_shot;
    std::string photo_saved_key;
    bool photo_lower = false, album_view_then_photo = false, photo_pen_down = false, photo_cursor_shown = false,
         photo_touch_drawing = false;
    int photo_cursor_x = 320, photo_cursor_y = 240, photo_page = 0, photo_pages = 1;
    // Buttons: the D-pad walks the option strip (photo_slot) until Up or A takes it onto the picture (photo_on_desk),
    // where it moves the cursor; B comes back. photo_buttons shows the highlight and hints once a button was used.
    int photo_slot = 0, photo_slot_from = 0;
    Uint32 photo_slot_at = 0;
    bool photo_on_desk = false, photo_buttons = false;
    void photo_move_slot(int delta);
    void photo_sync_slot();
    // Motion: when each piece began (0 = idle) and what it moves from.
    Uint32 photo_open_at = 0, photo_tool_at = 0, photo_page_at = 0, photo_fade_at = 0, photo_save_at = 0,
           photo_pop_at = 0, photo_trail_at = 0;
    int photo_tool_from = 0, photo_page_from = 0, photo_fade_page = 0, photo_pop_stamp = 0, photo_pop_size = 0,
        photo_pop_page = 0;
    double photo_pop_x = 0, photo_pop_y = 0;
    std::vector<uint32_t> photo_fade_px;

    struct PhotoSpark {
        float x, y, vx, vy, gravity, size;
        Uint32 at, life;
        Color colour;
        int page;
    };

    std::vector<PhotoSpark> photo_sparks;
    void open_photo(bool lower = false);
    void photo_begin();
    void photo_close();
    void photo_leave();
    void photo_save();
    bool photo_edited() const;
    bool photo_animating() const;
    void photo_tick(); // the run loop, every frame on Page::Photo: keeps motion drawing, ends the save
    bool photo_point(int x, int y, double& px, double& py) const;
    int photo_option_count() const;
    void photo_strip_press(int x);
    void photo_step(int delta);
    void photo_action(int code);
    void photo_pointer(int x, int y, int phase);
    void photo_set_tool(int tool);
    void photo_set_page(int page);
    void photo_fade_from_here();
    void photo_burst(double px, double py, int count, bool rainbow, Color colour);
    void photo_stamp_at(double px, double py);
    SDL_Texture* photo_texture(SDL_Renderer* r, int slot);
    void photo_picture(SDL_Renderer* r, int page, const SDL_Rect& to, bool fade);
    void photo_effects(SDL_Renderer* r, const SDL_Rect& desk, int page, Uint32 now);
    void photo_top(SDL_Renderer* r, int y);
    void photo_bottom(SDL_Renderer* r, int y);
    // Game menu > Rewind (rewind_menu.hpp): the engine's moments on the player's own Rewind screen.
    play::RewindScreen rewind_screen;
    play::MomentList rewind_moments;
    play::Words rewind_words;
    // Each moment's picture as a texture, made once when its card first shows (per renderer: one window a panel).
    std::map<std::pair<SDL_Renderer*, uint64_t>, SDL_Texture*> rewind_textures; // per moment and drawn size
    bool rewind_opening = false, rewind_open_ = false, rewind_discard = false;
    std::string rewind_final; // the request to send once the menu is free

    bool rewind_available() const {
        return rewind_tile_shown() && (experimental_game() || active_engine() == play_core);
    }

    // The game menu's Rewind tile: gone for a game that keeps no moments (Flash, ScummVM, Game & Watch:
    // play_options.NO_CHECKPOINTS; the 3DS and PS2 engines), Resume and Screenshot then sharing the top row.
    bool rewind_tile_shown() const {
        if (!o.game_menu || model.games.empty()) {
            return true;
        }
        // Settings > Library > Rewind is off: the engine keeps no moments (Save and Load stay: checkpoints_shown)
        return preferences.rewind && checkpoints_shown() && play_system() != "3ds" && play_system() != "ps2";
    }

    // Games that keep mid-game checkpoints at all: Save, Load and (with Settings > Library > Rewind on) Rewind.
    bool checkpoints_shown() const {
        if (!o.game_menu || model.games.empty()) {
            return true;
        }
        // a 3DS game on its Pocket Native build: no states at all (runtime/pocket_native.py)
        if (const char* none = std::getenv("RGDS_NO_CHECKPOINTS"); none && std::string(none) == "1") {
            return false;
        }
        const std::string& system = model.games[0].system;
        return system != "flash" && system != "scummvm" && system != "gw" && system != "easyrpg" && system != "mkxpz" &&
               system != "switch";
    }

    // The game menu's Save and Load checkpoint tiles: gone for the same games (they would only say the game has
    // none), a short note with an icon in their place (save_slots_note); a local-wireless session's tiles stay.
    bool save_tiles_shown() const { return checkpoints_shown() || net_session_live(); }

    // What that note says under "No mid-game saves": what to do instead.
    std::string save_slots_note() const {
        const std::string system = model.games.empty() ? "" : model.games[0].system;
        return system == "flash" ? "Return home pauses it for later"
               : system == "ps2" || system == "scummvm" || system == "3ds" || system == "easyrpg" ||
                       system == "mkxpz" || system == "switch"
                   ? "Save from the game's own menu"
                   : "Each game starts fresh";
    }

    // The game menu's Manual tile (docs/MANUALS.md#how-it-works, DS reading mode): a DS game DSCore plays that has a
    // manual, and always while its manual is open, so there is a way back. The bridge marks an open one beside the
    // control file.
    bool manual_reading_open() const {
        std::error_code error;
        return fs::exists(o.data / "session/emulator.control.manual", error);
    }

    bool manual_tile_shown() {
        return o.game_menu && !model.games.empty() && active_engine() == dscore_core &&
               (manual_reading_open() || game_manual(0));
    }

    // The Companion tile (docs/COMPANION.md#ds-games): the bridge leaves a marker beside the control file while a DS
    // game that has one runs, and writes "open" in it while it is on the lower panel.
    bool companion_open() const {
        std::ifstream in(o.data / "session/emulator.control.companion");
        std::string state;
        return in >> state && state == "open";
    }

    bool companion_tile_shown() {
        std::error_code error;
        return o.game_menu && !model.games.empty() && active_engine() == dscore_core &&
               fs::exists(o.data / "session/emulator.control.companion", error);
    }

    // The game menu's bottom row, left to right: Game switcher, Cheats and, where the game has them, Companion, Manual.
    std::vector<int> quick_bottom_row() {
        std::vector<int> row{10, 11};
        if (companion_tile_shown()) {
            row.push_back(15);
        }
        if (manual_tile_shown()) {
            row.push_back(14);
        }
        return row;
    }

    void open_rewind();
    void rewind_poll();
    void rewind_action(int code);
    void rewind_pointer(int x, int y, int phase);
    void rewind_drop_textures();
    void rewind_leave();
    void rewind_tidy();
    SDL_Texture* rewind_texture(SDL_Renderer* r, uint32_t id, int w, int h);
    void rewind_picture(SDL_Renderer* r, uint32_t id, const play::Box& box);
    void rewind_top(SDL_Renderer* r, int y);
    void rewind_bottom(SDL_Renderer* r, int y);
    // Album > Send to phone (runtime/album_share.py): a read-only page with every picture, while the sheet is open.
    pid_t album_share_child = -1;
    bool album_sharing = false;
    std::map<std::string, std::string> album_share_status;
    std::vector<std::string> album_share_qr;
    std::string album_share_token;
    Uint32 album_share_poll_at = 0;
    void album_share_start();
    bool album_view_then_chat = false;
    void album_to_pictochat();
    void album_share_stop();
    void album_share_poll(Uint32 now);
    void album_share_top(SDL_Renderer* r, int y);
    void draw_qr(SDL_Renderer* r, const std::vector<std::string>& rows, int bx, int by, int box);

    void open_scraper() {
        settings.section = 2;
        settings.page = Page::Scraper;
        settings.focus = 0;
        if (worker <= 0) {
            start_worker("status");
        }
        service_loaded = true;
        dirty = true;
    }

    void begin_edit(int field);
    void finish_edit(bool commit);
    void move_edit_cursor(int direction);
    void insert_text(const std::string& value);
    void erase_character();
    void delete_character();
    void scraper_action();
    bool brightness_drag = false, volume_drag = false;
    int unmuted_volume = 25;
    Uint32 volume_toast = 0;

    struct Input {
        Uint32 time;
        SDL_Event event;
    };

    std::vector<Input> inputs;
    size_t next_input = 0;
    std::vector<Surface> surfaces;
    std::vector<SDL_Joystick*> joysticks;
    InputWake input_wake;

    // An idle menu sleeps until input arrives; only held controls, pending
    // hardware writes and timed UI keep a short cadence.
    // Nothing is loading, waiting or held, so a scripted preview would only sit there (--until-idle). What moves or
    // still has to be drawn is the loop's to say.
    bool at_rest() const;
    bool still_reading() const; // a list, a picture or a helper's answer is on its way

    int idle_wait_ms(Uint32 now) {
        // The port runner's menu requests arrive by file; the info screen's touches and fades want more.
        if (o.port_menu && port_idle) {
            return port_info_shown() && (pointer_down || port_held != PortItem::None || port_dragging ||
                                         now - port_touched_at < 17000 || now - port_note_at < 1800)
                       ? 16
                       : 60;
        }
        if (!input_wake.available()) {
            return touchscreen.available() || volume_keys.available() ? 8 : 50;
        }
        if (hold.active() || volume_keys.holding() || power_key.holding() || pointer_down || carousel.dragging ||
            volume_drag || brightness_drag || touch_tail) {
            return 8;
        }
        int wait = 250;
        if (!library_ready || settings.page == Page::Microphone) {
            wait = 16;
        }
        if (system.volume_pending() || system.brightness_pending() || volume_unsaved || brightness_unsaved) {
            wait = std::min(wait, 20);
        }
        if (worker > 0 || launching) {
            wait = std::min(wait, 50);
        }
        if (addon_reader.pending()) {
            wait = std::min(wait, 16);
        }
        if (artwork_busy() && preferences.animations) {
            wait = std::min(wait, 55);
        }
        if (volume_toast) {
            wait = std::min(wait, std::max(1, int(volume_toast - now)));
        }
        if (hardware.charging) {
            wait = std::min(wait, int(420 - now % 420) + 1);
        }
        return wait;
    }

    bool wait_event(SDL_Event* event, int timeout) {
        return wait_ui_event(s, event, timeout,
                             !joysticks.empty() || touchscreen.available() || volume_keys.available(), &input_wake);
    }

    bool quit = false, probe, dirty = true, system_exit_ack = false;
    std::string status = "READY", last_input = "WAITING FOR INPUT";
    std::string top_name, bottom_name;
    int touch_x = -1, touch_y = -1;
    Uint32 last_axis = 0;
    Uint32 theme_poll = 0, theme_changed = 0;
    bool theme_pending = false;
    std::map<fs::path, std::optional<std::string>> theme_source;
    std::map<fs::path, std::optional<std::string>> read_theme_source();
    // The selected light/dark palette with the optional DS favourite colour.
    void select_theme();
    void update_world_grades();
    // The clock the menus keep and the rest of the DS profile (ds_profile.hpp, members in ds_profile_ui.hpp).
    DayLight day_light_applied;
    Uint32 day_light_checked = 0;
    std::tm clock_now() const;
    DayLight current_day_light() const;
    void day_light_tick(Uint32 now);
    DsBirthday ds_birthday() const;
    bool birthday_today() const;
    void save_ds_birthday(const Profile& profile, DsBirthday birthday);
    int ds_language() const; // whoever is playing: the language a game without its own starts in
    std::string ds_language_text(const Profile& profile) const;
    void choose_ds_language(const Profile& profile);
    std::string birthday_text(DsBirthday birthday) const;
    std::string month_name(int month) const; // 1-12, in the menus' language
    void reload_themes();
    // Saves the appearance preferences. Success says nothing (the row shows it); only a failure gets a status.
    void remember_appearance(bool announce = true);
    // Theme & display uses the shared settings list, four roomy rows per
    // screen: 0 colour mode, 1 accent colour, 2 high contrast, 3 typeface,
    // 4 icon style, 5 screen brightness, 6 animations, 7 touch indicator.
    // The two-choice rows show both options in place (tap a side, Left/Right,
    // or A to swap).
    using SegmentNames = std::array<const char*, 2>;
    static constexpr SegmentNames mode_names{"Light", "Dark"}, typeface_names{"DS rounded", "Pixel classic"};
    SDL_Rect segment_bounds(int index, int option);
    void segment_row(SDL_Renderer* r, int y, int index, const std::string& title, bool second);

    // Inline choice rows: two or three options in a sliding segmented control instead of a picker sheet or a text
    // value that swaps on press. Spec, drawing, hit boxes, keys and touch all come from the same table so a new
    // choice is one entry in choice_spec() and one in choose_choice().
    struct ChoiceSpec {
        std::vector<std::string> names;
        int value = 0;
    };

    std::optional<ChoiceSpec> choice_spec(Page page, int row);
    void choose_choice(Page page, int row, int option);
    bool step_choice(int code);
    SDL_Rect choice_bounds(int index, const std::vector<std::string>& names, int option);
    void choice_row(SDL_Renderer* r, int y, int index, const std::string& title, const ChoiceSpec& spec);
    void appearance_row(SDL_Renderer* r, int y, int i);

    static std::string accent_name(int index) {
        return index >= 0 && index < int(ds_colours.size()) ? ds_colours[size_t(index)].name : "Classic";
    }

    void accent_swatch(SDL_Renderer* r, int cx, int cy, int radius, Color fill);
    // Off, an open share that appears in Finder/Explorer like a NAS, or the
    // previous one-time password login. Both shares are advertised by name.
    void show_sharing_picker();
    // Theme & display > Accent colour: the DSi profile's 4x4 favourite-colour
    // grid. Tiles show the original DS colour and its name (never colour
    // alone); the interface uses the contrast-adjusted variant. Focus 0-15 are
    // tiles, 16 Classic blue, 17 High contrast.
    static constexpr int colour_grid_x = 28, colour_grid_y = 102, colour_tile_w = 137, colour_tile_h = 56,
                         colour_gap = 12, colour_row_pitch = 66;
    void open_colours();
    SDL_Rect colour_tile(int index) const;
    SDL_Rect colour_option(int index) const;
    void choose_colour(int index);
    void colours_action(int code);
    void colours_touch(int x, int y);

    // Pick whichever of white or near-black reads better on a raw DS colour.
    static Color tile_ink(Color fill) {
        const Color white{255, 255, 255}, ink{18, 24, 30};
        return contrast_ratio(white, fill) >= contrast_ratio(ink, fill) ? white : ink;
    }
    // ---- Profiles (profiles_screen.hpp)
    enum class ProfileChoice {
        Kind,
        Picture,
        Colour,
        Age,
        Month,
        Day
    };
    int birthday_month_choice = 1; // the month picked before the day (ProfileChoice::Day)
    static constexpr int profile_row_switch = -1, profile_row_add = -2, profile_row_ask = -3;
    ProfileStore profiles;
    ProfileChoice profile_choice = ProfileChoice::Kind;
    std::string profile_editing;
    Page picker_return = Page::Library;
    bool picker_at_boot = false, boot_lock = false, look_follows_player = false, new_profile_restricted = false,
         new_profile_simple = false, kind_editing = false, profile_removing = false, new_profile_flow = false,
         visibility_loading = false, visibility_changed = false, profile_erasing = false,
         profile_remove_backup = false; // the Back up first switch on the removal question
    VisibilityRules active_rules, games_rules;
    CatalogReader visibility_reader, games_reader;
    std::vector<Game> catalog_games; // before the rules; all_games is what this player sees
    std::vector<std::string> catalog_listed;

    struct GamesRow {
        int entry; // in games_entries, or -1 for a shelf's own row
        std::string shelf;
    };

    std::vector<CatalogReader::Entry> games_entries;
    std::vector<GamesRow> games_rows;
    std::string games_shelf, games_query, games_system; // the search and the one system the list is narrowed to
    int games_tab = 0, games_focus = 0;
    static constexpr std::array<int, 3> games_pill_x = {212, 332, 476}; // Search, System, Showing; ending at 616
    enum class PinPurpose {
        Enter,
        Unlock,
        Set,
        Confirm
    };
    PinPurpose pin_purpose = PinPurpose::Unlock;
    std::string pin_digits, pin_first, pin_expected, pin_message, pin_owner_id;
    int pin_profile = 0, pin_target_focus = 0;
    Page pin_target_page = Page::Library, last_open_page = Page::Library;
    bool settings_unlocked = false; // the owner's PIN was given: open until the player is back at the games
    Uint32 pin_ticked = 0, sharing_stopped_at = 0;
    // The pad's feel: the key last pressed and when, the newest dot's pop, the shake after a wrong PIN.
    static constexpr Uint32 pin_flash_ms = 260, pin_pop_ms = 160, pin_shake_ms = 460;
    static constexpr int pin_key_radius = 34;
    int pin_flash_key = -1, pin_shake_dots = 0;
    Uint32 pin_flash_at = 0, pin_pop_at = 0, pin_shake_at = 0;
    void pin_flash(int key);
    void pin_shake();
    const Profile& active_profile() const;
    const std::string& owner_pin() const;
    bool page_open_to_kid(Page page) const;
    bool page_open_to_little_kid(Page page) const;
    // A Little kid's screen (kid_home_screen.hpp)
    std::vector<Game> kid_games;
    std::string kid_games_stamp;
    size_t kid_focus = 0;
    int kid_page_shown = 0, kid_grab_x = 0, kid_last_x = 0;
    Uint32 kid_moved_at = 0, kid_slide_at = 0, kid_pressed_at = 0, kid_last_at = 0;
    double kid_drag_dx = 0, kid_slide_from = 0, kid_velocity = 0; // the page under a finger, px and px per ms
    bool kid_dragging = false, kid_hold_fired = false, kid_swallow_release = false;
    double kid_slide_offset(Uint32 now) const;
    void kid_home_press(int x, int y);
    void kid_home_drag(int x, int y);
    SDL_Rect kid_hold_box() const;
    double kid_hold_progress(Uint32 now) const;
    void kid_hold_tick(Uint32 now);
    void kid_hold_ring(SDL_Renderer* r, int y);
    const std::vector<Game>& kid_home_games();
    void open_kid_home(bool reset);
    SDL_Rect kid_tile_box(int slot) const;
    int kid_page_count();
    void kid_move_to(size_t index, int direction);
    void kid_page_step(int direction);
    void kid_play(size_t index);
    void kid_home_action(int code);
    void kid_home_tap(int x, int y);
    void kid_home_release(int x, int y);
    void kid_cover(SDL_Renderer* r, const Game& game, SDL_Rect box, bool focused, bool urgent);
    void kid_triangle(SDL_Renderer* r, int cx, int cy, int size, int direction, Color fill);
    void kid_home_top(SDL_Renderer* r, int y);
    void kid_home_bottom(SDL_Renderer* r, int y);
    void kid_menu_action(int code);
    void kid_menu_tap(int x, int y);
    void kid_menu_choose(int choice);
    void kid_menu_top(SDL_Renderer* r, int y);
    void kid_menu_bottom(SDL_Renderer* r, int y);
    static bool section_open_to_kid(int section);
    bool kid_locked() const;
    void enforce_lock(Uint32 now);
    long pin_wait_left() const;
    void pin_note_wrong();
    void open_pin(PinPurpose purpose, const std::string& expected, bool stop_typing = false);
    void pin_cancel();
    void pin_submit();
    void pin_press(int key);
    SDL_Rect pin_key_box(int key) const;
    void pin_action(int code);
    void pin_touch(int x, int y);
    void pin_screen(SDL_Renderer* r, int y);
    void pin_top(SDL_Renderer* r, int y);
    const std::string& required_pin(int index, bool at_boot = false) const;
    void commit_profile(int index, bool authenticated = false);
    void apply_visibility();
    void keep_visible_systems();
    void poll_visibility();
    bool game_allowed(const Game& game);
    std::vector<Game> hidden_games() const;
    void set_game_override(const Profile& profile, const std::string& key, const std::string& state);
    void open_profile_games(int tab);
    void games_rows_build();
    bool games_match(const CatalogReader::Entry& entry, const std::string& query) const;
    bool games_entry_visible(const CatalogReader::Entry& entry) const;
    bool games_entry_locked(const CatalogReader::Entry& entry) const;
    bool games_entry_fits(const CatalogReader::Entry& entry) const;
    void games_refilter();
    std::pair<int, int> games_shelf_counts(const std::string& shelf) const;
    void games_set(std::map<std::string, std::string>& overrides, const CatalogReader::Entry& entry, bool show);
    void games_save(std::map<std::string, std::string> overrides);
    void games_toggle(int index);
    void set_shelf(bool show);
    void allow_shelf();
    void games_pick_system();
    void games_pick_view();
    int games_match_count(const std::string& query) const;
    void profile_games_header(SDL_Renderer* r, int y);
    void tick_box(SDL_Renderer* r, int x, int y, int size, int state, bool enabled);
    void profile_games_action(int code);
    bool profile_games_header_hit(int x, int y) const;
    void profile_games_header_tap(int x);
    void profile_games_row(SDL_Renderer* r, int y, int i);
    void profile_games_top(SDL_Renderer* r, int y);
    int game_visibility_row() const;
    void open_game_visibility();
    void profile_game_rules_action(int code);
    void profile_game_rules_row(SDL_Renderer* r, int y, int i);
    void profile_game_rules_top(SDL_Renderer* r, int y);
    void profile_edit_focus(int row);
    void profile_edit_row(SDL_Renderer* r, int y, int i);
    std::string age_limit_text(int age) const;
    void read_look();
    void apply_profile();
    bool profile_picker_wanted() const;
    bool ask_overridden_by_pin() const;
    void open_profile_picker(bool boot);
    void open_boot_screen();
    SDL_Rect profile_tile_box(int index) const;
    void draw_profile_tile(SDL_Renderer* r, const Profile& profile, int x, int y, int size);
    void kid_badge(SDL_Renderer* r, int centre, int bottom, int size);
    void chosen_tick(SDL_Renderer* r, int cx, int cy);
    void choose_profile(int index);
    void profile_picker_action(int code);
    void profile_picker_touch(int x, int y);
    void profile_picker_bottom(SDL_Renderer* r, int y);
    void profile_picker_top(SDL_Renderer* r, int y);
    void profile_card_top(SDL_Renderer* r, int y, const Profile& profile);
    void open_profiles();
    std::vector<int> profiles_rows() const;
    SDL_Rect profiles_row_box(int row) const;
    void profiles_activate(int row);
    void profiles_action(int code);
    void profiles_touch(int x, int y);
    void profiles_screen(SDL_Renderer* r, int y);
    void profiles_top(SDL_Renderer* r, int y);
    const Profile* edited_profile() const;
    std::vector<int> profile_edit_rows() const;
    void profile_edit_activate(int row);
    void profile_edit_action(int code);
    void profile_edit_top(SDL_Renderer* r, int y);
    void open_profile_choose(ProfileChoice kind);
    int profile_choice_count() const;
    SDL_Rect profile_choice_box(int index) const;
    void profile_set_colour(const Profile& profile, int colour);
    void profile_change_look(const Profile& profile, const std::function<void(Preferences&)>& change);

    std::string language_name(const std::string& id) const {
        for (const auto& item : locale.languages()) {
            if (item.first == id) {
                return item.second;
            }
        }
        return "English (US)";
    }

    void profile_set_ds_name(const Profile& profile, const std::string& name);
    void choose_profile_option(int index);
    void profile_choose_action(int code);
    void profile_choose_touch(int x, int y);
    void profile_choose_screen(SDL_Renderer* r, int y);
    void profile_choose_top(SDL_Renderer* r, int y);
    void remove_profile();
    void profile_removal_finished(bool ok);
    void erase_removed_profiles();
    void profile_erasing_finished(bool ok);
    void colours_screen(SDL_Renderer* r, int y);
    void colours_top(SDL_Renderer* r, int y);
    // Left/Right (choice 0/1) set a row's value directly; A (choice 2)
    // swaps two-choice rows, flips switches and opens the rest.
    void choose_appearance(int choice);
    void refresh_system();
    void save_preview_volume(int value);
    int confirmed_volume();
    void poll_volume();
    void flush_volume();
    void toggle_mute();
    void change_volume(int value);
    void apply_timezone();
    std::string timezone_value(const std::string& zone, int dst);
    // UTC offsets per zone, read from tzdata by switching TZ for a moment and
    // putting the chosen zone back. Only rows on screen ask, and the cache
    // empties every quarter hour so a daylight-saving change shows up.
    std::map<std::string, long> zone_offsets;
    long zone_offsets_bucket = -1;
    long zone_offset(const std::string& zone);

    static std::string offset_text(long seconds) {
        if (!seconds) {
            return "UTC";
        }
        auto minutes = std::abs(seconds) / 60;
        std::string text = std::string("UTC") + (seconds < 0 ? "-" : "+") + std::to_string(minutes / 60);
        if (minutes % 60) {
            char part[8];
            std::snprintf(part, sizeof(part), ":%02ld", minutes % 60);
            text += part;
        }
        return text;
    }

    std::string zone_time(const std::string& zone);
    std::string timezone_summary();
    std::string timezone_title();
    // The regions L and R (and the d-pad's Left and Right) jump to; empty at either end.
    std::pair<std::string, std::string> timezone_neighbours();
    void load_system_configuration();
    void save_date_format(int value);
    void save_time_format(int value);
    void save_dst(int value);
    void save_timezone();
    bool apply_control(int focus, const SystemPreferences& value);
    void poll_system_status(Uint32 now);
    void poll_control();
    void poll_brightness();
    void flush_brightness();
    void change_system(int focus, int delta, bool cycle = false);
    void reset_after_sleep();

    void restore_sleep_audio() { configure_sounds(); }

    void sleep_now(bool lid = false);
    void watch_system(Uint32 now);
    // A display controller stuck after an IOMMU read fault (one panel black, ~155,000 VOP interrupts a second):
    // checked every 2 s; two bad samples close the windows, run `rgds-run display-recover` and open them again.
    void watch_display(Uint32 now);
    Uint32 display_poll = 0;
    unsigned long long display_irqs = 0;
    int display_storms = 0;
    void watch_theme(Uint32 now);
    void restore_state();
    void save_state();

    void color(SDL_Renderer* r, const std::string& key) {
        auto c = theme.at(key);
        s.SetRenderDrawColor(r, c.r, c.g, c.b, o.game_menu && key == "background" ? 56 : 255);
    }

    void rect(SDL_Renderer* r, int x, int y, int w, int h, const std::string& key, bool outline = false) {
        color(r, key);
        SDL_Rect box{x, y, w, h};
        if (outline) {
            s.RenderDrawRect(r, &box);
        } else {
            s.RenderFillRect(r, &box);
        }
    }

    Color blend(Color a, Color b, int amount) {
        return {static_cast<unsigned char>((a.r * (100 - amount) + b.r * amount) / 100),
                static_cast<unsigned char>((a.g * (100 - amount) + b.g * amount) / 100),
                static_cast<unsigned char>((a.b * (100 - amount) + b.b * amount) / 100)};
    }

    void tint_rect(SDL_Renderer* r, int x, int y, int w, int h, Color value) {
        s.SetRenderDrawColor(r, value.r, value.g, value.b, 255);
        SDL_Rect box{x, y, w, h};
        s.RenderFillRect(r, &box);
    }

    void sheen(SDL_Renderer* r, int x, int y, int w, int h, const std::string& key, int strength = 12);
    void horizontal_sheen(SDL_Renderer* r, int x, int y, int w, int h, const std::string& key, int strength = 12);
    void triangle(SDL_Renderer* r, int x, int y, int half, int height, const std::string& key, bool down = true);
    void battery_icon(SDL_Renderer* r, int y, int x = 576);
    fs::path status_asset(const std::string& name);
    // Panels larger than the 640x480 layout (the RG DS Plus): small pictures with an @2x file use it there.
    bool large_panels = false;
    fs::path sharp_asset(const std::string& relative);
    std::string wifi_asset();

    std::string sound_asset() { return hardware.volume && hardware.volume_percent == 0 ? "muted" : "sound"; }

    // Covers are being fetched: a small spinner and the count beside the
    // brand, on every screen, until the artwork worker reports it is done.
    bool artwork_busy() const;

    int loader_phase(Uint32 now) const { return preferences.animations ? int((now / 110) % 8) : 0; }

    void artwork_loader(SDL_Renderer* r, int y, int shift = 0);
    int drawn_loader_phase = -1;

    static int pixel_scale(int size) { return std::max(1, (size + 4) / 10); }

    // Classic-text width in 6-dot cells; kana and kanji take two.
    static int pixel_cells(const std::string& value, int limit = 1000) {
        int cells = 0;
        for (auto cp : RoundedFont::codepoints(value, limit)) {
            cells += pixel_wide(cp) ? 2 : 1;
        }
        return cells;
    }

    int label_width(const std::string& source, int size, bool translate = true);
    std::string status_stamp();
    // The label y that puts this text's ink (capitals and digits) on `cy`.
    int centred_label_y(const std::string& value, int size, int cy);

    int status_label_y(const std::string& value, int size, int y) { return centred_label_y(value, size, y + 24); }

    struct WorldArea {
        const char* key;
        const char* title;
        const char* icon;
    };

    WorldArea world_area() const;

    size_t world_screen_index() const {
        constexpr size_t first = size_t(Page::GameAddons) + 1;
        static_assert(first + 11 == std::size(screen_names));
        if (playing_world()) {
            return first + 8;
        }
        if (chat_open) {
            return first + (chat.view == pictochat::View::Lobby ? 2 : chat.view == pictochat::View::Room ? 3 : 10);
        }
        if (vt.open) {
            return first + 7;
        }
        if (music_open) {
            return first + (mu.section == 1 ? 5 : mu.section == 2 ? 6 : 4);
        }
        if (settings.page == Page::Library && (home_menu || systems_menu)) {
            return first + (home_menu ? 0 : 1);
        }
        if (settings.page == Page::Album && album_viewing) {
            return first + 9;
        }
        return size_t(settings.page) < first ? size_t(settings.page) : 0;
    }

    const WorldScreen& world_screen() const { return world().screens[world_screen_index()]; }

    WorldView world_view() const;
    void page_top(SDL_Renderer* r, int y);
    bool defer_status = false;
    void status_bar(SDL_Renderer* r, int y);

    int point_size(int size) { return size == 1 ? 16 : size == 2 ? 20 : size == 3 ? 28 : 36; }

    // Classic 5x7 text as filled squares: `fill` takes each dot's rectangle and
    // `wide` each kana or kanji cell (the caller draws those from the rounded
    // font). `y` is the line box's top, as for the rounded font.
    template <class Fill, class Wide>
    void pixel_dots(const std::string& value, int x, int y, int size, int max_chars, Fill&& fill, Wide&& wide) {
        pixel_text_dots<SDL_Rect>(value, x, y, size, max_chars, fill, wide);
    }

    void text(SDL_Renderer* r, std::string value, int x, int y, int size, const std::string& key, int max_chars = 80,
              bool translate = true);
    void centered(SDL_Renderer* r, const std::string& source, int y, int size, const std::string& key, int limit = 48);
    void label(SDL_Renderer* r, const std::string& source, int x, int y, int pixels, const std::string& key,
               int width = 560, bool translate = true);
    void raw_label(SDL_Renderer* r, const std::string& value, int x, int y, int pixels, const std::string& key,
                   int width = 560);
    void raw_wrapped(SDL_Renderer* r, const std::string& value, int x, int y, int pixels, int width, int rows = 3);
    // The DSi's START frame around a selected tile: one accent body in one
    // continuous shade, the tile set into it and the word centred in the
    // space below over a soft engraved shadow.
    void start_frame(SDL_Renderer* r, int x, int row, int tile, const std::string& word, int band = 45);
    std::string category_title(size_t index);
    void category_icon(SDL_Renderer* r, size_t index, int x, int y, int size, Uint8 opacity = 255);

    void settings_footer(SDL_Renderer* r, int y);

    static const char* icon_asset(SettingsIcon symbol) {
        switch (symbol) {
        case SettingsIcon::Play:
            return "play";
        case SettingsIcon::Save:
            return "save";
        case SettingsIcon::Load:
            return "load";
        case SettingsIcon::Shader:
            return "shaders";
        case SettingsIcon::Sun:
            return "brightness";
        case SettingsIcon::Restart:
            return "restart";
        case SettingsIcon::Home:
            return "home";
        case SettingsIcon::Art:
            return "artwork";
        case SettingsIcon::Library:
            return "library";
        case SettingsIcon::Sliders:
            return "settings";
        case SettingsIcon::Cartridge:
            return "games";
        case SettingsIcon::Heart:
            return "favorites";
        case SettingsIcon::Clock:
            return "recent";
        case SettingsIcon::Display:
            return "display";
        case SettingsIcon::Power:
            return "power";
        case SettingsIcon::Volume:
            return "sound";
        case SettingsIcon::Wifi:
            return "wifi";
        case SettingsIcon::System:
            return "system";
        case SettingsIcon::Controller:
            return "controls";
        case SettingsIcon::Shutdown:
            return "shutdown";
        case SettingsIcon::Chat:
            return "pictochat";
        case SettingsIcon::Music:
            return "music";
        default:
            return nullptr;
        }
    }

    void ui_icon(SDL_Renderer* r, SettingsIcon symbol, int x, int y, int size, const std::string& key);
    // Corner radii every screen shares: cards and tiles (lists, Home, the upper card, the carousel), the icon wells
    // inside them, and controls (buttons, rows inside a sheet). A card's outline ring adds its own width.
    static constexpr int card_radius = 14, well_radius = 12, control_radius = 10;
    void settings_card(SDL_Renderer* r, int x, int y, int w, int h, bool focused = false);
    void list_row(SDL_Renderer* r, int y, int index, const std::string& title, const std::string& value = "",
                  bool enabled = true, const Color* swatch = nullptr, bool switches = true,
                  const std::string& note = "", double bar = -1);
    // The root's second line for a section: what is set inside it, read at a glance (docs/UI.md#settings).
    std::string section_summary(int section);
    void draw_toggle(SDL_Renderer* r, int x, int y, const std::string& name, bool value, bool enabled = true,
                     int word = 36);
    void list_scrollbar(SDL_Renderer* r, int y);
    void volume_row(SDL_Renderer* r, int y);
    // The vertical rail after the horizontal one: a recessed groove with a
    // pip per page, a glass window under the thumb, and a glossy thumb with
    // an engraved grip that widens while it is held.
    // The vertical rail: a quiet slot with a recessed groove down its middle
    // and a glossy thumb with an engraved grip. Nothing changes on hover;
    // dragging only adds a soft accent glow, so the thumb never jumps.
    void draw_scrollbar(SDL_Renderer* r, int x, int y, int height, int thumb, int offset, bool dragging, bool hover,
                        int width = 36);
    void round_rect(SDL_Renderer* r, int x, int y, int w, int h, int radius, const std::string& key);
    std::vector<SDL_Rect> fill_rows;   // round_rect's and alpha_round's rows, reused
    std::vector<SDL_FRect> panel_rows; // the same in panel pixels on a larger panel (fill_round_on_panel)
    rgds::RoundCorners round_corners;  // their corners as discs there (panel_scale.hpp)

    // RGDS_FRAME_LOG=FILE: one line a second of where frame time goes (ms; average and worst), for the handheld.
    struct FrameLog {
        std::FILE* file = nullptr;

        enum {
            Interval,
            Prepare,
            TopDraw,
            TopPresent,
            BottomDraw,
            BottomPresent,
            Work,
            Wait,
            Count
        };

        double sum[Count]{}, peak[Count]{}, last = 0, began = 0, loop_top = 0, waited = 0;
        int frames = 0, top_frames = 0, touches = 0, top_touches = 0;
        long copies = 0, fills = 0, lines = 0, peak_draws = 0, uploads = 0, upload_px = 0,
             targets = 0; // draw_count.hpp
        int gaps[5]{};    // frame intervals: up to 18, 34, 50, 100 ms, longer

        static double clock() {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch())
                .count();
        }

        void add(int stage, double ms) {
            sum[stage] += ms;
            peak[stage] = std::max(peak[stage], ms);
        }
    } frame_log;

    // Explicit colours (DS colour tiles) reuse the themed drawing paths.
    void fill_round(SDL_Renderer* r, int x, int y, int w, int h, int radius, Color fill);
    void label_colour(SDL_Renderer* r, const std::string& value, int x, int y, int pixels, Color ink, int width);
    void raw_label_colour(SDL_Renderer* r, const std::string& value, int x, int y, int pixels, Color ink, int width);
    void check_mark(SDL_Renderer* r, int cx, int cy, Color ink);
    // Three numbers along the bottom of a Home-style card (collections, systems, music): inset tiles, each with an
    // accent badge, the number and its caption, as Playtime's tiles. icons are SettingsIcon, or MusicGlyph when music.
    void stat_tiles(SDL_Renderer* r, int y, const std::array<std::string, 3>& values,
                    const std::array<std::string, 3>& captions, const std::array<int, 3>& icons, bool music = false);
    static std::string hours_minutes(uint64_t seconds);
    void ring(SDL_Renderer* r, int x, int y, int radius, const std::string& key);
    void icon(SDL_Renderer* r, int kind, int x, int y, const std::string& key);
    void gear(SDL_Renderer* r, int x, int y);

    void choose_browser_layout() {
        show_picker("Browser layout", {"Cartridges", "Covers", "List"}, preferences.layout, [this](int n) {
            preferences.layout = n;
            cancel_navigation();
            remember_appearance();
        });
    }

    void choose_library_view();
    void library_choice_icon(SDL_Renderer* r, int index, int x, int y, int size, const std::string& ink);

    static std::string initial_letter(const std::string& title) {
        auto first = title.find_first_not_of(" ");
        if (first == std::string::npos) {
            return "#";
        }
        unsigned char c = title[first];
        if (c >= 'a' && c <= 'z') {
            c -= 32;
        }
        return c >= 'A' && c <= 'Z' ? std::string(1, char(c)) : "#";
    }

    // The displayed title when it is already known; otherwise the file name's.
    // Opening the sheet never reads metadata for every cartridge on the card.
    std::string jump_title(size_t index);
    void jump_to_letter();
    void show_picker(std::string title, std::vector<std::string> options, int selected, std::function<void(int)> apply);
    bool open_setting_picker();
    std::string device_info_name(int row) const;
    std::string device_info_value(int row);
    double storage_used_fraction();
    double storage_bytes(int kind);
    double storage_total_bytes();
    Color storage_colour(int row);
    SDL_Rect storage_row_rect(int row, int top) const;
    void open_storage();
    void storage_action(int code);
    void storage_touch(int x, int y);
    void render_storage(SDL_Renderer* r, int y, int top, bool closing);
    void storage_top(SDL_Renderer* r, int y);
    double storage_advance(bool closing);
    bool storage_scanning();
    std::string device_info_detail(int row);
    void eject_games_card();

    void open_device_detail() {
        if (settings.focus == 2) {
            open_storage();
        } else if (settings.focus == 4) {
            eject_games_card();
        } else {
            show_detail(device_info_name(settings.focus), device_info_detail(settings.focus));
        }
    }

    void show_detail(const std::string& title, const std::string& value);

    int detail_max_scroll() const { return std::max(0, int(detail_lines.size()) - 8); }

    ScrollRail detail_bar() const;
    int detail_grab = 0;
    void scroll_detail_rail(int y);

    int picker_columns() const { return gallery_sheet() ? 2 : 1; }

    int picker_rows() const { return (int(picker_options.size()) + picker_columns() - 1) / picker_columns(); }

    int picker_visible() const { return gallery_sheet() ? 2 : std::min(8, picker_rows()); }

    int picker_stride() const {
        if (gallery_sheet()) {
            return 136;
        }
        const int pitch = world_visible() ? (world().glass ? 58 : 48) : 52;
        return std::min(pitch, 322 / std::max(1, picker_visible()));
    }

    // Jump to letter is a grid; any other list too long for the sheet scrolls, with a scrollbar.
    bool picker_scrollable() const {
        return !picker_detail && picker_title != "Jump to letter" && picker_rows() > picker_visible();
    }

    int picker_height() const { return gallery_sheet() ? 320 : picker_visible() * picker_stride(); }
    bool picker_on_rail(int x) const { return gallery_sheet() ? x >= 616 : x >= 572 && x < 604; }

    int picker_max_scroll() const;
    int picker_thumb() const;
    int picker_thumb_offset() const;
    void reveal_picker_focus();
    void scroll_picker(int position);
    void seek_picker(int y);
    int picker_first() const;
    int picker_top() const;
    void picker_action(int code);
    void picker_touch(int x, int y);
    void render_picker(SDL_Renderer* r, int y);
    void render_picker_rows(SDL_Renderer* r, int top);
    void render_picker_body(SDL_Renderer* r, int y);
    void render_picker_footer(SDL_Renderer* r, int y);
    // One back control everywhere: Settings, the in-game menu and the library
    // header share its size, rim, shadow, arrow and pressed colours.
    static constexpr int back_size = 44;

    void back_button(SDL_Renderer* r, int x, int y, bool pressed) {
        round_rect(r, x, y + 3, back_size, back_size, 12, "slot");
        int top = y + (pressed ? 2 : 0);
        round_rect(r, x, top, back_size, back_size, 12, pressed ? "accent" : "line");
        round_rect(r, x + 1, top + 1, back_size - 2, back_size - 2, 11, pressed ? "accent" : "panel");
        ui_icon(r, SettingsIcon::Back, x + back_size / 2, top + back_size / 2, 24, pressed ? "on_accent" : "accent");
    }

    void settings_header(SDL_Renderer* r, int y, const std::string& title, int width = 475, bool translate = true) {
        bool pressed = pointer_down && contact_x < 80 && contact_y < 78;
        if (world_visible() && world().breeze) {
            rect(r, 0, y, 640, 76, "panel");
            alpha_round(r, 0, y, 640, 36, 0, {255, 255, 255}, world().night ? 12 : 108);
            rect(r, 0, y + 75, 640, 2, "line");
            back_button(r, 28, y + 20, pressed);
            const auto name = translate ? locale.text(title) : title;
            const int w = std::min(width, label_width(name, 28, false));
            raw_label(r, name, width == 475 ? 320 - w / 2 : 88, centred_label_y(name, 28, y + 38), 28, "ink", w);
            if (width == 475) {
                world_icon(r, world_screen().icon, 568, y + 14, 46);
            }
            return;
        }
        if (world_visible()) {
            if (world().finish == World::Finish::Leather && !world().hide.empty()) {
                media.draw(r, world().hide, {0, y, 640, 76}, false, 255, true);
                blend_rect(r, 0, y + 75, 640, 3, {37, 12, 3}, 154);
            } else if (world().glass) {
                alpha_round(r, 0, y, 640, 76, 0, theme.at("panel"), 221);
                alpha_round(r, 0, y, 640, 34, 0, {255, 255, 255}, preferences.dark ? 14 : 85);
            } else {
                rect(r, 0, y, 640, 77, "panel");
                for (int i = 0; i < 38; ++i) {
                    rect(r, 20 + i * 16, y + 70, 8, 2, "line");
                }
            }
        }
        back_button(r, 28, y + 20, pressed);
        if (world_visible() && width == 475) {
            const auto name = translate ? locale.text(title) : title;
            const int w = std::min(width - 36, label_width(name, 26, false));
            const auto& screen = world_screen();
            if (screen.layout != ScreenLayout::Native) {
                // A small page-specific instrument in the clear end of the header. It reuses the focus clock.
                const double pop = world_pop();
                if (world().glass) {
                    const int size = 42 + int(6 * pop);
                    world_icon(r, screen.icon, 587 - size / 2, y + 39 - size / 2, size);
                } else {
                    const int direction = screen.bend < 0 ? -1 : 1;
                    for (int i = 0; i < 5; ++i) {
                        const int bar = (direction < 0 ? 4 - i : i);
                        const int height = 5 + 3 * bar + int(pop * (18 - 3 * bar));
                        rect(r, 570 + 9 * i, y + 48 - height, 6, height, bar == 4 ? "accent" : "line");
                    }
                }
            }
            if (world().finish == World::Finish::Leather && !world().hide.empty()) {
                const int left = world_view().centered ? 320 - w / 2 : 98;
                raw_label_colour(r, name, left, centred_label_y(name, 26, y + 41), 26, {44, 15, 5}, w);
                raw_label_colour(r, name, left, centred_label_y(name, 26, y + 39), 26, {255, 244, 213}, w);
            } else if (world_view().centered) {
                world_gel(r, {320 - w / 2 - 24, y + 13, w + 48, 52}, true);
                raw_label_colour(r, name, 320 - w / 2, centred_label_y(name, 26, y + 39), 26, world_gel_ink(true), w);
            } else {
                world_case(r, {88, y + 12, w + 40, 48}, false, false);
                raw_label(r, name, 108, centred_label_y(name, 26, y + 36), 26, "ink", w);
            }
            return;
        }
        label(r, title, 88, y + 25, 28, "ink", width, translate);
        rect(r, 24, y + 77, 592, 1, "line");
        rect(r, 24, y + 76, 44, 2, "accent");
    }

    void choice(SDL_Renderer* r, int x, int y, const std::string& title, bool selected, bool focused);
    void settings_top(SDL_Renderer* r, int y);

    // What the radio is doing right now, as a phone would show it: a green
    // card while connected, a spinner while connecting or scanning, a plain
    // note while off or idle, and the service's message when it failed.
    bool network_busy() const {
        return worker > 0 && (worker_action == "device.connect" || worker_action == "device.scan" ||
                              worker_action == "device.wifi-on" || worker_action == "device.wifi-off");
    }

    void network_status_card(SDL_Renderer* r, int y);

    void search_icon(SDL_Renderer* r, int x, int y, int size, const std::string& ink) {
        ring(r, x - 2, y - 2, size / 3, ink);
        color(r, ink);
        for (int w = 0; w < 2; w++) {
            s.RenderDrawLine(r, x + size / 6, y + size / 6 + w, x + size / 2, y + size / 2 + w);
        }
    }

    void keyboard_screen(SDL_Renderer* r, int y);
    void search_keyboard_top(SDL_Renderer* r, int y);
    void settings_bottom(SDL_Renderer* r, int y);
    void cart(SDL_Renderer* r, int x, int y, int width, int height, bool selected, int number);
    // The clock as the user chose it: 24-hour, or 12-hour with AM/PM.
    std::string time_text(const std::tm& t) const;
    std::string clock();

    fs::path folder_for_game(const Game& game) { return library_cache.folder(game); }

    fs::path item_folder(size_t index) { return folder_for_game(model.games[index]); }

    // Beside item_folder (artwork, what is known about the game): what this player did with it.
    fs::path player_item_folder(size_t index) { return library_cache.player_folder(model.games[index]); }

    std::string game_title(size_t index);
    void warm_icon(SDL_Renderer* r, const Game& game);

    void warm_icon(SDL_Renderer* r, size_t index) { warm_icon(r, model.games[index]); }

    // The same icon, read and decoded by the loader thread; it appears on the
    // frame after it arrives, so browsing never waits on the card.
    void request_icon(SDL_Renderer* r, const Game& game);
    void prepare_render_assets();
    // Covers near the selection load in the background, nearest first; cached
    // misses are remembered too, so missing artwork is never asked for twice.
    void prepare_next_cover();
    void watch_library_assets(Uint32 now);
    void pattern(SDL_Renderer* r, int y, int height, bool lower = false);
    void game_icon(SDL_Renderer* r, const Game& game, int x, int y, int size, size_t index = 0);
    void game_icon(SDL_Renderer* r, size_t index, int x, int y, int size);
    bool cover_art(SDL_Renderer* r, const fs::path& path, SDL_Rect box, bool selected);
    void wrapped(SDL_Renderer* r, const std::string& source, int x, int y, int pixels, int width, int rows = 3,
                 bool translate = true);

    fs::path asset_path(const std::string& name) const {
        return (o.app.empty() ? fs::path(".") : o.app) / "assets" / name;
    }

    // The tile is drawn from the bitmap rendered at the nearest size above.
    static const char* mark_asset(int size) {
        return size <= 24    ? "brand/mark-24.bmp"
               : size <= 48  ? "brand/mark-48.bmp"
               : size <= 120 ? "brand/mark-120.bmp"
                             : "brand/mark-144.bmp";
    }

    // Powering off or restarting: both screens fade to the background, the
    // mark sits on the upper one inside a turning ring, and nothing accepts
    // input until the system takes over. A failed request lifts the veil.
    Uint32 shutdown_at = 0;
    std::string shutdown_kind;

    bool shutting_down() const { return shutdown_at != 0; }

    void begin_shutdown(const std::string& kind) {
        shutdown_at = s.GetTicks();
        shutdown_kind = kind;
        cancel_navigation();
        picker_open = false;
        micro_until = shutdown_at + 600;
        dirty = true;
    }

    void shutdown_overlay(SDL_Renderer* r, int y, bool upper);
    // The OS's indeterminate loader (the restart and power-off screen's): a quiet track, an accent arc going round
    void busy_ring(SDL_Renderer* r, int cx, int cy, int radius, int weight, int alpha = 255, bool track = true);
    void brand(SDL_Renderer* r, int x, int y, int size);
    bool boot_animating(Uint32) const;

    double boot_phase() const { return preferences.animations ? ((s.GetTicks() - boot_scene_at) % 2400) / 2400.0 : 0; }

    void boot_caption(SDL_Renderer* r, const std::string& value, int y, int pixels, const std::string& key);
    void boot_emblem(SDL_Renderer* r, int y);
    void boot_wordmark(SDL_Renderer* r, int y, int);
    void boot_scene(SDL_Renderer* r, int y);
    void boot_top(SDL_Renderer* r, int y);

    // Setup (welcome_screen.hpp). Items are found by id: a step's own from 0, the footer's from welcome_back.
    enum WelcomeStep {
        WelcomeLanguage,
        WelcomeImport,
        WelcomeColour,
        WelcomeName,
        WelcomeHome,
        WelcomeLibrary,
        WelcomeTime,
        WelcomeWifi,
        WelcomeGames,
        WelcomeDone
    };

    static constexpr int welcome_steps = 10, welcome_back = 100, welcome_next = 101, welcome_skip = 102,
                         welcome_mode = 20, welcome_layout = 0, welcome_ground = 10, welcome_motion = 20,
                         welcome_face = 30, welcome_clock = 10;

    struct WelcomeItem {
        int id;
        SDL_Rect box;
    };

    bool welcome_active = false, welcome_fresh = false, welcome_detour = false;
    bool welcome_import_focused = false; // the focus went to Bring them over once the scan found something
    bool welcome_import_pending = false; // the scan waits for the worker another job holds (the first library index)
    bool welcome_import_rescan = false;  // games may have come over, and the library index may have given way
    unsigned welcome_preset = 0;         // steps RG DS Flasher's Set up answered (flasher-setup.ini), by bit
    int welcome_step = 0, welcome_focus = welcome_next;
    Page welcome_return = Page::Library;
    bool welcome_needed();
    void welcome_save(bool done);
    void open_welcome();
    void welcome_begin();
    void welcome_enter(int step, ViewTravel route = ViewTravel::Forward);
    void welcome_finish();
    void welcome_detour_end();
    void welcome_language_defaults();
    void welcome_apply_preset();
    // Coming from another system (runtime/migrate.py): found by a scan when setup opens, shown only then.
    void welcome_import_scan();
    bool welcome_import_shown();
    void welcome_import_poll();
    void welcome_import_top(SDL_Renderer* r, int y);
    void welcome_import_bottom(SDL_Renderer* r, int y);
    std::string ds_owner_name() const;
    void save_owner_name(std::string name);
    size_t welcome_game_count() const;
    std::vector<WelcomeItem> welcome_items();
    void welcome_move(int code);
    void welcome_choose_motion(int choice);
    void welcome_activate(int id);
    void welcome_action(int code);
    void welcome_touch(int x, int y);
    SDL_Rect welcome_item_box(int id);
    void welcome_focus_ring(SDL_Renderer* r, const SDL_Rect& b, int radius);
    void welcome_chip(SDL_Renderer* r, int y, int id, const std::string& text, bool selected, bool translate = true);
    void welcome_row(SDL_Renderer* r, int y, int id, SettingsIcon icon, const std::string& title,
                     const std::string& value);
    void welcome_system_icon(SDL_Renderer* r, const std::string& id, int x, int y, int size);
    void welcome_library_card(SDL_Renderer* r, int y, int id, const std::string& title, const std::string& note);
    void welcome_top_heading(SDL_Renderer* r, int y, const std::string& title, const std::string& body);
    void welcome_top(SDL_Renderer* r, int y);
    void welcome_bottom(SDL_Renderer* r, int y);
    void boot_stylus(SDL_Renderer* r, int x, int y);
    void boot_bottom(SDL_Renderer* r, int y);
    // A read-only games card breaks saves, volume and launch at once. Explain
    // the automatic check plainly instead of letting every action fail.
    void top(SDL_Renderer* r, int y);
    // Word-wrapped text centred on the screen, at most `rows` lines.
    void centered_wrapped(SDL_Renderer* r, const std::string& value, int y, int pixels, int width, int rows,
                          const std::string& key);
    // PictoChat's page on Home's top screen: what it is and whether Wi-Fi is up.
    void pictochat_top(SDL_Renderer* r, int y);
    // A heart badge for favourites, on the cover stage and on the tiles below.
    bool stage_favourite = false;
    // Things age a little (library_screen.hpp): "Last played March 2025" on a cover untouched for a year, and a
    // ribbon down the spine of the game played most.
    std::string stage_aged;
    bool stage_crowned = false;
    std::string cover_age_note(const std::string& last_played) const;
    bool game_most_played(size_t index) const;
    void spine_ribbon(SDL_Renderer* r, SDL_Rect box);
    void aged_note(SDL_Renderer* r, const std::string& note, int cx, int bottom, int width);
    bool game_loved(size_t index);
    void favourite_badge(SDL_Renderer* r, int cx, int cy, int size);
    // A small two-screens mark for games RG DS Play gives a second screen of
    // their own (a map, the team, the HUD; launcher/dual_screen.hpp).
    bool stage_dual = false;
    bool game_dual(size_t index);
    void dual_badge(SDL_Renderer* r, int cx, int cy, int size);
    // An open book for games with a scanned manual RG DS Play shows on the
    // second screen (launcher/manual_mark.hpp), on the cover's other corner.
    bool stage_manual = false;
    bool game_manual(size_t index);
    void manual_badge(SDL_Renderer* r, int cx, int cy, int size);
    // Without a cover: the cartridge's own DS icon, large and crisp on the
    // same card as covers, with its title (the only place it is not repeated).
    void icon_stage(SDL_Renderer* r, int y, const std::string& developer);
    // Translucent rounded fill without overlapping strips (blending stays even).
    void alpha_round(SDL_Renderer* r, int x, int y, int w, int h, int radius, Color fill, int alpha);
    // DSi / GammaOS-style cover stage: the box art alone, large and centred on
    // a soft shadow and a white card edge. The title already sits in the lower
    // screen's speech bubble. A new selection settles in over 190 ms.
    bool cover_stage(SDL_Renderer* r, int y, const fs::path& path);
    // A shoulder button seen from the front, as the DSi draws L and R: a flat
    // tab with small corners, whose outer top corner sweeps down in a deep
    // quarter ellipse. `right` puts the sweep on the right (R). Blended at `alpha`.
    void shoulder_fill(SDL_Renderer* r, int x, int y, int w, int h, bool right, Color fill, int alpha = 255);

    // Every button tip looks the same: the key as an accent badge with the
    // glass highlight of a DSi key, then what it does. Face buttons are round;
    // L and R are drawn like the DSi draws its shoulders: a flat tab with a
    // deep curve on the outer top corner. "L R" is two badges for either key.
    // Keys are the names printed on the handheld, so they are not translated;
    // `inverse` is the light badge for accent glass.
    struct KeyHint {
        std::string key, text;
    };

    static constexpr int key_badge_size = 22;

    static bool shoulder_key(const std::string& key) { return key == "L" || key == "R" || key == "L2" || key == "R2"; }

    int key_badge_width(const std::string& key);
    int key_badge(SDL_Renderer* r, int x, int cy, const std::string& key, bool enabled = true, bool inverse = false);
    // A key group ("A", "Start", "L R"): its badges side by side.
    int key_group(SDL_Renderer* r, int x, int cy, const std::string& keys, bool enabled = true, bool inverse = false);
    int key_hints_width(const std::vector<KeyHint>& hints, int size = 16);
    std::vector<KeyHint> photo_hints(bool compact) const; // photo_screen.hpp: what A and B do now
    // A row of tips from x (align -1), centred on x (0) or ending at x (1),
    // centred on cy; long translations step the text down to fit `limit`.
    int key_hints(SDL_Renderer* r, int x, int cy, const std::vector<KeyHint>& hints, int align = -1, int size = 16,
                  int limit = 584, const std::string& ink = "muted", bool inverse = false);
    // The DSi's note on the top screen: a panel card with an accent edge, the
    // page's icon and a title; the tip sits under it (settings_top draws it).
    // `y` places the icon and title; `screen` is the top screen's own top.
    void dsi_note(SDL_Renderer* r, int y, int screen, SettingsIcon symbol, const std::string& title);
    // The top screen's card, on the grid: 16 px under the status bar (48) and 16 px above the lower edge, 24 px
    // in from the sides. Its words are centred in it; shoulder tabs (36 px) sit inside its lower corners.
    static constexpr int top_card_y = 64, top_card_h = 400;
    // A shoulder tab in a lower corner of the top screen, flush with its
    // edge: the key badge on the outer end, where the button is, then what it does.
    void shoulder_tab(SDL_Renderer* r, int y, bool right, const std::string& key, const std::string& text);
    std::string system_row_name(int row) const;
    // What the focused row is for, on pages that explain their rows.
    std::string settings_tip(Page page);
    std::string cover_notice();
    // The line along the top screen's lower edge, after the DSi: L (Previous)
    // and R (Next) in the corners like its shoulder tabs, Y (View) beside L
    // and X (Options) beside R, and the status or the play count and time in
    // a pill centred between the two halves. When a long translation leaves
    // no room for the pill, L and R keep their badges and drop their words.
    void cover_line(SDL_Renderer* r, int y, uint64_t seconds);

    std::string caption_plays(uint64_t sessions) const { return std::to_string(sessions); }

    std::string caption_time(uint64_t seconds) const;
    // Play count and time as icon + number (language-neutral); an unplayed game shows nothing.
    int caption_width(uint64_t seconds);
    void cover_caption(SDL_Renderer* r, int x, int cy, uint64_t seconds);
    // Fixed geometry, no textures or per-frame allocations for feedback rings.
    void feedback_arc(SDL_Renderer* r, int x, int y, int radius, double start, double amount, Color ink,
                      int alpha = 255, int weight = 2);
    bool options_hold() const;

    struct TouchBloom {
        size_t pack = 0;
        int x = 0, y = 0;
        Uint32 at = 0;
        Page page = Page::Library;
        bool home = false, activity = false;
        static constexpr Uint32 lifetime = 380;
    };

    std::array<TouchBloom, 3> blooms{};
    size_t next_bloom = 0;
    int finger_x = 0, finger_y = 0, finger_start_x = 0, finger_start_y = 0;
    bool finger_dragged = false;
    void world_touch(SDL_Renderer* r, int x, int y, double phase, bool held, bool drag);
    bool touch_animating(Uint32 now) const;
    void touch_feedback(SDL_Renderer* r, int y);
    double launch_opacity(Uint32 now) const;
    void loading_overlay(SDL_Renderer* r, int y, bool lower);
    // A film starting (media_launch.hpp): the lights go down instead of a game's loader.
    const MediaEntry* film_launching() const;
    void film_loading_overlay(SDL_Renderer* r, int y, bool lower, Uint32 now);

    struct LibraryHeader {
        SDL_Rect card, back, view, options, title, search, clear;
        int category_x, category_width;
        SDL_Rect zoom{0, 0, 0, 0}; // the zoom button at the title row's end (library_zoom_screen.hpp)
    };

    LibraryHeader library_header_layout();

    static bool point_in(SDL_Rect bounds, int x, int y) {
        return x >= bounds.x && x < bounds.x + bounds.w && y >= bounds.y && y < bounds.y + bounds.h;
    }

    bool library_control_active(LibraryPress control, SDL_Rect bounds) const;
    bool update_rail_feedback(Uint32 now);
    // ---- depth, shared by every control ----
    // A DSi button over any colour: a fine darker rim, then one smooth
    // vertical shade, lighter at the top and a touch deeper at the bottom,
    // with a single bright line just inside the top edge. No band and no
    // hard edge in the middle. `press` turns the shade over, so a held
    // button looks pushed in. No shadow: callers add one.
    void glossy_pill(SDL_Renderer* r, int x, int y, int w, int h, int radius, Color base, double press = 0,
                     bool sheen = true);

    Color shadow_colour() const { return preferences.dark ? Color{0, 0, 0} : Color{24, 40, 60}; }

    // A raised control: soft shadow, then the glass body, sunk 2 px when pressed.
    void raised_pill(SDL_Renderer* r, int x, int y, int w, int h, int radius, Color fill, double press = 0,
                     bool shadow = true, bool sheen = true);
    // A footer or sheet button: a raised glass pill (accent when primary) with an
    // optional round key badge ("B", "A") and a label that sinks while pressed.
    void footer_button(SDL_Renderer* r, int x, int y, int w, const std::string& text, const std::string& badge,
                       bool primary, bool pressed, Color* tint = nullptr);

    bool footer_pressed(bool left) const {
        return pointer_down && contact_y >= 424 && (left ? contact_x < 200 : contact_x >= 440);
    }

    // A secondary button: a raised panel pill, pressed in while held.
    void secondary_button(SDL_Renderer* r, int x, int y, int w, int h, int radius, bool pressed, bool lit = false) {
        raised_pill(r, x, y, w, h, radius, theme.at(lit ? "focus" : pressed ? "focus" : "panel"), pressed ? 1 : 0);
    }

    // A recessed track: a rim, the background inside and a shadow along its top.
    void sunken_track(SDL_Renderer* r, int x, int y, int w, int h, int radius) {
        round_rect(r, x, y, w, h, radius, "line");
        round_rect(r, x + 1, y + 1, w - 2, h - 2, std::max(0, radius - 1), "background");
        alpha_round(r, x + 2, y + 2, w - 4, std::min(4, std::max(1, h - 4)), std::max(0, radius - 2), shadow_colour(),
                    preferences.dark ? 50 : 14);
    }
    // ---- updates: from the Home banner to the finished install ----
    // What the owner can do about an update. One whose download stopped (a
    // pause, a restart, Wi-Fi gone) stays offered: its part file resumes.
    enum class UpdateStage {
        None,
        Offered,
        Running,
        Paused,
        Ready
    };
    UpdateStage update_stage();

    std::string update_version() {
        const std::string offer = update_status["offer"];
        return offer.empty() ? update_status["version"] : offer;
    }

    static std::string megabytes(double bytes) {
        char text[32];
        std::snprintf(text, sizeof text, "%.1f", bytes / 1048576.0);
        return text;
    }

    // The current step's progress: bytes while downloading, then the checksum,
    // then the unpacking. The step row above the bar says which one it is, so
    // the percent always matches the megabytes beside it.
    double update_fraction();
    // Speed and time left while bytes arrive, e.g. "1.8 MB/s · About 2 min left".
    std::string update_speed();
    // The bar's shown value eases toward the reported one between status polls.
    double update_shown = 0;
    Uint32 update_shown_at = 0, glitter_frame_at = 0;
    int drawn_banner_frame = -1;
    bool glitter_was = false;
    void ease_update(Uint32 now);

    bool glitter_active() {
        return preferences.animations && settings.page == Page::Maintenance && !chat_open &&
               (update_stage() == UpdateStage::Running || update_stage() == UpdateStage::Ready);
    }

    // Home's banner sweeps a light across itself now and then: one 900 ms pass
    // every 6 s. Between passes it is a still frame and costs no redraws.
    static constexpr Uint32 banner_cycle = 6000, banner_sweep = 900;

    bool banner_shown() {
        return settings.page == Page::Library && home_menu && !chat_open && !o.game_menu &&
               update_stage() != UpdateStage::None;
    }

    int banner_frame(Uint32 now) {
        return preferences.animations && banner_shown() && now % banner_cycle < banner_sweep
                   ? int(now % banner_cycle / 33)
                   : -1;
    }

    Uint32 banner_wait(Uint32 now) { return banner_frame(now) >= 0 ? 33 : banner_cycle - now % banner_cycle; }

    static int round_inset(int row, int h, int radius) {
        double dy = row < radius ? radius - row - .5 : row >= h - radius ? row - (h - radius) + .5 : -1;
        return dy < 0 ? 0 : radius - int(std::sqrt(std::max(0.0, radius * radius - dy * dy)));
    }

    // A translucent span; callers switch the renderer to blend mode first.
    void blend_rect(SDL_Renderer* r, int x, int y, int w, int h, Color c, int alpha);
    // A DSi glint: a four-point star with soft arms and a white core.
    void sparkle(SDL_Renderer* r, int cx, int cy, int size, Color ink, int alpha);

    static uint32_t glint_hash(uint32_t v) {
        v ^= v >> 16;
        v *= 0x7feb352dU;
        v ^= v >> 15;
        v *= 0x846ca68bU;
        v ^= v >> 16;
        return v;
    }

    // Glints that come and go: each lives for its own period at a spot picked
    // afresh every cycle inside `box`, growing and fading like the DSi's
    // sparkles. Still, every other glint holds at full size.
    void glints(SDL_Renderer* r, SDL_Rect box, int count, uint32_t seed, Uint32 now, int largest, bool moving);
    // A light band sweeping over a rounded shape, slanted like a glass reflex.
    void light_sweep(SDL_Renderer* r, int x, int y, int h, int radius, int right_edge, double t, int strength);
    // The download bar after the DSi's glass: a recessed groove with tick marks
    // and a fill like a lit tube (a gradient body, slanted stripes that roll
    // forward, a gloss along the top, a travelling light and glints at the
    // leading edge). `moving` animates it; otherwise it is one still frame.
    void glitter_bar(SDL_Renderer* r, int x, int y, int w, int h, double fraction, Uint32 now, bool moving);
    // An arrow into a tray, or a check mark once the update is ready.
    // `size` is the disc's diameter; the glyph fills about 60 % of it.
    void update_glyph(SDL_Renderer* r, int cx, int cy, int size, Color ink, bool ready);
    // A white glass disc holding the glyph; while downloading, a ring around it fills.
    void update_disc(SDL_Renderer* r, int cx, int cy, int size, UpdateStage stage);
    // The hotkey: a glass key with the Y badge, white on the accent glass or
    // accent on a panel, the way the footer's primary button carries its A.
    enum class KeyLook {
        Accent,
        White,
        Panel
    };
    void hotkey_pill(SDL_Renderer* r, int x, int y, int w, int h, const std::string& text, KeyLook look,
                     bool pressed = false, const std::string& key = "Y", bool translate = true);
    std::string update_action_name(UpdateStage stage);
    // Home's notice after the DSi's balloon: an accent glass strip with the
    // release, a white key that says what Y does, glints by the disc and a
    // light that passes over it every few seconds to catch the eye.
    void update_banner(SDL_Renderer* r, int y);
    // The upper Updates screen while an update is offered, moving or ready:
    // a card with an accent glass header (the release), the four steps, the
    // bar and what Y does next.
    void update_card(SDL_Renderer* r, int y);
    // Y on Home or Updates: the shortest way to the newest build. It starts
    // (or resumes) the download, or asks to restart into a ready update.
    bool update_now();
    Page updates_return = Page::Settings; // Home, the Settings list or System: where B leaves Updates for
    void open_updates(Page from);
    // The status bar's update mark beside the brand: an accent disc while an
    // update waits, plus a small glass gauge and the percent while it
    // downloads (or sits paused). It stops short of the clock at `limit`.
    void update_status_chip(SDL_Renderer* r, int y, int limit);
    // The root row's value: the release on offer, or the percent while it downloads.
    std::string update_badge();

    void tint_colour(SDL_Renderer* r, Color value) { s.SetRenderDrawColor(r, value.r, value.g, value.b, 255); }

    // The rail's own glass shelf: a soft vertical sheen over the slot colour.
    Color rail_shelf(int row);
    // The DSi's scroll bar, edge to edge along the bottom with no gaps: an
    // arrow block flush in each corner and, between them, a recessed track
    // with one tick per item under a white glass grabber that shows the
    // ticks through it, the current one lit. One height for everything.
    void draw_rail(SDL_Renderer* r, int y, size_t count, double position, std::array<double, 3> press_state,
                   bool bubble);
    void rail_bar(SDL_Renderer* r, int y);
    // Recessed groove with one pip per item while they stay distinct, drawn
    // only between `from` and `to` (the glass window redraws its part).
    void rail_groove(SDL_Renderer* r, int y, int from, int to, size_t count, const RailGeometry& rail);
    // While the thumb is held: "12 / 62" floats above it, so a long scrub
    // always shows where it will land. Numbers only, no translation needed.
    void rail_bubble(SDL_Renderer* r, int y, int cx, double press);
    void mark_library_press(int x, int y);
    void library_header_action(SDL_Renderer* r, int y, SDL_Rect bounds, const std::string& title,
                               const std::string& button, bool enabled = true);

    // ---- the DSi column: the last game on top, the categories as wide tiles ----
    struct HomeTile {
        SDL_Rect box;
        size_t index;
        int angle = 0;

        bool contains(int x, int y) const {
            if (!angle) {
                return point_in(box, x, y);
            }
            const double a = angle * 3.141592653589793 / 180.;
            const double dx = x - box.x - box.w / 2.0, dy = y - box.y - box.h / 2.0;
            return std::abs(dx * std::cos(a) + dy * std::sin(a)) < box.w / 2.0 &&
                   std::abs(dy * std::cos(a) - dx * std::sin(a)) < box.h / 2.0;
        }
    };

    struct WorldResponse {
        int dx = 0, dy = 0, grow = 0;
        double energy = 0;
        int x = 320, y = 240;

        void move(SDL_Rect& b) const {
            b.x += dx;
            b.y += dy;
        }
    };

    WorldResponse world_response(const HomeTile* target = nullptr, bool neighbours = false) const;
    WorldResponse world_button(SDL_Rect& b) const;
    std::vector<HomeTile> world_tiles(Uint32 frame = 0) const;
    std::vector<HomeTile> arranged_tiles(const std::vector<size_t>& ids) const;
    bool arranged_move(int code);
    void arranged_home(SDL_Renderer* r, int y, const std::vector<HomeTile>& tiles);
    void menu_surface(SDL_Renderer* r, SDL_Rect b, bool focus);
    void menu_backdrop(SDL_Renderer* r, int y);
    void menu_entry(SDL_Renderer* r, SDL_Rect b, int slot, const std::string& title, bool focus, bool pressed,
                    const std::function<void(int, int, int)>& icon);

    bool paged_board() const {
        using M = World::MenuView;
        return settings.page == Page::Settings &&
               (world().menu_view == M::Timetable || world().menu_view == M::Journal);
    }

    void world_tile(SDL_Renderer* r, int y, const HomeTile& tile);
    void breeze_surface(SDL_Renderer* r, SDL_Rect b, Color face, bool selected, bool pressed);
    void world_case(SDL_Renderer* r, SDL_Rect b, bool selected, bool cartridge);
    const char* world_section(int section) const;
    const char* world_control_icon(int row) const;
    bool world_icon(SDL_Renderer* r, const std::string& name, int x, int y, int size, Uint8 opacity = 255);
    void world_gel(SDL_Renderer* r, SDL_Rect b, bool active);
    Color world_gel_ink(bool active) const;
    const char* world_symbol(SettingsIcon symbol) const;
    void world_orb(SDL_Renderer* r, int x, int y, int size, bool selected);
    double world_pop() const;

    std::vector<HomeTile> home_column_tiles() const {
        if (world_visible()) {
            return world_tiles();
        }
        // Every edge sits on a rule of the lower screen's 20 px grid (rules at 19-20, 39-40, ...).
        // Three rows of wide tiles (the last game; Games, Favourites; Recents, Settings), then the apps
        // (PictoChat, Music or Media, Album, Sound toy: those shown) as one row of equal square-ish tiles,
        // icon over name, like a dock. Their widths share the row's 600 px; the odd pixels go to the later ones.
        // The player's own tiles fill the same places in order, nine to a page; one left alone in a row of two
        // takes all of it.
        const auto list = home_page();
        static constexpr SDL_Rect places[] = {
            {20, 20, 600, 80}, {20, 120, 280, 80}, {340, 120, 280, 80}, {20, 220, 280, 80}, {340, 220, 280, 80}};
        std::vector<HomeTile> tiles;
        for (size_t i = 0; i < std::min<size_t>(list.size(), 5); i++) {
            auto box = places[i];
            if (i % 2 && i + 1 == list.size()) {
                box.w = 600;
            }
            tiles.push_back({box, list[i]});
        }
        if (list.size() <= 5) {
            return tiles;
        }
        const std::vector<size_t> apps(list.begin() + 5, list.end());
        const int count = int(apps.size()), gap = 16, room = 600 - gap * (count - 1);
        for (int i = 0, x = 20; i < count; i++) {
            const int w = room / count + (i >= count - room % count ? 1 : 0);
            tiles.push_back({{x, 320, w, 80}, apps[size_t(i)]});
            x += w + gap;
        }
        return tiles;
    }

    static constexpr SDL_Rect home_bar_chip{108, 420, 164, 48}, home_bar_left{20, 420, 80, 48},
        home_bar_right{540, 420, 80, 48}, home_bar_mark{280, 420, 80, 48};
    // Up and down walk the rows, left and right the two tiles of a row.
    int home_column_memory = -1; // the x centre of the app you last moved sideways to in the dock, else -1
    // Down from the last row walks onto the bottom bar: 0 brightness, 1 the
    // update mark (only while one is waiting), 2 the clock. -1 is the tiles.
    int home_bar_focus = -1;

    struct BreezeShortcut {
        int button;
        const char* icon;
        std::string title;
        SDL_Rect box;
    };

    std::vector<BreezeShortcut> breeze_shortcuts();
    static constexpr int breeze_side = 254;
    bool breeze_begin_canvas(SDL_Renderer* r);
    void breeze_tools(SDL_Renderer* r, int y, double time, double reveal);
    void breeze_cartridge(SDL_Renderer* r, const Game& game, int x, int y, double time, Uint8 opacity);
    void breeze_badge(SDL_Renderer* r, int bar, const char* icon, int x, int top, int size, double time, Uint8 opacity);
    void breeze_photos(SDL_Renderer* r, int cy, double time, double reveal);
    void breeze_game(SDL_Renderer* r, const Game& game, int x, int top, int size, double time, Uint8 opacity);
    void breeze_disc(SDL_Renderer* r, int cy, double time, double reveal);
    void breeze_instrument(SDL_Renderer* r, int cy, size_t tile, double time, double reveal);
    void breeze_banner(SDL_Renderer* r, int y, size_t tile, const std::string& title, double reveal, double time);
    struct LiteState {
        int home = 0, group = 0, sub = -1;
        bool more = false, all_settings = false;
        int alarm = 7 * 60, edit = 0, field = 0;
        enum Mode { Normal, EditAlarm, Countdown, Ring, AskAlarm } mode = Normal;
        std::time_t deadline = 0;
        Uint32 changed = 0, beep = 0, entered = 0, frame = 0, branch_at = 0;
        int closing = -1, last_tick = -1;
        enum Editor { None, Language, Startup, Gba, Date, Time, Name, Colour, Message, Birthday, Touch };
        Editor editor = None;
        Uint32 editor_at = 0;
        bool leaving = false, click_pending = false, shift = false;
        int cursor = 0, error = 0;
        DsBirthday birthday;
        std::string text;
        std::vector<std::string> choices;
    } lite;
    struct LiteDraw;
    bool lite_home() const;
    bool lite_settings() const;
    bool lite_key(int code);
    bool lite_touch(int x, int y);
    void lite_tick(Uint32 now);
    void lite_panel(SDL_Renderer* r, int y, bool lower);
    void lite_slot(const std::string& system);
    void lite_open_alarm();
    void lite_edit(LiteState::Editor editor);
    void lite_edit_key(int code);
    void lite_edit_touch(int x, int y);
    void lite_edit_panel(LiteDraw& d, int step);
    void lite_settings_panel(LiteDraw& d, bool lower);
    void lite_alarm_panel(LiteDraw& d, bool lower);
    void lite_clock(LiteDraw& d);
    void lite_detail(SDL_Renderer* r, int y, const std::string& title, const std::string& message);
    void lite_cards(LiteDraw& d);
    void breeze_home(SDL_Renderer* r, int y, bool lower);
    bool home_column_move(int code);
    void home_bar_activate(int button);
    void home_bar_settle();
    void home_column_touch(int x, int y);
    void home_column_bottom(SDL_Renderer* r, int y);
    // The upper screen of the column: the DSi's clock and calendar.
    void home_column_top(SDL_Renderer* r, int y);
    void bottom(SDL_Renderer* r, int y);

    int display(const std::string& wanted, int fallback) {
        int count = s.GetNumVideoDisplays();
        for (int i = 0; i < count; i++) {
            const char* name = s.GetDisplayName(i);
            if ((name && std::string(name).find(wanted) != std::string::npos) || wanted == std::to_string(i)) {
                return i;
            }
        }
        if (fallback >= count) {
            throw std::runtime_error(
                "Two SDL displays required. Use --top-display/--bottom-display after capturing inventory.");
        }
        return fallback;
    }

    Surface create(const char* title, int index, int h, bool device) {
        launch_profile.mark("window-start", int(surfaces.size()));
        Uint32 flags = device ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_SHOWN;
        // A port's menu helper opens before the port, which then covers its top window (port_menu.hpp).
        if (o.game_menu && !o.preview && !o.port_menu) {
            flags |= SDL_WINDOW_ALWAYS_ON_TOP;
        }
        // Nothing of the helper is seen on the top panel, so its top window is never shown there. Shown and
        // fullscreen, it would sit above windows a port maps maximized rather than fullscreen, such as the one
        // PortMaster's Weston runtime draws the game in (crusty).
        if (o.port_menu && !o.preview && std::string(title) == "RG DS Core top") {
            flags |= SDL_WINDOW_HIDDEN;
        }
        int width = 640, height = h;
        if (device) {
            SDL_Rect bounds{};
            if (s.GetDisplayBounds(index, &bounds) != 0 || bounds.w <= 0 || bounds.h <= 0 || bounds.w > 4096 ||
                bounds.h > 4096) {
                throw std::runtime_error("Cannot determine native panel size");
            }
            width = bounds.w;
            height = bounds.h;
            if (width > 640) {
                s.SetHint("SDL_RENDER_SCALE_QUALITY", "1");
                large_panels = panel_native();
            }
        } else if (const char* scale = std::getenv("RGDS_PREVIEW_SCALE");
                   scale && std::atof(scale) > 1.01 && std::atof(scale) <= 4) {
            // Developers: the desktop preview at a larger panel's size (1.6 for the RG DS Plus's 1024x768), the same
            // 640-wide layout scaled up as on the handheld, so --screenshot shows what the Plus shows.
            width = int(std::lround(640 * std::atof(scale)));
            height = int(std::lround(h * std::atof(scale)));
            s.SetHint("SDL_RENDER_SCALE_QUALITY", "1");
            large_panels = true;
        }
        auto* w = s.CreateWindow(title, SDL_WINDOWPOS_CENTERED_DISPLAY(index), SDL_WINDOWPOS_CENTERED_DISPLAY(index),
                                 width, height, flags);
        if (!w) {
            throw std::runtime_error(std::string("Window creation: ") + s.GetError());
        }
        launch_profile.mark("window-created", int(surfaces.size()));
        auto* r = s.CreateRenderer(
            w, -1, SDL_RENDERER_ACCELERATED | ((!device || surfaces.empty()) ? SDL_RENDERER_PRESENTVSYNC : 0));
        if (!r) {
            r = s.CreateRenderer(w, -1, SDL_RENDERER_SOFTWARE);
        }
        if (!r) {
            s.DestroyWindow(w);
            throw std::runtime_error(std::string("Renderer creation: ") + s.GetError());
        }
        launch_profile.mark("renderer-created", int(surfaces.size()));
        SDL_RendererInfo info{};
        if (s.GetRendererInfo(r, &info) == 0) {
            std::cout << title << " renderer=" << (info.name ? info.name : "unknown") << " flags=" << info.flags
                      << std::endl;
        }
        if (o.independent && device && std::string(s.GetCurrentVideoDriver()) == "wayland") {
            const char* role = std::string(title) == "RG DS Core top" ? "org.rgds.top" : "org.rgds.bottom";
            if (!rgds::wayland_role(w, role, s.handle)) {
                s.DestroyRenderer(r);
                s.DestroyWindow(w);
                throw std::runtime_error("Wayland panel assignment unavailable");
            }
        }
        s.RenderSetLogicalSize(r, 640, h);
        launch_profile.mark("renderer-ready", int(surfaces.size()));
        return {w, r, s.GetWindowID(w)};
    }

    void use_canvas_fills() {
        for (const auto& surface : surfaces) {
            if (!surface.window && surface.bitmap) {
                rgds::add_fill_canvas(s, surface.renderer, surface.bitmap);
            }
        }
    }

    void open() {
        if (o.independent && !o.game_menu) {
            ui_trace.open(std::getenv("RGDS_UI_TRACE"));
        }
        rgds::render_target::install(s); // before draw_count's forwarder, which then wraps it
        if (const char* path = std::getenv("RGDS_FRAME_LOG"); path && *path && !frame_log.file) {
            frame_log.file = std::fopen(path, "a");
            if (frame_log.file) {
                rgds::draw_count::install(s);
            }
        }
        s.SetMainReady();
        s.SetHint("SDL_TOUCH_MOUSE_EVENTS", "0");
        s.SetHint("SDL_MOUSE_TOUCH_EVENTS", "0");
        const auto keyboard_frame = o.keyboard_frame.string();
        const char* overlay_path = keyboard_frame.empty() ? std::getenv("RGDS_OVERLAY_FILE") : keyboard_frame.c_str();
        embedded_menu = o.game_menu && !o.preview && overlay_path;
        s.SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
        launch_profile.mark("sdl-init-start");
        if (s.Init((embedded_menu ? 0 : SDL_INIT_VIDEO) | SDL_INIT_JOYSTICK | SDL_INIT_EVENTS) != 0) {
            throw std::runtime_error(s.GetError());
        }
        launch_profile.mark("sdl-init-done");
        if (!o.preview) {
            if (!std::getenv("RGDS_VOLUME_EXTERNAL")) {
                volume_keys.open_devices();
            }
            // In a game the runner owns the key, as it owns the lid (runtime/game_menu.py).
            if (!o.game_menu) {
                power_key.open_device();
            }
            const char* input = std::getenv("RGDS_TOUCH_DEV");
            if (touchscreen.open_device(input ? input : "")) {
                // Beside a port the panel is ours alone: a touch Weston saw would take the port's focus.
                if (std::getenv("RGDS_TOUCH_GRAB") && !touchscreen.grab()) {
                    std::cerr << "Touch: could not take the panel from Weston" << std::endl;
                }
                std::cout << "Touch: " << touchscreen.path() << " (logical 640x480; calibrated evdev range)"
                          << std::endl;
            } else {
                std::cerr << "Direct touch unavailable; using SDL events" << std::endl;
            }
            if (!o.game_menu && !o.port_menu) {
                open_top_touch();
            }
            input_wake.open_all();
        }
        SDL_version version{};
        s.GetVersion(&version);
        std::cout << "SDL " << int(version.major) << '.' << int(version.minor) << '.' << int(version.patch)
                  << " driver=" << (s.GetCurrentVideoDriver() ? s.GetCurrentVideoDriver() : "unknown") << std::endl;
        for (int i = 0; i < s.GetNumVideoDisplays(); i++) {
            SDL_Rect bounds{};
            s.GetDisplayBounds(i, &bounds);
            std::cout << "display " << i << " " << s.GetDisplayName(i) << " " << bounds.w << "x" << bounds.h
                      << std::endl;
        }
        if (embedded_menu) {
            if (!overlay.open(overlay_path, true)) {
                throw std::runtime_error("Could not open shared menu frame");
            }
            for (int i = 0; i < 2; i++) {
                auto* bitmap = s.CreateRGBSurfaceWithFormat(0, 640, 480, 32, SDL_PIXELFORMAT_RGBA32);
                auto* renderer = bitmap ? s.CreateSoftwareRenderer(bitmap) : nullptr;
                if (!renderer) {
                    if (bitmap) {
                        s.FreeSurface(bitmap);
                    }
                    throw std::runtime_error("Could not create menu canvas");
                }
                surfaces.push_back({nullptr, renderer, 0, bitmap});
            }
            use_canvas_fills();
        } else if (o.preview) {
            surfaces.push_back(create("RG DS Core preview", 0, 960, false));
            top_name = "PREVIEW TOP";
            bottom_name = "PREVIEW BOTTOM";
            if (!o.touch_recording.empty() && !touchscreen.open_replay(o.touch_recording.string())) {
                throw std::runtime_error("Cannot read Linux touch recording");
            }
        } else if ((port_lease = o.port_menu && std::getenv("RGDS_PORT_LEASE"))) {
            // RG DS OS: the port holds the top panel's DRM lease and the helper the bottom one's, its only display
            // (runtime/drm_lease.py). The top screen is drawn off screen, where nothing reads it.
            auto* bitmap = s.CreateRGBSurfaceWithFormat(0, 640, 480, 32, SDL_PIXELFORMAT_RGBA32);
            auto* renderer = bitmap ? s.CreateSoftwareRenderer(bitmap) : nullptr;
            if (!renderer) {
                if (bitmap) {
                    s.FreeSurface(bitmap);
                }
                throw std::runtime_error("Could not create the top screen's canvas");
            }
            surfaces.push_back({nullptr, renderer, 0, bitmap});
            top_name = "DSI-2";
            bottom_name = s.GetDisplayName(0) ? s.GetDisplayName(0) : "DSI-1";
            surfaces.push_back(create("RG DS Core bottom", 0, 480, true));
        } else {
            int t = display(o.top, 0), b = display(o.bottom, 1);
            if (t == b) {
                throw std::runtime_error("Top and bottom resolved to the same display.");
            }
            top_name = s.GetDisplayName(t);
            bottom_name = s.GetDisplayName(b);
            surfaces.push_back(create("RG DS Core top", t, 480, true));
            surfaces.push_back(create("RG DS Core bottom", b, 480, true));
        }
        // Preview tests: a virtual pad whose listed buttons are already down
        // when the UI opens, like a player still holding A as the menu starts.
        const char* preview_held = o.preview ? std::getenv("RGDS_PREVIEW_HELD_BUTTONS") : nullptr;
        int preview_pad = -1;
        if (preview_held) {
            if (auto attach = reinterpret_cast<decltype(&SDL_JoystickAttachVirtual)>(
                    dlsym(s.handle, "SDL_JoystickAttachVirtual"))) {
                preview_pad = attach(SDL_JOYSTICK_TYPE_GAMECONTROLLER, 0, 17, 1);
            }
        }
        apply_stick_calibration(); // before the sticks are first read
        for (int i = 0; i < s.NumJoysticks(); i++) {
            // A scripted headless preview must not mix a connected controller's live events into the fixture.
            if (o.preview && !o.input_script.empty() && i != preview_pad) {
                continue;
            }
            auto* j = s.JoystickOpen(i);
            if (j) {
                joysticks.push_back(j);
                const char* name = s.JoystickName(j);
                std::cout << "joystick " << i << " " << (name ? name : "") << std::endl;
                const bool joypad = name && std::string(name) == "retrogame_joypad";
                if (o.mainline && name && (std::string(name) == "gpio-keys-control" || joypad)) {
                    auto instance =
                        reinterpret_cast<decltype(&SDL_JoystickInstanceID)>(dlsym(s.handle, "SDL_JoystickInstanceID"));
                    if (instance) {
                        mainline_pads.insert(instance(j));
                    }
                    if (instance && joypad) {
                        mainline_controls.joypads.insert(instance(j));
                    }
                }
            }
        }
        if (preview_pad >= 0) {
            auto id = reinterpret_cast<decltype(&SDL_JoystickGetDeviceInstanceID)>(
                dlsym(s.handle, "SDL_JoystickGetDeviceInstanceID"));
            auto pad =
                reinterpret_cast<decltype(&SDL_JoystickFromInstanceID)>(dlsym(s.handle, "SDL_JoystickFromInstanceID"));
            auto press = reinterpret_cast<decltype(&SDL_JoystickSetVirtualButton)>(
                dlsym(s.handle, "SDL_JoystickSetVirtualButton"));
            std::istringstream held(preview_held);
            if (id && pad && press) {
                if (auto* joystick = pad(id(preview_pad))) {
                    for (int button; held >> button; held.ignore(1)) {
                        press(joystick, button, SDL_PRESSED);
                    }
                }
            }
        }
        snapshot_boot_input();
        snapshot_menu_input();
        launch_profile.mark("input-ready");
    }

    void close() {
        media.stop();
        sounds.close();
        flush_return_controls();
        system.discard_status();
        flush_volume();
        flush_brightness();
        touchscreen.close_device();
        top_touch.close_device();
        zoom_sprites_clear();
        systems_sprites_clear();
        volume_keys.close_devices();
        power_key.close_device();
        input_wake.close_all();
        hold.clear();
        pointer_down = false;
        pointer_source = PointerSource::None;
        raw_touch_seen = sdl_touch_seen = false;
        carousel.dragging = false;
        volume_drag = false;
        if (tile_canvas) {
            s.DestroyTexture(tile_canvas);
        }
        tile_canvas = nullptr;
        if (breeze_canvas) {
            s.DestroyTexture(breeze_canvas);
            breeze_canvas = nullptr;
        }
        if (preview_night) {
            s.DestroyTexture(preview_night);
            preview_night = nullptr;
        }
        clear_view_canvases();
        view_canvas_failed = top_canvas_failed = gesture_canvas_failed = cc_page_failed = cc_layer_failed = false;
        page_drag.reset();
        view_seen = false;
        view_levels.clear();
        view_motion.stop();
        rounded.clear();
        media.clear();
        shader_preview.clear();
        // Every texture dies with its renderer below. A cache that kept its pointer would find it again under the
        // next renderer, which often gets the same address, and draw into whatever texture took the freed slot:
        // after a game, the Music visualiser's frame overwrote the 24 px font atlas.
        const auto drop = [&](auto& cache) {
            for (auto& entry : cache) {
                if (entry.second) {
                    s.DestroyTexture(entry.second);
                }
            }
            cache.clear();
        };
        drop(arc_textures);
        drop(round_corners.discs);
        drop(music_glyph_textures);
        drop(cc_symbols);
        settings_icon_textures_drop(s); // the line symbols' rasters (settings_visual.hpp)
        // Not view canvases: those are cleared on every frame while view transitions are off.
        for (auto** texture : {&cc_page, &cc_layer}) {
            if (*texture) {
                s.DestroyTexture(*texture);
                *texture = nullptr;
            }
        }
        cc_page_ready = cc_layer_ready = false;
        cc_page_mark.clear();
        cc_layer_mark.clear();
        drop(music_display_textures);
        drop(vt.faces);
        drop(chat_cards);
        drop(chat_pads);
        drop(chat_sheets);
        if (port_mirror_texture) {
            s.DestroyTexture(port_mirror_texture);
        }
        port_mirror_texture = nullptr;
        port_mirror_shown = false;
        if (sticks.step != StickCalibration::Idle) {
            sticks.cancel(o.preview); // closing in the middle of measuring: the saved calibration goes back
        }
        for (auto* j : joysticks) {
            s.JoystickClose(j);
        }
        joysticks.clear();
        mainline_pads.clear();
        mainline_controls.directions.clear();
        mainline_controls.joypads.clear();
        overlay.close();
        for (auto p : surfaces) {
            s.DestroyRenderer(p.renderer);
            if (p.window) {
                s.DestroyWindow(p.window);
            }
            if (p.bitmap) {
                s.FreeSurface(p.bitmap);
            }
        }
        surfaces.clear();
        s.Quit();
    }

    void save(SDL_Renderer* r, const fs::path& path) {
        int w = 0, h = 0;
        s.GetRendererOutputSize(r, &w, &h);
        auto* image = s.CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
        if (!image) {
            throw std::runtime_error(s.GetError());
        }
        if (s.RenderReadPixels(r, nullptr, image->format->format, image->pixels, image->pitch) != 0) {
            s.FreeSurface(image);
            throw std::runtime_error(s.GetError());
        }
        const auto pending = path.string() + ".tmp";
        auto* file = s.RWFromFile(pending.c_str(), "wb");
        if (!file) {
            s.FreeSurface(image);
            throw std::runtime_error("Cannot write screenshot");
        }
        const int rc = s.SaveBMP_RW(image, file, 1);
        s.FreeSurface(image);
        if (rc != 0) {
            throw std::runtime_error("Screenshot failed");
        }
        fs::rename(pending, path);
    }

    void update_health(bool presented = false) {
        if (o.game_menu || !library_ready || !session_initialized || settings.page == Page::BootWarning) {
            return;
        }
        if (!update_health_sent && !presented) {
            return;
        }
        // SDL shuts down while an emulator owns the screens. Keep the startup
        // pulse on an independent clock so immediate play cannot mimic a hang.
        auto now = uint64_t(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count());
        if (update_health_sent && (now - update_health_at < 1000 || now - update_health_started > 30000)) {
            return;
        }
        const char* token = std::getenv("RGDS_UPDATE_TOKEN");
        if (!token) {
            return;
        }
        auto path = o.data / "session/update-health.json", pending = fs::path(path.string() + ".pending");
        std::ofstream file(pending);
        file << "{\"build\":" << std::quoted(o.app.filename().string()) << ",\"token\":" << std::quoted(token)
             << ",\"pulse\":" << now << "}\n";
        file.close();
        if (file) {
            std::error_code ec;
            fs::rename(pending, path, ec);
            if (!ec) {
                if (!update_health_sent) {
                    update_health_started = now;
                }
                update_health_sent = true;
                update_health_at = now;
            }
        }
    }

    void paint_bottom(SDL_Renderer* renderer, int y);
    void animated_bottom(SDL_Renderer* renderer, int y);
    void animated_page(SDL_Renderer* renderer, int y);
    void push_bottom(SDL_Renderer* renderer, int y);
    void animated_top(SDL_Renderer* renderer, int y);
    void draw(bool screenshot = false);

    void volume_feedback(SDL_Renderer* r, int y) {
        if (!volume_toast || s.GetTicks() >= volume_toast || cc.shade.visible()) {
            return; // the shade has its own slider
        }
        round_rect(r, 130, y + 60, 380, 62, 10, "focus");
        label(r, hardware.volume_percent == 0 ? "Muted" : "Volume", 151, y + 68, 20, "ink", 175);
        label(r, std::to_string(hardware.volume_percent) + "%", 421, y + 70, 20, "accent", 80);
        round_rect(r, 151, y + 106, 338, 5, 2, "slot");
        rect(r, 151, y + 106, std::max(1, hardware.volume_percent * 338 / 100), 5, "accent");
    }

    // `from_home` starts the selected game under Home instead of opening the
    // selected category.
    void launch(bool from_home = false);

    // ---- PictoChat: our own chat pad. Its rules and state live in launcher/pictochat_app.hpp;
    // this is its drawing and its hooks into the launcher's input. It uses the launcher's one keyboard,
    // and it needs no BIOS, firmware or file from Nintendo.
    struct ChatGlyphs : pictochat::GlyphSource {
        App& app;
        RoundedFont& font;

        ChatGlyphs(App& a, RoundedFont& f) : app(a), font(f) {}

        // Message text follows the Typeface setting: smooth is the rounded font,
        // pixel the launcher's 5x7 dots at 2x (12 px a letter, like 24 px rounded).
        static constexpr int pixel_size = 2;

        // A missing font file must not take the launcher down: the text is simply not drawn.
        void draw(const std::string& t, int x, int y, const std::function<void(int, int, uint8_t)>& put) override {
            if (app.preferences.pixel) {
                app.pixel_dots(
                    t, x, y, pixel_size, 1000,
                    [&](const SDL_Rect& p) {
                        for (int dy = 0; dy < p.h; dy++) {
                            for (int dx = 0; dx < p.w; dx++) {
                                put(p.x + dx, p.y + dy, 255);
                            }
                        }
                    },
                    [&](unsigned c, int cell_x, int baseline_y) {
                        try {
                            const auto glyph = utf8_encode(c);
                            const int points = pixel_size * 10;
                            const int w = int(std::lround(font.width(glyph, points)));
                            font.rasterize(glyph, points, cell_x + pixel_size * 6 - w / 2,
                                           baseline_y + pixel_size * 7 - font.ascent(points), put);
                        } catch (const std::exception&) {}
                    });
                return;
            }
            try {
                font.rasterize(t, 24, x, y, put);
            } catch (const std::exception&) {}
        }

        int width(const std::string& t) override {
            if (app.preferences.pixel) {
                return pixel_cells(t) * pixel_size * 6;
            }
            try {
                return int(std::lround(font.width(t, 24)));
            } catch (const std::exception&) {
                return int(RoundedFont::codepoints(t).size()) * 12;
            }
        }
    };

    pictochat::Chat chat;
    ChatGlyphs chat_glyphs{*this, rounded};
    bool chat_open = false;
    // ---- Music (music_screen.hpp): the player Settings > Sound > Music player adds to Home. A level of its own
    // over Home, like PictoChat; the sound is the engine's, a process of its own (music_client.hpp).
    MusicClient music;
    MusicUi mu;
    bool music_open = false, music_ready = false;
    // ---- Toasts (toast.hpp, toast_screen.hpp): every notice, warning and error, as a card on the lower screen.
    toast::Stack toasts;
    std::unordered_map<uint64_t, int> toast_widths;
    Uint32 toast_drawn_at = 0;

    struct NoticeSeen {
        std::string status, update, menu, controls;
        bool primed = false;
    } notice_seen;

    void toast(const std::string& source, toast::Severity severity, bool translate = true);
    void toast(const std::string& source); // the look follows the words (toast::infer)
    // A page's own notice: kept in service_notice too, for the pages and tests that read it.
    void notify(const std::string& source);
    void notify(const std::string& source, toast::Severity severity);
    std::vector<std::string> toast_lines(const std::string& value, int pixels, int width, int rows);
    SDL_Rect toast_box(const toast::Card& card, int y);
    void draw_toasts(SDL_Renderer* r, int y);
    bool toasts_animating(Uint32 now) const;
    bool toast_touch(int x, int y);
    bool toast_held = false; // a touch that began on a card: the rest of it goes nowhere else
    void worker_finished_toast(Uint32 now);
    void watch_notices();
    // ---- The Control Center (control_center.hpp, control_center_screen.hpp): the shade pulled down from the top edge
    // of either screen, or opened with Select. Quick toggles, sliders, the song and small sheets, all inside it.
    cc::Ui cc;
    // Beam: games to another RG DS nearby, no router (beam_screen.hpp, runtime/beam.py, docs/BEAM.md).
    beam::Ui beam;
    fs::path beam_run_folder() const;
    fs::path beam_games_root() const;
    bool beam_running();
    bool beam_starting();
    void beam_start();
    bool beam_say(const std::string& json);
    void beam_command(const std::string& json);
    void beam_visible(bool on);
    void beam_poll(Uint32 now);
    std::string beam_tile_state();
    bool beam_lit();
    void beam_tile_press();
    void beam_sheet_opened();
    uint64_t beam_game_size(const Game& game);
    void beam_games_prepare();
    uint64_t beam_picked_size();
    void beam_choose_peer(const beam::Peer& peer);
    void beam_send();
    void beam_toggle_pick(int row);
    int beam_list_count();
    int beam_buttons() const;
    void beam_choose(int row);
    void beam_key(int code);
    int beam_hit(int x, int y);
    void beam_glyph(SDL_Renderer* r, int cx, int cy, int size, Color ink);
    void beam_avatar(SDL_Renderer* r, int cx, int cy, int radius, const std::string& name, int colour, bool plus);
    void beam_button(SDL_Renderer* r, SDL_Rect box, int index, const std::string& words, const std::string& badge,
                     bool primary, bool live);
    void beam_draw_sheet(SDL_Renderer* r, SDL_Rect box, bool live);
    // Nearby: friends' RG DS on the same Wi-Fi, Wave, befriending (nearby_screen.hpp, runtime/nearby.py,
    // docs/NETWORK.md#nearby). One helper per profile, on unless the profile says Off.
    nearby::Ui nearby;
    pictochat::Helper nearby_helper;

    struct Direct {
        enum Phase {
            Off,
            Starting,
            Scan,
            Incoming,
            Waiting,
            Linking,
            Connected,
            Closing
        } phase = Off;

        bool chat = false;
        int focus = 0;
        std::string mine, peer, code, error;
        std::vector<std::pair<std::string, std::string>> peers;
        std::string local_ip, remote_ip;
        bool guest = false;

        std::vector<std::string> network(bool preview, int port) const {
            const int offset = preview && guest ? 1 : 0;
            return {"--bind",    local_ip,
                    "--port",    std::to_string(port + offset),
                    "--targets", remote_ip + ":" + std::to_string(port + (preview ? 1 - offset : 0)),
                    "--direct"};
        }

        bool panel() const { return phase != Off && phase != Connected; }
    } direct;

    pictochat::Helper direct_helper;
    void direct_start(bool for_chat);
    void direct_stop();
    void direct_tick();
    void direct_action(int code);
    void direct_draw(SDL_Renderer* r, SDL_Rect box);
    void chat_start_network();
    pictochat::Helper pocket_helper;
    void pocket_start();
    void pocket_stop();
    void pocket_tick(Uint32 now);
    std::string pocket_blocked() const;
    fs::path nearby_helper_script() const;
    bool nearby_allowed() const;
    int nearby_visibility() const;
    void nearby_set_visibility(int visibility);
    std::string nearby_status_line() const;
    std::string nearby_me_line() const;
    void nearby_stop();
    void nearby_sync(Uint32 now);
    const nearby::Friend* nearby_friend(const std::string& key) const;
    std::string nearby_name(const std::string& key) const;
    void nearby_handle(const std::string& line, Uint32 now);
    void nearby_back_home();
    void nearby_collect(const std::string& key, const std::string& day);
    void nearby_save_album();
    void nearby_turn_card(int step);
    void nearby_postcard(SDL_Renderer* r, int y);
    void nearby_draw_album(SDL_Renderer* r, SDL_Rect box, bool live);
    void nearby_wave(const std::string& key);
    void nearby_forget(const std::string& key);
    void nearby_join(const nearby::Person& p);
    void nearby_befriend(); // the Control Center's Nearby sheet, from Settings
    std::string nearby_game_id(const Game& game) const;
    bool nearby_can_join(const nearby::Person& p) const;
    bool nearby_open_to_join() const;
    void nearby_join_game(const nearby::Person& p);
    const Game* nearby_find_game(const std::string& id, const std::string& title, bool* other_version);
    void nearby_start_together(const Game& game, const std::string& friend_key = {});
    bool nearby_can_play(const nearby::Person& p) const;
    void nearby_send_play(const std::string& key, const std::string& op, const std::string& game,
                          const std::string& title);
    void nearby_invite(const std::string& key);
    void nearby_play_event(const nearby::Play& play, Uint32 now);
    void nearby_answer_invite(bool yes);
    void nearby_play_tick(Uint32 now);
    int nearby_card() const;
    void nearby_show_card();
    SDL_Rect nearby_row_button(SDL_Rect box, int ry0, int which) const;
    void nearby_sheet_opened();
    void nearby_request_arrived(const std::string& key, bool away);
    void nearby_found_changed();
    void nearby_say(const std::string& key, bool yes);
    int nearby_list_count() const;
    const nearby::Found* nearby_found_row(int i) const;
    void nearby_sheet_choose(int row);
    void nearby_sheet_key(int code);
    int nearby_sheet_hit(int x, int y);
    void nearby_draw_sheet(SDL_Renderer* r, SDL_Rect box, bool live);
    std::vector<std::string> nearby_friend_order() const;
    int nearby_rows() const;
    std::vector<std::string> nearby_visibility_names() const;
    void nearby_row(SDL_Renderer* r, int y, int row);
    void nearby_action();
    void nearby_top(SDL_Renderer* r, int y);
    bool nearby_home_row(SDL_Renderer* r, int y, Uint32 now);
    bool nearby_animating(Uint32 now) const;

    struct CcTileLook {
        CcGlyph glyph = CcGlyph::Gear; // the shade's own symbols (cc_glyphs.hpp)
        std::string title;
        bool lit = false, enabled = true, busy = false;
    };

    bool cc_available() const;
    int cc_top() const;
    bool cc_wireless_locked() const;
    void cc_open(bool animate = true);
    void cc_close(bool animate = true);
    bool cc_update(Uint32 now);
    bool cc_covers() const;
    void cc_queue(const std::string& op, const std::string& payload = "");
    void cc_pump();
    bool cc_busy(const std::string& prefix) const;
    bool cc_wifi_on();
    bool cc_bt_on();
    void cc_toggle_wifi();
    void cc_toggle_bt();
    bool cc_airplane();
    void cc_toggle_airplane();
    void cc_set_brightness(int value);
    void cc_set_volume(int value);
    void cc_leave_apps();
    void cc_tile_press(int tile);
    CcTileLook cc_tile_look(int tile);
    SDL_Rect cc_item_box(int item) const;
    int cc_hit(int x, int y, int& part);
    bool cc_music_loaded() const;
    void cc_activate(int item, int part);
    void cc_open_sheet(cc::Sheet sheet);
    void cc_close_sheet();
    bool cc_list_sheet(cc::Sheet sheet) const;
    int cc_list_count();
    std::vector<std::pair<std::string, bool>> cc_sheet_rows(cc::Sheet sheet);
    SDL_Rect cc_sheet_box(cc::Sheet sheet);
    SDL_Rect cc_sheet_anchor(cc::Sheet sheet);
    void cc_sheet_choose(int row);
    void cc_wifi_choose(int i);
    bool cc_after_password();
    void cc_bt_choose(int i);
    void cc_sheet_follow();
    void cc_sheet_key(int code);
    bool cc_key(int code);
    bool cc_input(const SDL_Event& e, bool menu_key);
    bool cc_select();
    bool cc_pointer(int kind, int x, int y);
    void cc_scroll_to(int scroll);
    ScrollRail cc_rail();
    void cc_open_prepare();
    void cc_slide(int item, int x);
    int cc_sheet_hit(int x, int y);
    bool cc_top_touch(int kind, int x, int y, Uint32 now);
    void cc_glyph(SDL_Renderer* r, CcGlyph glyph, int cx, int cy, int size, Color ink, int alpha = 255);
    void cc_symbol(SDL_Renderer* r, SettingsIcon icon, int cx, int cy, int size, Color ink);
    std::map<std::tuple<SDL_Renderer*, int, int>, SDL_Texture*> cc_symbols; // cc_glyph's, at panel pixels
    void cc_body(SDL_Renderer* r, SDL_Rect b, int radius, Color body, bool pressed);
    void cc_cover(SDL_Renderer* r, const std::string& key, SDL_Rect box, int source);
    void cc_card(SDL_Renderer* r, SDL_Rect b, double lit, bool pressed, bool focused, bool enabled, int radius);
    double cc_lit(int slot, bool lit);
    void cc_wide_tile(SDL_Renderer* r, int item, int top, bool pressed, bool focused);
    CcTileLook cc_item_look(int item); // a grid symbol's look: a toggle's, or Settings / Power
    void cc_grid_tile(SDL_Renderer* r, int item, int top, bool pressed, bool focused);

    // The About card (Sheet::About): a control's name, state, data (a level, friends' names) and what it is for.
    struct CcAbout {
        CcGlyph glyph = CcGlyph::Gear;
        std::string name, state, data, what;
    };

    CcAbout cc_about(int item);
    int cc_about_height();
    void cc_draw_about(SDL_Renderer* r, SDL_Rect box);
    void cc_details(int item); // a long press or X: its list or sheet, or the About card
    bool look_nearby_on() const;
    bool cc_shot_pending = false; // the Screenshot toggle: taken once the shade has gone
    void cc_slider(SDL_Renderer* r, int item, int top, bool focused);
    void cc_music_card(SDL_Renderer* r, int top, bool pressed, int pressed_part, bool focused);
    void cc_draw_sheet(SDL_Renderer* r, cc::Sheet sheet, int top, double t);
    void cc_draw_bottom(SDL_Renderer* r, int y);
    void cc_draw_top(SDL_Renderer* r, int y);
    // The page under a moving shade, drawn once at the panel's pixels and then only copied (cc_page_under).
    SDL_Texture* cc_page = nullptr;
    bool cc_page_ready = false, cc_page_failed = false;
    uint64_t cc_page_draws = 0; // pages drawn into it, for the cache report
    void cc_page_under(SDL_Renderer* r, int y);
    int cc_veil() const; // how opaque the upper screen's veil is, 0-255
    // The shade's rows (all but the footer) drawn once into a layer when it sets off, then slid as strips while it
    // moves (cc_draw_bottom).
    SDL_Texture* cc_layer = nullptr;
    bool cc_layer_ready = false, cc_layer_failed = false;
    int cc_layer_width = 640; // its pixels across
    uint64_t cc_layer_draws = 0;
    static constexpr int CcAllButMusic = -2; // cc_rows' only: the layer's rows when the music card is drawn live
    void cc_rows(SDL_Renderer* r, int top, const std::array<int, 7>& lags, bool pressing, bool focus_on, int clip_y,
                 int only = -1);
    bool cc_layer_render(SDL_Renderer* r);
    bool cc_layered() const;          // this frame's rows come from the layer
    bool cc_page_held() const;        // this frame's page under the shade comes from cc_page
    void cc_prepare(SDL_Renderer* r); // both canvases, before the panel's frame begins
    // What each canvas shows, as a fingerprint of the state it was drawn from ("" = nothing), and when the shade was
    // last drawn ahead while it rested all the way down (cc_rest_due).
    std::string cc_page_mark, cc_layer_mark;
    Uint32 cc_rest_at = 0;
    bool cc_rest_armed = false; // the run loop scheduled this frame for it, with nothing animating
    std::string cc_page_signature();
    std::string cc_layer_signature();
    bool cc_resting(Uint32 now) const;
    bool cc_rest_due(Uint32 now);
    bool cc_page_render(SDL_Renderer* r);
    bool cc_page_current();
    void cc_page_watch(bool moving);
    // The first input since the page was drawn ahead (0: none), the last input seen by cc_page_watch, and when the
    // press or touch that brings the shade down began.
    Uint32 cc_page_first_input = 0, cc_seen_activity = 0, cc_gesture_at = 0;
    uint64_t cc_late_draws = 0; // canvases drawn as the shade set off after all, for the cache report
    // ---- Snake: five quick taps on the battery on Home's upper screen open the Snake app (apps/snake), once the
    // launcher's own easter egg (library_zoom_screen.hpp).
    int snake_taps = 0;
    Uint32 snake_tap_at = 0;
    bool snake_secret_tap(int kind, int x, int y, Uint32 now);
    // ---- Sound toy (voice_toy_screen.hpp): record a word, hear it as a chipmunk, robot or monster, draw to bend it.
    VoiceToyUi vt;
    bool sound_toy_available() const; // the setting is on, and this is the launcher itself (not a game's menu)
    fs::path voice_folder() const;
    void voice_load();
    void voice_save_style(int slot);
    bool voice_write_startup();
    void voice_toast(const std::string& text);
    void open_voice_toy();
    void close_voice_toy();
    void voice_pause(); // a game starts, the handheld goes to sleep
    void voice_play();
    void voice_set_voice(int voice);
    void voice_set_slot(int slot);
    void voice_turn_page(int page, int direction, float from_dx = 0);
    float voice_strip_offset(Uint32 now) const;
    void voice_clear_bend();
    void voice_toggle_startup();
    void voice_record_start();
    void voice_record_stop(bool keep);
    void voice_poll_record(Uint32 now);
    bool voice_tick(Uint32 now);
    void voice_face(SDL_Renderer* r, int voice, int cx, int cy, int size, float mouth);
    void voice_outline(SDL_Renderer* r, const std::vector<float>& columns, int x, int cy, int w, int half, Color c,
                       double played);
    void voice_top(SDL_Renderer* r, int y);
    void voice_home_top(SDL_Renderer* r, int y);
    void voice_pad(SDL_Renderer* r, int y);
    void voice_bottom(SDL_Renderer* r, int y);
    void voice_action(int code);
    int voice_button_at(int x, int y);
    void voice_button(int button);
    void voice_paint(int x, int y);
    void voice_press(int x, int y);
    void voice_drag(int x, int y);
    void voice_release(int x, int y);
    std::map<std::tuple<SDL_Renderer*, int, int>, SDL_Texture*> music_glyph_textures;
    std::map<SDL_Renderer*, SDL_Texture*> music_display_textures;
    bool music_available() const; // the setting is on, and this is the launcher itself (not a game's menu)
    void music_setup();           // folders and what was saved, once
    void open_music();
    void close_music();
    void music_pause(); // a game starts, the handheld goes to sleep
    // True while a song plays under a closed lid (Settings > Sound > Play with the lid closed): the caller then
    // leaves the handheld awake, and this keeps the panels dark.
    bool music_lid_hold(std::optional<bool> closed, Uint32 now);
    bool music_tick(Uint32 now);
    int music_badge_phase(Uint32 now) const;
    void music_switched();
    int drawn_badge_phase = -1;
    void music_badge(SDL_Renderer* r, int y, int right);
    std::string music_home_note();
    std::string music_time(int64_t ms) const;
    std::string music_count(size_t count, const char* one, const char* many);
    std::string music_format_line();
    void music_toast(const std::string& text, toast::Severity severity = toast::Severity::Info);
    void music_glyph(SDL_Renderer* r, MusicGlyph glyph, int cx, int cy, int size, Color ink, int alpha = 255);
    void music_art(SDL_Renderer* r, const std::string& key, SDL_Rect box, int radius, MusicGlyph stand_in);
    MusicLevel& music_level();
    void music_build(MusicLevel& level);
    std::vector<int> music_level_tracks(const MusicLevel& level);
    std::vector<int> music_row_tracks(const MusicRow& row);
    void music_set_tab(int tab);
    int music_tab_width();
    void music_show(MusicUi::View view);
    int music_rows();
    int& music_focus();
    int& music_scroll();
    int music_max_scroll();
    void music_move_focus(int delta);
    void music_activate(int index);
    void music_row_options(int index);
    bool music_back();
    void music_display(SDL_Renderer* r, int x, int y, int w, int h, bool curve);
    void music_progress(SDL_Renderer* r, int x, int y, int w, int64_t position, int64_t duration, bool knob);
    void music_top(SDL_Renderer* r, int y);
    void music_shoulders(SDL_Renderer* r, int y);
    void music_home_top(SDL_Renderer* r, int y);
    void music_header(SDL_Renderer* r, int y, const std::string& title, bool translate, int width);
    void music_tool(SDL_Renderer* r, int x, int y, MusicGlyph glyph, bool pressed, bool lit);
    void music_playing_mark(SDL_Renderer* r, int cx, int cy, Color ink);
    void music_row(SDL_Renderer* r, int x, int top, const MusicRow& row, bool focused, bool playing, bool pressed);
    void music_list(SDL_Renderer* r, int y, const std::vector<MusicRow>& rows, int focus, int scroll, int playing_row);
    void music_mini(SDL_Renderer* r, int y);
    void music_browse(SDL_Renderer* r, int y);
    void music_queue(SDL_Renderer* r, int y);
    void music_player(SDL_Renderer* r, int y);
    void music_equaliser(SDL_Renderer* r, int y);
    void music_bottom(SDL_Renderer* r, int y);
    void music_set_gain(int band, float gain);
    void music_step_preset(int delta);
    void music_next_visualiser();
    void music_choose_visualiser();
    void music_toggle_favourite();
    void music_action(int code);
    int music_button_at(int x, int y);
    void music_button(int button);
    void music_press(int x, int y);
    void music_drag(int x, int y);
    void music_release(int x, int y);
    void music_sync_layout();
    // ---- Media (media_shelf.hpp): Videos and Books beside Music in one level, when RG DS Media is installed.
    pid_t media_indexer = -1; // rgds-media --index, making posters
    bool media_index_started = false, media_section_read = false;
    std::string media_launch_file; // the film or book launch_media hands to rgds-media
    bool media_sections() const;
    bool media_indexes() const;
    std::vector<int> media_section_list() const;
    bool media_shelf_open() const;
    fs::path media_state_dir() const;
    std::vector<fs::path> media_roots(bool books) const;
    fs::path media_binary() const;
    void media_load_section();
    void media_save_section();
    void media_fit_section();
    void media_set_section(int section);
    void media_step_section(int delta);
    void media_section_shoulders(SDL_Renderer* r, int y);
    void media_start_index(bool again);
    bool media_poll(Uint32 now, bool force);
    std::string media_focused_path();
    MediaPlace media_place(const MediaEntry& e) const;
    MediaShelf& media_shelf();
    void media_build(bool books);
    MediaGrid media_grid() const;
    SDL_Rect media_tile_box(int i) const;
    int media_max_scroll();
    ScrollRail media_rail();
    void media_place_focus(bool snap);
    void media_move(int dx, int dy);
    int media_hit(int x, int y);
    void media_activate(int index);
    void media_open_file(const std::string& path);
    void media_resume_latest();
    void media_set_place(const MediaEntry& e, double position);
    void media_options(int index);
    bool media_back();
    bool media_tick(Uint32 now);
    int media_wrapped(SDL_Renderer* r, const std::string& value, int x, int y, int pixels, int width, int rows,
                      Color ink);
    void media_pill_row(SDL_Renderer* r, int left, int top, int width, int height, int gap,
                        const std::vector<std::string>& names, const std::vector<MusicGlyph>& glyphs, double lit,
                        int pressed, int size);
    void media_section_pills(SDL_Renderer* r, int y);
    void media_tab_pills(SDL_Renderer* r, int y);
    void media_header(SDL_Renderer* r, int y, int rule);
    void media_folder_header(SDL_Renderer* r, int y);
    void media_tile(SDL_Renderer* r, SDL_Rect b, const MediaEntry& e, bool pressed);
    void media_corners(SDL_Renderer* r, double x, double y, double w, double h);
    void media_bottom(SDL_Renderer* r, int y);
    void media_hero(SDL_Renderer* r, int y, const MediaEntry& e, int alpha);
    void media_top(SDL_Renderer* r, int y);
    int media_header_button(int x, int y);
    bool media_action(int code);
    void media_hero_hints(SDL_Renderer* r, int y, const std::vector<KeyHint>& hints);
    void music_hero(SDL_Renderer* r, int y);
    int chat_focus = 0; // the lobby row a controller would open (4 is the profile)
    int chat_shoulder = 0;
    Uint32 chat_shoulder_at = 0; // L (+1, older) or R (-1, newer) held on a controller
    double chat_scroll = 0;
    Uint32 chat_scroll_at = 0, chat_repeat_at = 0,
           chat_anim_at = 0; // the log's scroll in pixels, eased towards its goal
    uint32_t chat_seen_serial = 0, chat_slid_serial = 0;
    size_t chat_seen_users = 0;
    bool chat_seen_online = false, chat_seen_up = false;
    std::map<std::pair<SDL_Renderer*, uint32_t>, SDL_Texture*> chat_cards;
    std::map<SDL_Renderer*, SDL_Texture*> chat_pads, chat_sheets;
    bool key_accents = false, key_stamps = false, key_focus_visible = true;
    // Icon sizes in the sheet: interface icons, then the four room plans, then the stamps.
    static constexpr int chat_cells[pictochat::ui_icon_count] = {26, 26, 24, 24, 28, 22, 22,
                                                                 20, 22, 52, 52, 52, 52, 30};
    static constexpr int chat_stamp_cell = 56, chat_tail = 16;

    static Color chat_ink(int index) {
        uint32_t c = pictochat::inks[size_t(index) % pictochat::ink_count];
        return {uint8_t(c & 255), uint8_t((c >> 8) & 255), uint8_t((c >> 16) & 255)};
    }

    static Color chat_hue(float degrees) {
        uint32_t c = pictochat::hue_colour(degrees);
        return {uint8_t(c & 255), uint8_t((c >> 8) & 255), uint8_t((c >> 16) & 255)};
    }

    // The colour that dresses the pad: yours, or the launcher's accent while you have not chosen one.
    Color chat_tint() const { return chat.colour_auto ? theme.at("accent") : ds_colours[size_t(chat.colour)].rgb; }

    int chat_accent_index() const;
    fs::path chat_helper_script() const;
    void chat_save_profile();
    void open_pictochat();
    void close_pictochat();
    // ---- textures: messages, the live pad and one sheet of icons ----
    SDL_Texture* chat_upload(SDL_Renderer* r, const std::vector<uint32_t>& pixels, int w, int h, bool blend);
    SDL_Texture* chat_card(SDL_Renderer* r, const pictochat::Entry& entry);
    SDL_Texture* chat_pad_texture(SDL_Renderer* r);

    static int chat_cell(int id) { return id < pictochat::ui_icon_count ? chat_cells[id] : chat_stamp_cell; }

    static int chat_sheet_left(int id) {
        int x = 0;
        for (int i = 0; i < id; i++) {
            x += chat_cell(i);
        }
        return x;
    }

    // The icons and stamps are drawn once from their outlines as white shapes that take any colour.
    SDL_Texture* chat_sheet(SDL_Renderer* r);
    // id 0-12: interface icons; stamps are drawn with id = ui_icon_count + stamp.
    void chat_icon(SDL_Renderer* r, int id, int cx, int cy, Color ink);
    // ---- drawing helpers ----
    bool chat_down(const pictochat::Box& b) const;
    void chat_brackets(SDL_Renderer* r, int x, int y, int w, int h, Color c, int grow);
    // A raised key or button; `lit` fills it with the pad's colour.
    void chat_key_face(SDL_Renderer* r, const SDL_Rect& b, int radius, bool lit, bool down, bool enabled = true);
    void chat_button(SDL_Renderer* r, int y, const pictochat::Box& box, bool lit, bool enabled, int icon,
                     const std::string& text = "", Color* ink_out = nullptr);
    void chat_footer(SDL_Renderer* r, int y, const std::string& left, const std::string& right,
                     const std::string& middle);
    // ---- the keyboard, shared with search and every text field ----
    std::vector<std::vector<KeyboardKey>> keyboard_rows() const;
    void keyboard_clamp();
    bool key_down(const SDL_Rect& b) const;
    void draw_keyboard(SDL_Renderer* r, int y, const std::vector<std::vector<KeyboardKey>>& rows, bool show_focus);
    void keyboard_apply(const KeyboardKey& key);
    void keyboard_choose();
    // Controller: move over the keys, as in search.
    void keyboard_move(int code);
    bool keyboard_touch(int x, int y);
    // ---- the lobby ----
    void chat_enter_naming();
    void chat_finish_name(bool keep);
    void chat_set_colour(int chip); // chip 0 follows the accent, 1-16 are the DS colour
    void chat_join(int room);
    void chat_leave_room();
    void chat_lobby_bottom(SDL_Renderer* r, int y);
    void chat_naming_bottom(SDL_Renderer* r, int y);
    void chat_lobby_top(SDL_Renderer* r, int y);
    // ---- the room: lower screen ----
    // Screen coordinates on the (enlarged) pad, mapped back to the message canvas.
    std::pair<int, int> chat_pad_point(int x, int y) const;
    void chat_room_bottom(SDL_Renderer* r, int y);
    void chat_bottom(SDL_Renderer* r, int y);
    // ---- the room: upper screen ----
    static constexpr float chat_log_scale = .9f; // message cards on the upper screen

    static int chat_entry_height(const pictochat::Entry& e) { return e.notice.empty() ? 124 : 34; }

    // What the upper screen depends on. While the pad is being drawn on, or the lobby's brackets breathe,
    // the upper screen is skipped as long as this has not changed (and at least every 15 s, for the clock).
    std::string chat_top_seen;
    // The library's upper screen repaints only when something it shows has
    // changed (and at least every two seconds as a safety net): transitions
    // and browsing animate the lower screen alone, so the top panel's draw and
    // present are usually skipped. An empty signature means "always draw".
    std::string top_seen;
    Uint32 top_drawn_at = 0;
    uint64_t top_skips = 0;
    std::string top_signature(Uint32 now);
    std::string chat_top_signature() const;
    double chat_scroll_goal() const;
    double chat_content_height() const;
    void chat_top(SDL_Renderer* r, int y);
    // ---- input ----
    void chat_type(const std::string& piece);
    void chat_send();
    bool chat_event(const SDL_Event& e);
    void chat_press(int x, int y);
    void chat_scroll_step(int direction); // +1 towards older message
    void chat_drag(int x, int y);
    void chat_release();
    void chat_action(int code);
    void poll_chat();
    void begin_launch_exit(bool handoff, Uint32 now);
    void cancel_launch();
    void finish_launch(bool reopen);
    void start_launch_runner(Uint32 now);
    void start_media_runner(Uint32 now);
    void launch_media();                // the Media tile: rgds-media on both panels, as a game is started
    bool media_launch = false;          // the launch running is RG DS Media's
    bool launching_app = false;         // an app (system apps): it opens at once, without a game's launch show
    mutable int media_found = -1;       // the program is installed (-1: not looked yet)
    mutable int media_index_found = -1; // ...and new enough for `--index` (the shelves in the launcher)
    void media_home_top(SDL_Renderer* r, int y);
    void poll_launch(Uint32 now);
    void stop_launch();
    void action(int code);
    void touch(int x, int y);
    int cover_hit(int x, int y);
    LibraryViewport browser_list;
    bool browser_list_touch = false, browser_rail = false, browser_hover = false;
    int browser_scroll_start = 0, browser_grab = 0;
    void pointer_begin(int x, int y);
    void pointer_move(int x, int y);
    void pointer_end(int x, int y);
    bool mouse_position(Uint32 window, int& x, int& y);
    void raw_touch(const TouchPoint& point, Uint32 now);
    MainlineControls mainline_controls;
    std::set<SDL_JoystickID> mainline_pads;
    void event(SDL_Event e);
    void handle_input(const SDL_Event& e);

public:
    App(Options options)
        : o(std::move(options)), theme(default_theme()),
          rounded(s, o.app.empty() ? fs::path("assets/fonts") : o.app / "assets/fonts"), media(s), shader_preview(s),
          system(o.preview, o.app, o.data), probe(o.probe) {
        launch_profile.mark("sdl-library-loaded");
        if (o.themes.empty()) {
            o.themes = o.app.empty() ? fs::path("themes/default") : o.app / "themes/default";
        }
        if (!o.boot_startup) {
            shaders = load_shaders(o.app.empty() ? fs::path("assets/shaders/catalog.tsv")
                                                 : o.app / "assets/shaders/catalog.tsv");
        }
        launch_profile.mark("shaders-loaded");
        if (o.preferences.empty()) {
            o.preferences = o.data.empty() ? fs::path("build/dev/preferences.ini") : o.data / "preferences.ini";
        }
        if (o.data.empty()) {
            o.data = o.preferences.parent_path();
        }
        library_cache.reset(o.data);
        if (o.system_preferences.empty()) {
            o.system_preferences = o.preferences.parent_path() / "system.ini";
        }
        // Set after system.ini, which is the handheld's: the look and language below are the player's.
        o.player = player_root(o.data);
        look_follows_player = o.preferences == o.data / "preferences.ini";
        if (look_follows_player) {
            o.preferences = o.player / "preferences.ini";
        }
        profiles.load(o.data);
        if (o.boot_startup && profiles.honour_pin_reset()) {
            status = "The owner's PIN was removed.";
        }
        welcome_active = o.first_run && o.boot_startup && !o.usb_drive_screen && welcome_needed();
        if (welcome_active) {
            o.boot_warning = false; // setup says what that screen says, once
        }
        if (!o.boot_startup && (!o.game_menu || o.preview)) {
            refresh_system();
            system_preferences.brightness = hardware.brightness_percent;
            brightness_applied = hardware.brightness_percent;
        }
        launch_profile.mark("system-probed");
        if (!o.boot_startup && !o.preview && !probe && !o.game_menu && hardware.volume &&
            !system.set("volume", hardware.volume_percent)) {
            status = "Could not apply volume";
        }
        launch_profile.mark("volume-applied");
        if (!o.boot_warning) {
            load_system_configuration();
        }
        if (o.boot_startup && !o.preview && !o.usb_drive_screen) {
            SystemControls::read_battery(hardware);
        }
        launch_profile.mark("system-configuration-loaded");
        preferences.dark = dark_theme_file(o.theme);
        read_look();
        launch_profile.mark("preferences-loaded");
        locale.load(asset_path("locales"), preferences.language);
        rounded.prefer(preferences.language);
        launch_profile.mark("locale-loaded");
        if (!o.mode.empty()) {
            preferences.dark = o.mode == "dark";
        }
        if (!o.font.empty()) {
            preferences.pixel = o.font == "pixel";
        }
        if (!o.boot_startup || !preferences.pixel) {
            check_fonts(o.boot_startup || o.game_menu);
        }
        launch_profile.mark("fonts-checked");
        try {
            reload_themes();
        } catch (const std::exception& e) {
            std::cerr << "Theme fallback: " << e.what() << std::endl;
            theme = preferences.dark ? default_dark_theme() : default_theme();
            status = "DEFAULT THEME - CHECK LOG";
        }
        if (o.boot_startup) {
            settings.page = o.boot_warning ? Page::BootWarning : Page::Library;
            home_menu = true;
        } else {
            launch_profile.mark("themes-loaded");
            session_initialized = true;
            if (!o.game_menu) {
                apply_games_card(); // the second card's folders, as begin_library_scan adds them
            }
            const auto games = o.game_menu ? std::vector<Game>{} : scan(o.roots);
            launch_profile.mark("library-scanned", int(games.size()));
            load_library(games);
        }
        launch_profile.mark("configuration-ready");
    }

    ~App() {
        stop_microphone();
        stop_launch();
        if (o.boot_ready_fd >= 0) {
            ::close(o.boot_ready_fd);
        }
        stop_library_scan();
        stop_worker();
        std::fill(password.begin(), password.end(), '\0');
        close();
    }

    void finish_managed_menu(int result) {
#ifdef __linux__
        const char* driver = s.GetCurrentVideoDriver();
        if (!o.game_menu || o.preview || embedded_menu || !std::getenv("RGDS_SYSTEM_MANAGED") || !driver ||
            std::string(driver) != "wayland") {
            return;
        }
        // The vendor EGL driver waits a full second per window for buffers
        // during destruction. This is a terminating, session-owned helper:
        // finish durable work and reap children, then let process exit close
        // its Wayland connection and release its GPU resources.
        // The parent retains game-input ownership until it reaps this process.
        stop_launch();
        stop_library_scan();
        stop_worker();
        flush_return_controls();
        flush_brightness();
        flush_volume();
        system.finish();
        overlay.close();
        std::cout.flush();
        std::cerr.flush();
        _exit(result);
#else
        (void)result;
#endif
    }

    int run();
};

// Out-of-line App members, split by screen.
#include "launcher/settings_screen.hpp"
#include "launcher/settings_picker.hpp"
#include "launcher/storage_view.hpp"
#include "launcher/input_handling.hpp"
#include "launcher/status_bar.hpp"
#include "launcher/ui_widgets.hpp"
#include "launcher/library_pickers.hpp"
#include "launcher/render_assets.hpp"
#include "launcher/key_hints_pills.hpp"
#include "launcher/update_progress.hpp"
#include "launcher/frame_draw.hpp"
#include "launcher/game_launch.hpp"
#include "launcher/media_launch.hpp"
#include "launcher/view_transitions.hpp"
#include "launcher/touch_kinetics.hpp"
#include "launcher/menu_sounds.hpp"
#include "launcher/library_boot.hpp"
#include "launcher/systems_play.hpp"
#include "launcher/port_menu.hpp"
#include "launcher/port_files_screen.hpp"
#include "launcher/return_gestures.hpp"
#include "launcher/network_menu.hpp"
#include "launcher/homebrew_screen.hpp"
#include "launcher/store_screen.hpp"
#include "launcher/gallery_slots.hpp"
#include "launcher/album_screen.hpp"
#include "launcher/files_screen.hpp"
#include "launcher/photo_screen.hpp"
#include "launcher/rewind_menu.hpp"
#include "launcher/microphone.hpp"
#include "launcher/switcher_search.hpp"
#include "launcher/game_settings.hpp"
#include "launcher/worker_service.hpp"
#include "launcher/library_navigation.hpp"
#include "launcher/game_preferences.hpp"
#include "launcher/artwork_actions.hpp"
#include "launcher/text_edit.hpp"
#include "launcher/appearance.hpp"
#include "launcher/world_layout.hpp"
#include "launcher/world_detail.hpp"
#include "launcher/world_scene.hpp"
#include "launcher/world_unlock.hpp"
#include "launcher/world_menu.hpp"
#include "launcher/world_puzzles.hpp"
#include "launcher/world_play.hpp"
#include "launcher/ds_profile_ui.hpp"
#include "launcher/system_settings.hpp"
#include "launcher/state_persistence.hpp"
#include "launcher/boot_screens.hpp"
#include "launcher/welcome_screen.hpp"
#include "launcher/run_loop.hpp"
#include "launcher/update_banner.hpp"
#include "launcher/pictochat_screen.hpp"
#include "launcher/music_screen.hpp"
#include "launcher/media_shelf.hpp"
#include "launcher/voice_toy_screen.hpp"
#include "launcher/toast_screen.hpp"
#include "launcher/control_center_screen.hpp"
#include "launcher/beam_screen.hpp"
#include "launcher/nearby_screen.hpp"
#include "launcher/panels.hpp"
#include "launcher/home_tiles.hpp"
#include "launcher/home_editor.hpp"
#include "launcher/home_screen.hpp"
#include "launcher/lite_screen.hpp"
#include "launcher/library_screen.hpp"
#include "launcher/colours_screen.hpp"
#include "launcher/profiles_screen.hpp"
#include "launcher/kid_home_screen.hpp"
#include "launcher/cheats_screen.hpp"
#include "launcher/shader_screen.hpp"
#include "launcher/controls_editor.hpp"
#include "launcher/keyboard_screen.hpp"
#include "launcher/game_info_screen.hpp"
#include "launcher/playtime_screen.hpp"
#include "launcher/journal_screen.hpp"
#include "launcher/passport_screen.hpp"
#include "launcher/battery_screen.hpp"
#include "launcher/stick_screen.hpp"
#include "launcher/start_screen.hpp"
#include "launcher/addons_screen.hpp"
#include "launcher/filter_sheet.hpp"
#include "launcher/library_zoom_screen.hpp"
#include "launcher/systems_grid.hpp"

static int self_test() {
    auto root = fs::temp_directory_path() / ("rgds-model-" + std::to_string(getpid()));
    fs::create_directories(root / "sub");
    std::ofstream(root / "B.nds").put('x');
    std::ofstream(root / "sub/A.DSI").put('x');
    std::ofstream(root / "ignore.txt").put('x');
    std::ofstream(root / "C.zip").put('x');
    auto games = scan({root, root / "sub"});
    Model m;
    m.games = games;
    m.move(-1);
    bool ok = games.size() == 3 && games[0].title == "A" && m.selected == 2;
    m.move(1);
    ok = ok && m.selected == 0;
    int offered = 0;
    for (int i = 0; i < core_count; i++) {
        offered += core_offered(i);
    }
    for (int i = 0; i < offered; i++) {
        m.next_core();
        ok = ok && core_offered(int(m.core));
    }
    ok = ok && m.core == unsigned(dscore_core);
    Model empty;
    empty.move(-99);
    ok = ok && empty.selected == 0;
    // An arcade folder lists the sets a core here runs, by their titles: not a board's BIOS, not an unknown zip. A
    // vertical set (Galaga) gets the two-screens mark: it stands over both panels.
    fs::create_directories(root / "arcade");
    for (const char* set : {"galaga", "punchout", "neogeo", "notaset"}) {
        std::ofstream(root / "arcade" / (std::string(set) + ".zip")).put('x');
    }
    const auto arcade = scan_system({root / "arcade"}, "arcade");
    ok = ok && arcade.size() == 2 && arcade[0].title == "Galaga (Namco rev. B)" && arcade[1].title == "Punch-Out!!" &&
         arcade_catalog().at("galaga").vertical() && arcade_catalog().at("neogeo").bios();
    { // The 3DS shelf also finds installed homebrew for the selected profile.
        const auto roms = root / "roms/3ds", player = root / "userdata";
        const auto homebrew = tanuki_homebrew_folder(player) / "emerald3ds";
        fs::create_directories(roms);
        fs::create_directories(homebrew);
        std::ofstream(roms / "Retail.cci").put('x');
        for (const char* file : {"Emerald3DS.3dsx", "emerald3ds.pak", "resources.zip", "._Emerald3DS.3dsx"}) {
            std::ofstream(homebrew / file).put('x');
        }
        const auto installed = scan_system({roms}, "3ds", player);
        ok = ok && installed.size() == 2 && installed[0].path == fs::canonical(homebrew / "Emerald3DS.3dsx") &&
             installed[1].path == fs::canonical(roms / "Retail.cci") &&
             scan_system({roms}, "3ds", player / "profiles/p1").size() == 1 && scan_system({}, "3ds", player).empty();
    }
    { // A file another system shares counts for a system only in its own folder; the player's system on a shared shelf.
        const fs::path r = "/data/roms";
        ok = ok && system_for_path(r / "psx/Game.cue") == "psx" && system_for_path(r / "Game.cue") == "psx" &&
             system_for_path(r / "ps2/Game.iso") == "ps2" && system_for_path(r / "ps2/Game.chd") == "ps2" &&
             system_for_path(r / "psp/Game.iso") == "psp" && system_for_path(r / "md/Game.bin") == "md" &&
             system_for_path(r / "segacd/Game.cue") == "md" && system_for_path(r / "pcecd/Game.chd") == "pce" &&
             system_for_path(r / "msx/Game.rom") == "msx" && system_for_path(r / "cpc/Game.dsk") == "cpc" &&
             system_for_path(r / "amstrad/Game.sna") == "cpc" && system_for_path(r / "Game.cdt") == "cpc" &&
             system_for_path(r / "easyrpg/Game/RPG_RT.ldb") == "easyrpg" &&
             system_for_path(r / "RPG Maker/Game.zip") == "easyrpg" &&
             system_for_path(r / "Game.easyrpg") == "easyrpg" && system_for_path(r / "Knight-Blade.mkxpz") == "mkxpz" &&
             system_for_path(r / "mkxpz/Crysalis.zip") == "mkxpz" && system_for_path(r / "Game.apk") == "android" &&
             system_for_path(r / "intellivision/Game.rom") == "intellivision" &&
             system_for_path(r / "pce/Game.zip") == "pce" && system_for_path(r / "zx/Game.dsk") == "zx" &&
             system_for_path(r / "nds/Game.zip") == "nds" && system_for_path(r / "pico8/Cart.p8.png") == "pico8" &&
             system_for_path(r / "nes/cover.png") == "nds" && system_for_path(r / "dc/Game.chd") == "dc" &&
             system_for_path(r / "Dreamcast/Game.cue") == "dc" && system_for_path(r / "Game.gdi") == "dc" &&
             system_for_path(r / "saturn/Game.chd") == "saturn" &&
             system_for_path(r / "Sega Saturn/Game.iso") == "saturn" &&
             system_for_path(r / "SS/Game.cue") == "saturn" && system_for_path(r / "saturn/Game.zip") == "saturn" &&
             system_for_path(r / "dos/Doom.zip") == "dos" && system_for_path(r / "MS-DOS/Game.cue") == "dos" &&
             system_for_path(r / "Game.dosz") == "dos" && system_for_path(r / "Game.zip") == "nds" &&
             system_for_path(r / "Game.vb") == "vb" && system_for_path(r / "Virtual Boy/Game.bin") == "vb" &&
             system_for_path(r / "arcade/punchout.zip") == "arcade" && system_for_path(r / "Game.swf") == "flash" &&
             system_for_path(r / "flash/Game.zip") == "flash" &&
             system_for_path(r / "Flashpoint/Game.zip") == "flash" &&
             system_for_path(r / "MAME/vstennis.zip") == "arcade" && system_for_path(r / "Game.a78") == "atari7800" &&
             system_for_path(r / "atari7800/Game.bin") == "atari7800" &&
             system_for_path(r / "Atari 5200/Game.bin") == "atari5200" &&
             system_for_path(r / "Game.a52") == "atari5200" && system_for_path(r / "Game.lnx") == "lynx" &&
             system_for_path(r / "lynx/Game.zip") == "lynx" && system_for_path(r / "Game.wsc") == "wonderswan" &&
             system_for_path(r / "WonderSwan Color/Game.zip") == "wonderswan" &&
             system_for_path(r / "Game.ngc") == "ngp" && system_for_path(r / "ngpc/Game.zip") == "ngp" &&
             system_for_path(r / "atari2600/Game.bin") == "atari";
        ok = ok && play_subsystem(r / "md/Game.cue", "md") == "segacd" &&
             play_subsystem(r / "md/Game.bin", "md") == "md" && system_for_path(r / "pico/Game.md") == "pico" &&
             system_for_path(r / "Sega Pico/Game.bin") == "pico" && system_for_path(r / "pico/Game.zip") == "pico" &&
             system_for_path(r / "md/Game.md") == "md" && play_subsystem(r / "pico/Game.md", "pico") == "pico" &&
             play_subsystem(r / "segacd/Game.zip", "md") == "segacd" &&
             play_subsystem(r / "pce/Game.zip", "pce") == "pce" &&
             play_subsystem(r / "pce/Game.ccd", "pce") == "pcecd" && play_subsystem(r / "sms/Game.sg", "sms") == "sg";
    }
    // A second card (games_card.hpp): the stock firmware's Roms folders and ours, as library roots by shelf; their
    // games are each system's, PICO in the stock layout is PICO-8.
    {
        const fs::path c = root / "card";
        for (const char* folder : {"Roms/NDS", "Roms/SFC", "Roms/MDCD", "Roms/PICO", "Roms/PS", "Roms/A2600",
                                   "Roms/3DS", "Roms/Unknown", "Roms/.Trash"}) {
            fs::create_directories(c / folder);
        }
        std::ofstream(c / "Roms/MDCD/Game.cue") << "FILE \"Game.bin\" BINARY\n";
        std::ofstream(c / "Roms/MDCD/Game.bin").put('x');
        std::ofstream(c / "Roms/PICO/Cart.p8.png").put('x');
        std::ofstream(c / "Roms/A2600/Game.bin").put('x');
        const auto folders = games_card_folders(c, {"snes", "md", "pico8", "psx", "atari"});
        const std::vector<std::pair<std::string, fs::path>> expected = {
            {"atari", c / "Roms/A2600"}, {"md", c / "Roms/MDCD"}, {"nds", c / "Roms/NDS"},
            {"pico8", c / "Roms/PICO"},  {"psx", c / "Roms/PS"},  {"snes", c / "Roms/SFC"}};
        ok = ok && folders == expected;
        const auto md = scan_system({c / "Roms/MDCD"}, "md"), p8 = scan_system({c / "Roms/PICO"}, "pico8"),
                   atari = scan_system({c / "Roms/A2600"}, "atari");
        ok = ok && md.size() == 1 && md[0].path.filename() == "Game.cue" &&
             play_subsystem(md[0].path, "md") == "segacd" && p8.size() == 1 && p8[0].title == "Cart" &&
             atari.size() == 1 && system_for_path(c / "roms/pico/Game.md") == "pico" &&
             system_for_path(c / "Roms/FC/Game.zip") == "nes" && system_for_path(c / "Roms/PS/Game.pbp") == "psx" &&
             system_for_path(c / "Roms/GG/Game.zip") == "sms" && system_for_path(c / "Roms/SFC/Game.zip") == "snes";
        ok = ok && games_card_folders(root / "nothing", {"md"}).empty();
        const auto card = parse_games_card("point=" + c.string() + "\ndevice=/dev/mmcblk2p1\nfs=exfat\nid=1\n");
        ok = ok && card && card->point == c && card->fs == "exfat" && !parse_games_card("point=/nowhere/at/all\n") &&
             !parse_games_card("");
    }
    { // One IMA ADPCM block of rising nibbles must decode to a rising ramp of the declared length.
        std::vector<uint8_t> wav = {'R', 'I', 'F', 'F', 0, 0, 0,    0, 'W', 'A', 'V',  'E',  'f',  'm',
                                    't', ' ', 20,  0,   0, 0, 0x11, 0, 1,   0,   0,    0x7d, 0,    0,
                                    0,   0,   0,   0,   8, 0, 4,    0, 2,   0,   9,    0,    'd',  'a',
                                    't', 'a', 8,   0,   0, 0, 0,    0, 0,   0,   0x77, 0x77, 0x77, 0x77};
        auto track = decode_ima_adpcm(wav);
        bool rising = track.samples.size() == 9 && track.rate == 32000;
        for (size_t i = 1; rising && i < track.samples.size(); i++) {
            rising = track.samples[i] > track.samples[i - 1];
        }
        ok = ok && rising && decode_ima_adpcm({'R', 'I', 'F', 'F'}).empty();
    }
    fs::remove_all(root);
    std::cout << (ok ? "Library, deduplication, navigation and engine selection passed." : "Model test failed.")
              << std::endl;
    return ok ? 0 : 1;
}

int main(int argc, char** argv) {
    launch_profile.start();
    // A headless run (the tests, screenshots) has no business making noise on the developer's speakers.
    if (const char* video = std::getenv("SDL_VIDEODRIVER"); video && std::string(video) == "dummy") {
        setenv("SDL_AUDIODRIVER", "dummy", 0);
    }
    try {
        if (argc > 1 && std::string(argv[1]) == "--scan-library") {
            std::vector<fs::path> roots;
            for (int i = 2; i < argc; i++) {
                if (std::string(argv[i]) != "--rom-dir" || ++i >= argc) {
                    throw std::runtime_error("Invalid library scan arguments");
                }
                roots.emplace_back(argv[i]);
            }
            for (const auto& game : scan(roots)) {
                auto path = game.path.string();
                std::cout.write(path.data(), path.size());
                std::cout.put('\0');
                std::cout.write(game.title.data(), game.title.size());
                std::cout.put('\0');
            }
            return std::cout ? 0 : 1;
        }
        if (argc > 1 && std::string(argv[1]) == "--restore-controls") {
            if (argc != 8) {
                throw std::runtime_error("Invalid return-control arguments");
            }
            setenv("RGDS_SYSTEM_MANAGED", "1", 1);
            SystemControls controls(false, fs::path(argv[2]), fs::path(argv[3]));
            const std::array<const char*, 4> names = {"volume", "brightness", "power", "lid"};
            const std::array<int, 4> minimum = {0, 5, 0, 0}, maximum = {100, 100, 3, 1};
            int failures = 0;
            for (int i = 0; i < 4; i++) {
                size_t end = 0;
                std::string raw = argv[4 + i];
                int value = std::stoi(raw, &end);
                if (end != raw.size() || (value != -1 && (value < minimum[i] || value > maximum[i]))) {
                    throw std::runtime_error("Invalid return-control value");
                }
                if (value >= 0 && !controls.set(names[i], value)) {
                    failures |= 1 << i;
                    std::cerr << "Could not restore " << names[i] << std::endl;
                }
            }
            return failures;
        }
        Options o;
        if (const char* top = std::getenv("RGDS_TOP_DISPLAY")) {
            o.top = top;
        }
        if (const char* bottom = std::getenv("RGDS_BOTTOM_DISPLAY")) {
            o.bottom = bottom;
        }
        if (const char* platform = std::getenv("RGDS_SESSION_PLATFORM")) {
            o.independent = std::string(platform) == "independent";
        }
        if (const char* profile = std::getenv("RGDS_INPUT_PROFILE")) {
            o.mainline = o.independent && std::string(profile) == "mainline-rg-ds";
        }
        if (const char* os = std::getenv("RGDS_OS")) {
            o.rgds_os = o.independent && std::string(os) == "1";
        }
        if (const char* card = std::getenv("RGDS_GAMES_CARD_STATE")) {
            o.games_card = card; // games_card.hpp
        }
        o.executable = fs::absolute(argv[0]);
        for (int i = 1; i < argc; i++) {
            std::string arg = argv[i];
            auto value = [&]() {
                if (++i >= argc) {
                    throw std::runtime_error("Missing value for " + arg);
                }
                return std::string(argv[i]);
            };
            if (arg == "--self-test") {
                return self_test();
            }
            if (arg == "--preview") {
                o.preview = true;
            } else if (arg == "--probe") {
                o.probe = true;
            } else if (arg == "--game-menu") {
                o.game_menu = true;
            } else if (arg == "--game-keyboard") {
                o.game_menu = true;
                o.keyboard_frame = value();
                o.keyboard_response = value();
                o.keyboard_max_units = std::stoi(value());
                o.keyboard_validation = std::stoi(value());
                o.keyboard_masked = value() == "1";
                o.keyboard_parent = std::stoi(value());
                if (o.keyboard_frame.empty() || o.keyboard_response.empty() || o.keyboard_max_units < 1 ||
                    o.keyboard_max_units > 256 || o.keyboard_validation < 0 || o.keyboard_validation > 4 ||
                    o.keyboard_parent < 2) {
                    throw std::runtime_error("Invalid game keyboard request");
                }
            } else if (arg == "--keyboard-hint") {
                o.keyboard_hint = value();
            } else if (arg == "--keyboard-must-answer") {
                o.keyboard_must_answer = true;
            } else if (arg == "--port-menu") {
                o.game_menu = o.port_menu = true; // beside a PortMaster port
            } else if (arg == "--game-switcher") {
                o.game_switcher = true;
                o.game_menu = true;
            } else if (arg == "--game-core") {
                o.game_core = value();
            } else if (arg == "--game-rom") {
                o.game_rom = value();
            } else if (arg == "--game-system") {
                o.game_system = value();
            } else if (arg == "--allow-launch") {
                o.allow_launch = true;
            } else if (arg == "--watch-assets") {
                o.watch_assets = true;
            } else if (arg == "--settings") {
                o.settings = true;
            } else if (arg == "--home") {
                o.home = true;
            } else if (arg == "--library") {
                o.library = true;
            } else if (arg == "--boot-warning") {
                o.boot_warning = true;
            } else if (arg == "--usb-drive-screen") {
                o.usb_drive_screen = o.boot_warning = true;
            }
            // RG DS OS: the data partition could not be mounted (usr/libexec/rgds/session)
            else if (arg == "--card-problem") {
                o.card_problem = o.boot_warning = true;
            } else if (arg == "--boot-startup") {
                o.boot_startup = true;
            } else if (arg == "--first-run") {
                o.first_run = true;
            } else if (arg == "--boot-ready-fd") {
                auto raw = value();
                size_t end = 0;
                o.boot_ready_fd = std::stoi(raw, &end);
                if (end != raw.size() || o.boot_ready_fd < 3) {
                    throw std::runtime_error("Invalid boot notification descriptor");
                }
            } else if (arg == "--cache-report") {
                o.cache_report = value();
            } else if (arg == "--touch-recording") {
                o.touch_recording = value();
            } else if (arg == "--section") {
                o.section = value();
            } else if (arg == "--mode") {
                o.mode = value();
            } else if (arg == "--font") {
                o.font = value();
            } else if (arg == "--preferences") {
                o.preferences = value();
            } else if (arg == "--system-preferences") {
                o.system_preferences = value();
            } else if (arg == "--themes") {
                o.themes = value();
            } else if (arg == "--input-script") {
                o.input_script = value();
            } else if (arg == "--frames") {
                o.frames = std::stoi(value());
            } else if (arg == "--seconds") {
                o.seconds = std::stoi(value());
            } else if (arg == "--until-idle") {
                o.until_idle = true; // tests: --seconds is then the longest a run may take (App::at_rest)
            } else if (arg == "--theme") {
                o.theme = value();
            } else if (arg == "--screenshot") {
                o.screenshot = value();
            } else if (arg == "--rom-dir") {
                o.roots.emplace_back(value());
            } else if (arg == "--music-dir") {
                o.music_dirs.emplace_back(value());
            } else if (arg == "--games-card") {
                o.games_card = value();
            } else if (arg == "--system-dir") {
                const std::string entry = value();
                const auto eq = entry.find('=');
                if (eq == std::string::npos || system_info(entry.substr(0, eq)).id != entry.substr(0, eq) ||
                    entry.substr(0, eq) == "nds") {
                    throw std::runtime_error("--system-dir needs gba=, gbc= or gb= and a folder");
                }
                std::string shelf = entry.substr(0, eq);
                fs::path folder = entry.substr(eq + 1);
                // A session from before the Apps system passes the apps folder as ports=…/apps.
                const auto named = folder.filename().empty() ? folder.parent_path().filename() : folder.filename();
                if (shelf == "ports" && lower(named.string()) == "apps") {
                    shelf = "apps";
                }
                o.system_roots.emplace_back(shelf, folder);
            } else if (arg == "--app") {
                o.app = value();
                arcade_catalog_file() = o.app / "assets/arcade/sets.tsv";
            } else if (arg == "--data") {
                o.data = value();
            } else if (arg == "--state") {
                o.state = value();
            } else if (arg == "--top-display") {
                o.top = value();
            } else if (arg == "--bottom-display") {
                o.bottom = value();
            } else if (arg == "--help") {
                std::cout
                    << "RGDS: --preview | --probe [--seconds 90] | --allow-launch --app DIR --data DIR\n"
                    << "--rom-dir DIR (repeatable), --theme FILE, --frames N, --screenshot FILE.bmp\n"
                    << "--watch-assets (reload theme on save), --state FILE (remember selection/core)\n"
                    << "--home | --library (category menu or game-list preview)\n"
                    << "--boot-warning (optional direct-boot touch-to-continue screen)\n"
                    << "--boot-startup (direct startup with deferred scan and hardware work)\n"
                    << "--cache-report PATH (development asset-cache counters)\n"
                    << "--touch-recording FILE (preview Linux AArch64 evdev capture)\n"
                    << "--settings [--section theme|brightness|power|battery|passport|library|sound|connectivity|system|controls]\n"
                    << "--game-menu --game-core rgds-experimental|rgds-play [--game-rom FILE] [--game-system ID]\n"
                    << "--mode light|dark --font rounded|pixel --preferences FILE --themes DIR\n"
                    << "--system-preferences FILE (power, brightness and menu sleep)\n"
                    << "--input-script FILE (desktop-only timed key/tap events)\n"
                    << "--top-display NAME/INDEX --bottom-display NAME/INDEX\n";
                return 0;
            } else {
                throw std::runtime_error("Unknown option: " + arg);
            }
        }
        if (o.probe && !o.seconds) {
            o.seconds = 90;
        }
        if (!o.mode.empty() && o.mode != "light" && o.mode != "dark") {
            throw std::runtime_error("Mode must be light or dark");
        }
        if (!o.font.empty() && o.font != "rounded" && o.font != "pixel") {
            throw std::runtime_error("Font must be rounded or pixel");
        }
        if (!o.preview && !o.input_script.empty()) {
            throw std::runtime_error("Input scripts are only available in desktop preview");
        }
        if (!o.preview && !o.touch_recording.empty()) {
            throw std::runtime_error("Touch recordings are only available in desktop preview");
        }
        if (o.boot_warning) {
            o.boot_startup = true;
        }
        if (o.boot_ready_fd >= 0) {
            int kind = 0;
            socklen_t length = sizeof(kind);
            if (!o.boot_startup || getsockopt(o.boot_ready_fd, SOL_SOCKET, SO_TYPE, &kind, &length) != 0 ||
                kind != SOCK_STREAM) {
                throw std::runtime_error("Boot notification needs a managed startup socket");
            }
            if (fcntl(o.boot_ready_fd, F_SETFD, FD_CLOEXEC) < 0 || fcntl(o.boot_ready_fd, F_SETFL, O_NONBLOCK) < 0) {
                throw std::runtime_error("Cannot configure boot notification socket");
            }
        }
        if (o.boot_startup && (o.probe || o.game_menu || o.settings)) {
            throw std::runtime_error("Boot startup is a home startup option");
        }
        if (o.seconds < 0 || o.frames < 0) {
            throw std::runtime_error("Frames and seconds must be nonnegative");
        }
        if (!o.keyboard_response.empty()) { // the engine reads the menu and volume keys itself
            setenv("RGDS_SYSTEM_MANAGED", "1", 1);
            setenv("RGDS_VOLUME_EXTERNAL", "1", 1);
            setenv("RGDS_MENU_EXTERNAL", "1", 1);
            unsetenv("RGDS_TOUCH_GRAB");
        }
        std::signal(SIGTERM, on_signal);
        std::signal(SIGINT, on_signal);
        crash::install((o.data.empty() ? fs::path("build/dev") : o.data) / "logs",
                       o.game_menu ? "game-menu" : "launcher", o.app.filename().string());
        launch_profile.mark("arguments-ready");
        App app(std::move(o));
        int result = app.run();
        app.finish_managed_menu(result);
        return result;
    } catch (const std::exception& e) {
        std::cerr << "RGDS: " << e.what() << std::endl;
        crash::record_exception("exception", e.what());
        return 1;
    }
}
