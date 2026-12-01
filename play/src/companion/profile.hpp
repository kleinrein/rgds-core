// SPDX-License-Identifier: GPL-3.0-or-later
// What the companion screen knows about one game, read from a profile file
// (profiles/<system>/<name>.ini). Profiles are data: a new game, or a fix to
// an old one, needs no rebuild.
#pragma once
#include "core/core.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace play {

struct Step {
    uint32_t buttons = 0;
    int frames = 1;
};

// A value read from the game: mem8[03000BDE], mem16[...], mem32[...], with an
// optional "& mask".
struct Ref {
    uint32_t address = 0;
    int size = 1;
    uint32_t mask = 0xFFFFFFFFu;

    uint32_t read(Core& core) const { return peek_address(core, address, size) & mask; }
};

// ref == v | w | ...,  ref != v,  ref in lo..hi; joined with "and".
struct Condition {
    struct Term {
        Ref ref;

        enum Op {
            Eq,
            Ne,
            In
        } op = Eq;

        std::vector<uint32_t> values; // Eq/Ne: any of; In: lo, hi
    };

    std::vector<Term> terms;

    bool empty() const { return terms.empty(); }

    bool match(Core& core) const;
    // What each term reads now ("mem16[04000008]=0700 ..."), for the log.
    std::string describe(Core& core) const;
};

struct PixelProbe {
    int x = 0, y = 0;
    uint32_t rgb = 0;
};

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;

    bool empty() const { return w <= 0 || h <= 0; }
};

// How to bring up the game's own map screen in the shadow copy and know that
// it is really showing.
struct MapSpec {
    int release = 2;        // frames with nothing held first: a button the player
                            // holds in the snapshot would not read as a fresh press
    std::vector<Step> open; // buttons that open it, from gameplay
    int timeout = 180;      // frames to wait for it after `open`
    int stable = 3;         // frames in a row that barely change
    int max_diff = 160;     // pixels allowed to change between them (a blinking marker)
    Rect crop;              // part of the screen kept (empty: all)
    Condition ready;        // memory says the map is up
    Condition when;         // [map.<name>]: used instead of [map] while this holds
    std::vector<PixelProbe> pixels;
    int pixels_min = 0; // how many must match (0: all)
    int tolerance = 8;  // per channel
    bool has_background = false;
    uint32_t background = 0; // the map's empty colour
    int min_foreground = 0;  // pixels that must differ from it (not a blank map)
    int anim_frames = 1;     // frames recorded so the player marker still blinks
    int anim_step = 4;       // emulated frames between them
    unsigned layers = 0x1F;  // layers drawn in the capture
};

// A HUD that moves to the second screen (Mario Kart: Super Circuit): while
// `on` matches, its layers are drawn there instead of on the game.
struct HudMove {
    Rect from;        // a box of the HUD (HUD pixels)
    int x = 0, y = 0; // put back onto the game picture with its top left here
};

// A box of the HUD laid out on the second screen: drawn at the largest whole
// scale that fits `to` (in a 640x480 panel's coordinates, scaled to the real
// panel), centred in it. With `trim`, the box is first cut down to the part
// the HUD has drawn in since it came on (a course map's shape differs per course).
struct HudPanel {
    Rect from, to;
    bool trim = false;
};

// [screens]: one picture holding what both panels show (a Game & Watch's scan of the whole machine). Each panel shows
// its rectangle of the picture, which may reach past its edges (black there); a finger on the second screen is a
// finger on that part of the picture.
struct ScreensSpec {
    Rect top, bottom;
    // A panel's rectangle may name columns of the picture it keeps (the rest black): `top = x y w h from to`, half
    // of a machine that opens like a book, without the other half's edge beside it.
    int top_from = 0, top_to = 1 << 30, bottom_from = 0, bottom_to = 1 << 30;

    // `touch = x y w h BUTTONS`: a part of the picture (a machine's own button, on its scan) a finger presses.
    struct Zone {
        Rect box;
        uint32_t buttons = 0;
    };

