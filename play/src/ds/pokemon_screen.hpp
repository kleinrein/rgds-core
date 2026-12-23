// SPDX-License-Identifier: GPL-3.0-or-later
// The companion of the DS Pokémon games (docs/COMPANION.md#ds-games): a battle page (who is out against you, what it is
// weak to, how hard each of your moves hits it), your team, and a Pokédex of the cartridge. Drawn on the lower panel
// while the game has both its screens on the upper one. No threads and no engine in here: it is given a picture of
// main memory now and then, and draws.
#pragma once
#include "ds/pokemon_book.hpp"
#include "ds/pokemon_team.hpp"
#include "ui/kit.hpp"

#include <cstdint>
#include <string>

namespace play::ds {

class PokemonScreen {
public:
    // What a tap on the buttons at the top right asks for.
    enum class Ask {
        None,
        Close,
        Layout, // both DS screens above, or the upper one alone and large
        Corner  // the button in the touch screen's corner, on or off
    };

    explicit PokemonScreen(PokemonBook book) : book_(std::move(book)), reader_(book_.generation()) {}

    // Main memory as it is now; true when the picture changed.
    bool update(const Bytes& ram);
    // A touch (0 down, 1 move, 2 up, 3 lost) in the 640x480 layout.
    Ask touch(int kind, int x, int y);

    void set_buttons(bool both_screens, bool corner) {
        both_ = both_screens;
        corner_ = corner;
        ++version_;
    }

    void draw(Canvas& out, const Look& look, const Font& font, uint64_t frame);

    // Changes when there is something new to draw (the icons step four times a second).
    uint64_t key(uint64_t frame) const { return version_ << 8 | ((frame / 16) & 1); }

    const Scene& scene() const { return scene_; }

private:
    enum class Page {
        Battle,
        Team,
        Dex
    };

    // What a finger came down on.
    struct Spot {
        Box box;
        int what = 0, which = 0;
    };

    enum What {
        TabSpot = 1,
        AskSpot,
        FoeSpot,
        MemberSpot,
        SpeciesSpot,
        BackSpot,
        RailSpot
    };

    void spot(const Box& box, int what, int which);
    const Spot* spot_at(int x, int y) const;
    void rail(int x);
    int dex_pages() const;

    void header(Canvas& out, const Look& look, const Font& font);
    void battle(Canvas& out, const Look& look, const Font& font, uint64_t frame);
    void team(Canvas& out, const Look& look, const Font& font, uint64_t frame);
    void member(Canvas& out, const Look& look, const Font& font, uint64_t frame);
    void dex(Canvas& out, const Look& look, const Font& font);
    void entry(Canvas& out, const Look& look, const Font& font, uint64_t frame);
    void message(Canvas& out, const Look& look, const Font& font, const std::string& text);

    void picture(Canvas& out, const Look& look, int x, int y, int species, uint64_t frame, bool grey);
    int type_chip(Canvas& out, const Look& look, const Font& font, int x, int y, Type type,
                  const char* times = nullptr);
    int against(Canvas& out, const Look& look, const Font& font, const Box& b, const Species& s, int ability);
    void moves(Canvas& out, const Look& look, const Font& font, const Box& b, const Pokemon& p, const Species* on,
               int ability);
    std::string type_name(const Look& look, Type type) const;
    std::string shown_name(const Pokemon& p) const;

    PokemonBook book_;
    SceneReader reader_;
    Scene scene_;
    uint64_t scene_key_ = 0, version_ = 1;
    Bytes ram_for_icons_;
    Page page_ = Page::Team;
    bool both_ = true, corner_ = true, was_battle_ = false;
    int foe_ = 0;     // which of the foes that are out is looked at
    int member_ = -1; // whose details are open on the team page
    int species_ = 0; // and on the Pokédex page
    int dex_page_ = 0;
    std::vector<Spot> spots_;
    Spot down_;
    bool pressed_ = false;
    int down_x_ = 0;
};

} // namespace play::ds