    std::vector<Zone> touch;
    // `same = A B`: on a machine with one action button, either of the pad's is it.
    uint32_t same = 0;
    // `pointer = yes`: a finger is the game's mouse, on either panel (`touch` zones are for machines' buttons).
    bool pointer = false;
    // `pad = plain`: the pad reaches the game as it is (an arcade board's coin and start), not as a machine's buttons
    // (`pad = machine`, the default: Start and Select are a Game & Watch's L and R).
    bool plain_pad = false;
    // `match = w h`: the rectangles hold while the picture is this size; otherwise (ScummVM's own menu) both panels
    // show it whole. `stretch = 2`: the second screen's picture this many times taller than wide scale, within the
    // panel: a verb band is 56 rows of big targets.
    int match_w = 0, match_h = 0, stretch = 1;
    // `tall = yes`: both panels are one screen twice as tall (a vertical arcade game): the picture's upper half on the
    // upper panel, standing on its lower edge, its lower half hanging from the lower panel's top, at one scale, so the
    // halves meet at the hinge. The rectangles follow the picture's size (no top or bottom), and hold while it is
    // taller than wide: a board's sideways test screen is shown whole above.
    bool tall = false;

    Rect top_rect(int w, int h) const { return tall ? tall_rect(w, h, true) : top; }

    Rect bottom_rect(int w, int h) const { return tall ? tall_rect(w, h, false) : bottom; }

    static Rect tall_rect(int w, int h, bool upper) {
        // Each half in a 4:3 box, the panels' own shape: as wide as the picture, or wider (black at the sides) for a
        // half too tall for a panel's width, so both panels show their half at the same scale.
        const int top_h = h / 2, rest = h - top_h;
        const int rh = std::max((w * 3 + 3) / 4, rest), rw = std::max(w, (rh * 4 + 1) / 3), x = -(rw - w) / 2;
        return upper ? Rect{x, top_h - rh, rw, rh} : Rect{x, top_h, rw, rh};
    }
};

struct HudSpec {
    Condition on;                            // the HUD moves (racing)
    Condition keep;                          // the last HUD stays up (paused)
    unsigned bg_mask = 1;                    // BG layers that are HUD (bit 0 = BG0)
    int sprite_priority = -1;                // sprites of this priority are HUD (-1: none)
    std::vector<Core::ObjRule> sprite_tiles; // and sprites by tile range (and priority)
    int bg_priority_below = 0;               // >0: the HUD is the BG layers of lower priority (any BG; bg ignored)
    uint32_t map_cnt = 0;                    // >0: on only while some BGxCNT equals this (the map's layer)
    unsigned window_effects_off = 0;         // no shade inside WIN0 (1) / WIN1 (2) on the game screen
    bool backdrop_game = true;               // behind the HUD: the game, dimmed; else a colour
    bool backdrop_theme = false;             // or the second screen's own ground (the launcher's theme and grid)
    uint32_t backdrop = 0x0C111A;
    int backdrop_rows = 0;        // only the game's top rows behind the HUD (the sky), 0: all
    unsigned backdrop_layers = 0; // drawn by the shadow copy with only these layers (bit 4:
                                  // sprites), so no kart or Lakitu shows twice; 0: the live picture
    std::vector<HudPanel> panels; // the second screen's layout while moves_when holds
    Condition moves_when;         // the boxes below go back to the game only then
    std::vector<HudMove> to_game; // parts the player must see where they look (item box, place)
    // Game Boy: the HUD is a band of whole rows (the window layer at the
    // bottom, a status bar at the top). While `on` holds the band leaves the
    // game picture and is shown large under the second screen's own picture.
    Rect strip;
    // The band is a second picture of its own (Super Mario Kart's course map
    // under the race): it fills the second screen instead of a card under it.
    bool strip_fill = false;
    // Rows the game screen keeps while the band is off, from the far edge (0:
    // all the rest). Super Mario Kart's race is rows 0-99, then a black gap.
    int game_rows = 0;
    // Mode 7 rows drawn under the game's own race view, continuing its
    // perspective from the course in video memory (Super Mario Kart's road
    // the game never draws): the game screen then shows this much more.
    int extend = 0;
    // The lower picture's sprite table as the game builds it in RAM (544 bytes
    // in OAM's layout; Super Mario Kart's map, which it puts in OAM between the
    // two pictures): what stands in the extension is drawn from it. 0: none.
    uint32_t extend_sprites = 0;
    // Where the game keeps the exact places of what the map shows coarsely (the
    // racers): the X and Y words' addresses, the step from one to the next, how
    // many (16.8 fixed point, the fraction byte first). A map sprite that shows
    // one (the first of its tiles is that place's in `extend_tiles`) stands
    // there instead; the first place is the player's, which the race view draws.
    uint32_t places_x = 0, places_y = 0, places_step = 0;
    int places = 0;
    std::vector<int> place_tiles;
};

// [party]: the team on the second screen (companion/party.hpp).
struct PartySpec {
    std::string format;              // "pokemon1", "pokemon2", "pokemon3", "goldensun"
    uint32_t count = 0, slots = 0;   // the member count (a byte) and the first member
    uint32_t icons = 0;              // ROM: one pointer per species to its icon
    uint32_t icon_palette_index = 0; // ROM: one byte per species, which palette
    uint32_t icon_palettes = 0;      // ROM: the palette table ({pointer, tag} pairs)
    uint32_t names = 0;              // pokemon1/2: the nicknames, 11 bytes each
    uint32_t dex_order = 0;          // pokemon1: internal species number -> Pokédex number
    uint32_t icon_kinds = 0;         // pokemon1/2: which icon each species uses
    Condition on;                    // shown only while this holds (empty: whenever there is a team)
};

// [view]: a second screen the player draws itself (companion/view.hpp). The
// format reads its own keys (addresses mostly) from `values`.
struct ViewSpec {
    std::string name; // [view.<name>]; empty for [view]
    std::string format;
    std::map<std::string, std::string> values;
    Condition on; // shown only while this holds (empty: always)
};

struct Profile {
    std::string file;
    std::string system = "gba";
    std::string title;
    std::vector<std::string> codes;
    // A light-gun game (Duck Hunt): the second port is a gun aimed by touching the
    // game, so the game starts on the touch screen (the screens swapped).
    bool lightgun = false;
    // [game] mouse = yes: the first port is a mouse moved by touch; cursor_x/cursor_y (expressions, expr.hpp)
    // say where the game draws its cursor, so the mouse takes it to the finger.
    bool mouse = false;
    std::string cursor_x, cursor_y;
    Condition live;        // the player is in gameplay (captures make sense)
    Condition menu;        // back on the title or file screens: forget the map
    std::vector<Ref> room; // values that change on entering a new room
    int interval = 90;     // frames between captures while nothing happens
    bool dim_when_unavailable = false;
    std::string note; // under the title until the second screen has something (else a note per kind)
    bool has_map = false;
    MapSpec map;
    // [map.<name>] sections: other screens captured in place of [map] while
    // their `when` holds (Link's Awakening: the island map outdoors, the
    // dungeon's floor map from the inventory inside one). The first that holds wins.
    std::vector<MapSpec> alt_maps;
    const MapSpec& map_for(Core& live) const;
    bool has_hud = false;
    bool has_screens = false;
    ScreensSpec screens;
    HudSpec hud;
    bool has_party = false;
    PartySpec party;
    bool has_view = false;
    ViewSpec view;               // the first of views
    std::vector<ViewSpec> views; // [view] and [view.<name>] in file order: the first shown wins
};

// Parses one profile. On failure returns false with "file:line: why".
bool parse_profile(const std::string& text, const std::string& file, Profile& out, std::string& error);
// The tall screen for a game no profile names (a vertical arcade game): [screens] tall = yes, the board's own pad.
Profile tall_profile(const std::string& system, const std::string& title);
bool parse_buttons(const std::string& text, uint32_t& out);
bool parse_condition(const std::string& text, Condition& out, std::string& error);
// An address in hex, or banked as BANK:ADDRESS (core.hpp's banked()).
bool parse_address(const std::string& text, uint32_t& out);

class ProfileLibrary {
public:
    // Later directories override earlier ones for the same game code, so a
    // user's own profile wins over the shipped one.
    void load_directory(const std::string& directory, std::vector<std::string>& errors);
    const Profile* find(const std::string& system, const std::string& code) const;

    size_t size() const { return profiles_.size(); }

    // Every profile, keyed "system/code" (a profile with several codes appears once per code).
    const std::map<std::string, Profile>& all() const { return profiles_; }

private:
    std::map<std::string, Profile> profiles_; // "system/code"
};

} // namespace play
