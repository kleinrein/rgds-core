// SPDX-License-Identifier: GPL-3.0-or-later
#include "ds/pokemon_screen.hpp"

#include <algorithm>

namespace play::ds {

namespace {

constexpr int W = 640, H = 480, m = kit::margin, gap = kit::gap;
constexpr int top = 12 + kit::touch + gap; // under the header
constexpr int dex_columns = 3, dex_rows = 6;

struct TypeLook {
    const char* name;
    Rgb colour;
};

constexpr TypeLook type_looks[] = {
    {"Normal", {146, 146, 122}},  {"Fighting", {190, 52, 44}}, {"Flying", {136, 122, 216}}, {"Poison", {152, 64, 152}},
    {"Ground", {196, 160, 76}},   {"Rock", {166, 142, 54}},    {"Bug", {142, 160, 32}},     {"Ghost", {104, 84, 144}},
    {"Steel", {140, 140, 170}},   {"Fire", {226, 108, 40}},    {"Water", {82, 124, 224}},   {"Grass", {88, 164, 64}},
    {"Electric", {214, 170, 32}}, {"Psychic", {226, 72, 118}}, {"Ice", {104, 176, 178}},    {"Dragon", {98, 52, 226}},
    {"Dark", {96, 78, 64}},
};

uint64_t mix(uint64_t key, uint64_t v) {
    return (key ^ v) * 1099511628211ull;
}

uint64_t key_of(const std::vector<Pokemon>& team, uint64_t key) {
    for (const Pokemon& p : team) {
        for (uint64_t v : {uint64_t(p.pid), uint64_t(p.species), uint64_t(p.form), uint64_t(p.level), uint64_t(p.hp),
                           uint64_t(p.max_hp), uint64_t(p.status), uint64_t(p.item), uint64_t(p.ability),
                           uint64_t(p.egg), uint64_t(p.first_type + 1), uint64_t(p.second_type + 1)}) {
            key = mix(key, v);
        }
        for (size_t i = 0; i < 4; ++i) {
            key = mix(mix(key, uint64_t(p.moves[i])), uint64_t(p.pp[i]));
        }
    }
    return mix(key, team.size() + 77);
}

const char* times(int effect) {
    switch (effect) {
    case 0:
        return "×0";
    case 1:
        return "×¼";
    case 2:
        return "×½";
    case 8:
        return "×2";
    case 16:
        return "×4";
    default:
        return "×1";
    }
}

Rgb hp_colour(int hp, int most) {
    return hp * 2 > most ? Rgb{56, 176, 96} : hp * 5 > most ? Rgb{222, 170, 30} : Rgb{214, 64, 56};
}

const char* status_tag(const Pokemon& p) {
    const uint32_t s = p.status;
    return p.hp == 0  ? "FNT"
           : s & 7    ? "SLP"
           : s & 0x88 ? "PSN"
           : s & 0x10 ? "BRN"
           : s & 0x20 ? "FRZ"
           : s & 0x40 ? "PAR"
                      : "";
}

} // namespace

std::string PokemonScreen::type_name(const Look& look, Type type) const {
    if (type >= NoType) {
        return "—";
    }
    const std::string own = book_.type_name(type);
    return own.empty() ? look.tr(type_looks[type].name) : own;
}

std::string PokemonScreen::shown_name(const Pokemon& p) const {
    return p.name.empty() ? book_.species_name(p.species) : p.name;
}

bool PokemonScreen::update(const Bytes& ram) {
    Scene next = reader_.read(ram.data(), uint32_t(ram.size()));
    if (!next.found && scene_.found && next.team.empty()) {
        // Caught while the game moved it: keep what was there until it is seen again.
        return false;
    }
    if (ram_for_icons_.empty()) {
        ram_for_icons_ = ram; // for the list of the icons' palettes, looked up once
    }
    uint64_t key = key_of(next.foes, key_of(next.team, 1469598103934665603ull)) ^ uint64_t(next.battle);
    for (int i : next.out) {
        key = mix(key, uint64_t(i));
    }
    for (int i : next.foes_out) {
        key = mix(key, uint64_t(i) + 100);
    }
    if (key == scene_key_) {
        return false;
    }
    scene_key_ = key;
    scene_ = std::move(next);
    if (scene_.battle != was_battle_) {
        // A battle brings its page up, and its end the team, unless the Pokédex is being read.
        was_battle_ = scene_.battle;
        if (page_ != Page::Dex || !species_) {
            page_ = scene_.battle ? Page::Battle : page_ == Page::Battle ? Page::Team : page_;
        }
        foe_ = 0;
    }
    if (foe_ >= int(scene_.foes_out.size())) {
        foe_ = 0;
    }
    if (member_ >= int(scene_.team.size())) {
        member_ = -1;
    }
    ++version_;
    return true;
}

void PokemonScreen::spot(const Box& box, int what, int which) {
    touch_target(box);
    spots_.push_back({box, what, which});
}

const PokemonScreen::Spot* PokemonScreen::spot_at(int x, int y) const {
    for (const Spot& s : spots_) {
        if (s.box.contains(x, y)) {
            return &s;
        }
    }
    return nullptr;
}

int PokemonScreen::dex_pages() const {
    return std::max(1, (book_.species_count() + dex_columns * dex_rows - 1) / (dex_columns * dex_rows));
}

void PokemonScreen::rail(int x) {
    const int page = std::clamp((x - m) * dex_pages() / (W - m * 2), 0, dex_pages() - 1);
    if (page != dex_page_) {
        dex_page_ = page;
        ++version_;
    }
}

PokemonScreen::Ask PokemonScreen::touch(int kind, int x, int y) {
    if (kind == 0) {
        const Spot* s = spot_at(x, y);
        down_ = s ? *s : Spot{};
        pressed_ = true;
        down_x_ = x;
        ++version_;
    }
    if (!pressed_) {
        return Ask::None; // its finger came down before this screen
    }
    if (down_.what == RailSpot && kind < 2) {
        rail(x);
        return Ask::None;
    }
    if (kind < 2) {
        return Ask::None;
    }
    pressed_ = false;
    ++version_;
    const Spot was = down_;
    down_ = {};
    if (kind == 3) {
        return Ask::None;
    }
    // A swipe turns the Pokédex's pages.
    if (page_ == Page::Dex && !species_ && was.what != RailSpot && std::abs(x - down_x_) > 60) {
        dex_page_ = std::clamp(dex_page_ + (x < down_x_ ? 1 : -1), 0, dex_pages() - 1);
        return Ask::None;
    }
    if (!was.what || !was.box.contains(x, y)) {
        return Ask::None;
    }
    switch (was.what) {
    case TabSpot:
        if (page_ == Page(was.which)) {
            member_ = -1; // the tab you are on goes back to its first page
            species_ = 0;
        }
        page_ = Page(was.which);
        break;
    case AskSpot:
        return Ask(was.which);
    case FoeSpot:
        foe_ = was.which;
        break;
    case MemberSpot:
        member_ = was.which;
        break;
    case SpeciesSpot:
        species_ = was.which;
        break;
    case BackSpot:
        (page_ == Page::Dex ? species_ : member_) = page_ == Page::Dex ? 0 : -1;
        break;
    default:
        break;
    }
    return Ask::None;
}

void PokemonScreen::draw(Canvas& out, const Look& look, const Font& font, uint64_t frame) {
    spots_.clear();
    backdrop(out, look);
    header(out, look, font);
    if (page_ == Page::Dex) {
        species_ ? entry(out, look, font, frame) : dex(out, look, font);
    } else if (!scene_.found) {
        message(out, look, font, look.tr("Your team shows up here once the game has loaded it."));
    } else if (page_ == Page::Battle) {
        if (scene_.battle) {
            battle(out, look, font, frame);
        } else {
            message(out, look, font, look.tr("The other side shows up here when a battle starts."));
        }
    } else {
        member_ >= 0 ? member(out, look, font, frame) : team(out, look, font, frame);
    }
}

void PokemonScreen::header(Canvas& out, const Look& look, const Font& font) {
    const int y = 12, h = kit::touch, cy = y + h / 2;
    // The buttons, from the right: close, which layout is above, the corner button.
    int right = W - m;
    const auto button = [&](Ask ask, bool lit) {
        const Box b{right - h, y, h, h};
        right = b.x - gap;
        spot({b.x - 4, 0, b.w + 8, y + h + 6}, AskSpot, int(ask));
        const bool held = pressed_ && down_.what == AskSpot && down_.which == int(ask);
        raised(out, look, b.x, b.y, b.w, b.h, kit::radius, lit ? look.accent : look.panel, held ? 1 : 0);
        return std::pair<Box, Rgb>{b, lit ? look.on_accent : look.ink};
    };
    const auto [close, cross] = button(Ask::Close, false);
    icon(out, look, Icon::Close, close.x + h / 2, cy, 24, cross);
    // Two small screens, or one large: what the upper panel shows.
    const auto [layout, lines] = button(Ask::Layout, false);
    if (both_) {
        out.rounded_rect(layout.x + 15, cy - 15, 18, 14, 3, lines);
        out.rounded_rect(layout.x + 15, cy + 1, 18, 14, 3, lines);
    } else {
        out.rounded_rect(layout.x + 11, cy - 10, 26, 20, 4, lines);
    }
    // A panel with a dot in its corner.
    const auto [corner, ink] = button(Ask::Corner, corner_);
    const Rgb under = corner_ ? look.accent : look.panel;
    out.rounded_rect(corner.x + 10, cy - 11, 28, 22, 4, ink);
    out.rounded_rect(corner.x + 13, cy - 8, 22, 16, 2, under);
    disc(out, corner.x + 31, cy - 5, 5, ink);

    const struct {
        Page page;
        const char* word;
    } tabs[] = {{Page::Battle, "Battle"}, {Page::Team, "Team"}, {Page::Dex, "Pokédex"}};

    int widths[3], sum = 0;
    int size = kit::body;
    const int room = right - m;
    for (int tries = 0; tries < 2; ++tries, size = kit::small) {
        sum = 0;
        for (int i = 0; i < 3; ++i) {
            widths[i] = std::max(72, font.measure(look.tr(tabs[i].word), size) + 28);
            sum += widths[i];
        }
        if (sum + 16 <= room || tries) {
            break;
        }
    }
    int x = m;
    for (int i = 0; i < 3; ++i) {
        const int w = sum + 16 > room ? (room - 16) / 3 : widths[i];
        const bool on = tabs[i].page == page_, held = pressed_ && down_.what == TabSpot && down_.which == i;
        spot({x - 2, 0, w + 4, y + h + 6}, TabSpot, i);
        raised(out, look, x, y, w, h, kit::radius, on ? look.accent : look.panel, held ? 1 : 0);
        const std::string word = font.fit(look.tr(tabs[i].word), size, w - 16);
        font.draw(out, x + (w - font.measure(word, size)) / 2, font.centred(size, cy), word, size,
                  on ? look.on_accent : look.ink);
        x += w + 8;
    }
}

void PokemonScreen::message(Canvas& out, const Look& look, const Font& font, const std::string& text) {
    // Broken over lines at words, centred.
    std::vector<std::string> lines{""};
    for (size_t at = 0; at < text.size();) {
        const size_t space = std::min(text.find(' ', at), text.size());
        const std::string word = text.substr(at, space - at),
                          longer = lines.back().empty() ? word : lines.back() + " " + word;
        if (!lines.back().empty() && font.measure(longer, kit::title) > W - 120) {
            lines.push_back(word);
        } else {
            lines.back() = longer;
        }
        at = space + 1;
    }
    icon_badge(out, look, (W - 64) / 2, 180, Icon::Info, false, 64);
    int y = 290;
    for (const std::string& line : lines) {
        const std::string fits = font.fit(line, kit::title, W - m * 2);
        font.draw(out, (W - font.measure(fits, kit::title)) / 2, y, fits, kit::title, look.muted);
        y += 34;
    }
}

void PokemonScreen::picture(Canvas& out, const Look& look, int x, int y, int species, uint64_t frame, bool grey) {
    out.rounded_rect(x, y, 72, 72, 12, look.slot);
    const PokemonBook::Icon& ic = book_.icon(species, ram_for_icons_);
    const auto& px = ic[grey ? 0 : (frame / 16) & 1];
    if (!px.empty()) {
        out.blit_keyed(px.data(), 32, 32, x + 4, y + 4, 2, 0);
        if (grey) {
            out.fill_rect(x + 4, y + 4, 64, 64, look.slot, 150);
        }
    }
}

int PokemonScreen::type_chip(Canvas& out, const Look& look, const Font& font, int x, int y, Type type,
                             const char* times) {
    const Rgb fill = type < NoType ? type_looks[type].colour : look.slot;
    const std::string text = type_name(look, type) + (times ? std::string(" ") + times : "");
    const int w = font.measure(text, kit::small) + 20;
    out.rounded_rect(x, y, w, 26, 8, fill);
    font.draw(out, x + 10, font.centred(kit::small, y + 13), text, kit::small, Look::ink_on(fill));
    return w;
}

// The defending side: what hits it hard, what it shrugs off. Returns the height used.
int PokemonScreen::against(Canvas& out, const Look& look, const Font& font, const Box& b, const Species& s,
                           int ability) {
    std::vector<std::pair<Type, int>> weak, firm, none;
    for (int t = Normal; t < NoType; ++t) {
        const int e = effect(Type(t), s, ability);
        (e > 4 ? weak : e == 0 ? none : firm).emplace_back(Type(t), e);
    }
    firm.erase(std::remove_if(firm.begin(), firm.end(), [](const auto& f) { return f.second == 4; }), firm.end());
    std::stable_sort(weak.begin(), weak.end(), [](const auto& a, const auto& c) { return a.second > c.second; });
    std::stable_sort(firm.begin(), firm.end(), [](const auto& a, const auto& c) { return a.second < c.second; });

    const struct {
        const char* word;
        const std::vector<std::pair<Type, int>>& list;
    } rows[] = {{"Weak to", weak}, {"Not hurt by", none}, {"Resists", firm}};

    int label = 0;
    for (const auto& r : rows) {
        label = std::max(label, font.measure(look.tr(r.word), kit::small));
    }
    label = std::min(label, 150) + 14;
    int y = b.y;
    for (const auto& r : rows) {
        if (r.list.empty()) {
            continue;
        }
        font.draw(out, b.x, font.centred(kit::small, y + 13), font.fit(look.tr(r.word), kit::small, label - 8),
                  kit::small, look.muted);
        int x = b.x + label;
        for (const auto& [type, e] : r.list) {
            // Only the odd ones carry a number: four times, a quarter.
            const char* n = e == 16 || e == 1 ? times(e) : nullptr;
            const int w = font.measure(type_name(look, type) + (n ? std::string(" ") + n : ""), kit::small) + 20;
            if (x + w > b.x + b.w && x > b.x + label) {
                x = b.x + label;
                y += 30;
            }
            if (y + 26 > b.y + b.h) {
                return y - b.y;
            }
            x += type_chip(out, look, font, x, y, type, n) + 6;
        }
        y += 34;
    }
    return y - b.y;
}

// Four moves in two columns; against `on`, each says how hard it hits.
void PokemonScreen::moves(Canvas& out, const Look& look, const Font& font, const Box& b, const Pokemon& p,
                          const Species* on, int ability) {
    const int w = (b.w - gap) / 2, h = (b.h - gap) / 2;
    for (int i = 0; i < 4; ++i) {
        const Box c{b.x + (i & 1) * (w + gap), b.y + (i >> 1) * (h + gap), w, h};
        const int id = p.moves[size_t(i)];
        if (!id) {
            sunken(out, look, c, kit::radius);
            continue;
        }
        const Move move = book_.move(id);
        const bool hits = move.kind != MoveKind::Status;
        const int e = hits && on ? effect(move.type, *on, ability) : 4;
        card(out, look, c, hits && on && e > 4);
        const int right = c.x + c.w - 14, line = c.y + h / 2;
        int room = c.w - 28;
        if (hits && on) {
            const Rgb ink = e > 4 ? Rgb{56, 176, 96} : e < 4 ? Rgb{214, 64, 56} : look.muted;
            const std::string n = times(e);
            const int nw = font.measure(n, kit::large);
            font.draw(out, right - nw, font.centred(kit::large, line), n, kit::large, ink);
            room -= nw + 10;
        }
        const int size = font.measure(book_.move_name(id), kit::body) <= room ? kit::body : kit::small;
        font.draw(out, c.x + 14, c.y + h / 2 - 7, font.fit(book_.move_name(id), size, room), size,
                  p.pp[size_t(i)] ? look.ink : look.muted);
        const int y = c.y + h / 2 + 1;
        const int used = type_chip(out, look, font, c.x + 14, y, move.type) + 8;
        std::string facts = "PP " + std::to_string(p.pp[size_t(i)]);
        if (hits && move.power > 1 && !on) {
            facts = look.tr("Power (move)") + " " + std::to_string(move.power) + "  " + facts;
        }
        if (font.measure(facts, kit::small) <= room - used) {
            font.draw(out, c.x + 14 + used, font.centred(kit::small, y + 13), facts, kit::small, look.muted);
        }
    }
}

void PokemonScreen::battle(Canvas& out, const Look& look, const Font& font, uint64_t frame) {
    const int two = int(scene_.foes_out.size()) > 1;
    const Pokemon& foe = scene_.foes[size_t(scene_.foes_out[size_t(foe_)])];
    const Species species = book_.species(foe);

    // The foe: picture, name, level, health as the game shows it (a bar, no numbers), types.
    const Box b{m, top, W - m * 2, 236};
    card(out, look, b);
    picture(out, look, b.x + 12, b.y + 12, foe.species, frame, foe.hp == 0);
    const int tx = b.x + 12 + 72 + 14;
    int right = b.x + b.w - 14;
    if (two) {
        // The other one that is out: a tap looks at it instead.
        const int other = foe_ ^ 1;
        const Pokemon& o = scene_.foes[size_t(scene_.foes_out[size_t(other)])];
        const Box t{right - 72, b.y + 12, 72, 72};
        spot(t, FoeSpot, other);
        picture(out, look, t.x, t.y, o.species, 0, o.hp == 0);
        right = t.x - 14;
    }
    const std::string level = look.tr("Lv") + " " + std::to_string(foe.level);
    const int lw = font.measure(level, kit::body);
    font.draw(out, right - lw, b.y + 34, level, kit::body, look.muted);
    font.draw(out, tx, b.y + 34, font.fit(book_.species_name(foe.species), kit::title, right - tx - lw - 10),
              kit::title, look.ink);
    meter(out, look, {tx, b.y + 44, right - tx, 12}, foe.max_hp ? double(foe.hp) / foe.max_hp : 0,
          hp_colour(foe.hp, foe.max_hp));
    int x = tx;
    x += type_chip(out, look, font, x, b.y + 62, species.first) + 6;
    if (species.second != species.first && species.second < NoType) {
        x += type_chip(out, look, font, x, b.y + 62, species.second) + 6;
    }
    if (const std::string& ability = book_.ability_name(foe.ability); !ability.empty() && x + 40 < right) {
        font.draw(out, x + 6, font.centred(kit::small, b.y + 75), font.fit(ability, kit::small, right - x - 6),
                  kit::small, look.muted);
    }
    against(out, look, font, {b.x + 14, b.y + 100, b.w - 28, b.h - 106}, species, foe.ability);

    // Your moves on it.
    const Pokemon& mine = scene_.team[size_t(scene_.out[size_t(std::min(foe_, int(scene_.out.size()) - 1))])];
    moves(out, look, font, {m, b.y + b.h + gap, W - m * 2, H - m - (b.y + b.h + gap)}, mine, &species, foe.ability);
}

void PokemonScreen::team(Canvas& out, const Look& look, const Font& font, uint64_t frame) {
    const int cw = (W - m * 2 - gap) / 2, ch = (H - m - top - gap * 2) / 3;
    for (int i = 0; i < 6; ++i) {
        const Box b{m + (i & 1) * (cw + gap), top + (i >> 1) * (ch + gap), cw, ch};
        if (i >= int(scene_.team.size())) {
            sunken(out, look, b, kit::radius);
            continue;
        }
        const Pokemon& p = scene_.team[size_t(i)];
        const bool held = pressed_ && down_.what == MemberSpot && down_.which == i;
        spot(b, MemberSpot, i);
        card(out, look, b, held);
        picture(out, look, b.x + 12, b.y + (ch - 72) / 2, p.species, frame, !p.egg && p.hp == 0);
        const int tx = b.x + 12 + 72 + 12, right = b.x + b.w - 14;
        const std::string name = p.egg ? look.tr("Egg") : shown_name(p);
        const int size = font.measure(name, kit::body) <= right - tx ? kit::body : kit::small;
        font.draw(out, tx, b.y + 34, font.fit(name, size, right - tx), size, look.ink);
        if (p.egg) {
            continue;
        }
        const int line = b.y + 58;
        font.draw(out, tx, line, look.tr("Lv") + " " + std::to_string(p.level), kit::small, look.muted);
        const std::string tag = status_tag(p), hp = std::to_string(p.hp) + "/" + std::to_string(p.max_hp);
        font.draw(out, right - font.measure(hp, kit::small), line, hp, kit::small, look.ink);
        if (!tag.empty()) {
            chip(out, look, font, tx + 56, line - 6, tag, true);
        }
        meter(out, look, {tx, b.y + 72, right - tx, 12}, p.max_hp ? double(p.hp) / p.max_hp : 0,
              hp_colour(p.hp, p.max_hp));
        const Species s = book_.species(p);
        // Its types as two dots of colour; the words are one tap away.
        disc(out, tx + 6, b.y + 98, 6, type_looks[std::min<int>(s.first, Dark)].colour);
        if (s.second != s.first && s.second < NoType) {
            disc(out, tx + 24, b.y + 98, 6, type_looks[s.second].colour);
        }
    }
}

void PokemonScreen::member(Canvas& out, const Look& look, const Font& font, uint64_t frame) {
    const Pokemon& p = scene_.team[size_t(member_)];
    const Species s = book_.species(p);
    const Box b{m, top, W - m * 2, 236};
    spot(b, BackSpot, 0);
    card(out, look, b);
    picture(out, look, b.x + 12, b.y + 12, p.species, frame, !p.egg && p.hp == 0);
    const int tx = b.x + 98, right = b.x + b.w - 14;
    if (p.egg) {
        font.draw(out, tx, b.y + 34, look.tr("Egg"), kit::title, look.ink);
        return;
    }
    const std::string level = look.tr("Lv") + " " + std::to_string(p.level);
    const int lw = font.measure(level, kit::body);
    font.draw(out, right - lw, b.y + 34, level, kit::body, look.muted);
    std::string name = shown_name(p);
    if (p.nicknamed && !book_.species_name(p.species).empty()) {
        name += " (" + book_.species_name(p.species) + ")";
    }
    const int size = font.measure(name, kit::title) <= right - tx - lw - 10 ? kit::title : kit::body;
    font.draw(out, tx, b.y + 34, font.fit(name, size, right - tx - lw - 10), size, look.ink);
    const std::string hp = std::to_string(p.hp) + "/" + std::to_string(p.max_hp);
    const int hw = font.measure(hp, kit::small);
    meter(out, look, {tx, b.y + 46, right - tx - hw - 10, 12}, p.max_hp ? double(p.hp) / p.max_hp : 0,
          hp_colour(p.hp, p.max_hp));
    font.draw(out, right - hw, font.centred(kit::small, b.y + 52), hp, kit::small, look.ink);
    int x = tx + type_chip(out, look, font, tx, b.y + 66, s.first) + 6;
    if (s.second != s.first && s.second < NoType) {
        x += type_chip(out, look, font, x, b.y + 66, s.second) + 6;
    }
    std::string facts = book_.ability_name(p.ability);
    if (p.item && !book_.item_name(p.item).empty()) {
        facts += (facts.empty() ? "" : " · ") + book_.item_name(p.item);
    }
    font.draw(out, x + 6, font.centred(kit::small, b.y + 79), font.fit(facts, kit::small, right - x - 6), kit::small,
              look.muted);
    against(out, look, font, {b.x + 14, b.y + 102, b.w - 28, b.h - 108}, s, p.ability);
    moves(out, look, font, {m, b.y + b.h + gap, W - m * 2, H - m - (b.y + b.h + gap)}, p, nullptr, 0);
}

void PokemonScreen::dex(Canvas& out, const Look& look, const Font& font) {
    const int rail_h = kit::touch, bottom = H - 12 - rail_h;
    const int cw = (W - m * 2 - 8 * (dex_columns - 1)) / dex_columns,
              ch = (bottom - 8 - top - 8 * (dex_rows - 1)) / dex_rows;
    const int first = dex_page_ * dex_columns * dex_rows + 1;
    for (int i = 0; i < dex_columns * dex_rows; ++i) {
        const int species = first + i;
        if (species > book_.species_count()) {
            break;
        }
        // Down each column, as a list reads.
        const Box b{m + i / dex_rows * (cw + 8), top + i % dex_rows * (ch + 8), cw, ch};
        const bool held = pressed_ && down_.what == SpeciesSpot && down_.which == species;
        spot(b, SpeciesSpot, species);
        card(out, look, b, held, 10);
        const Species s = book_.species(species);
        disc(out, b.x + 16, b.y + ch / 2, 6, type_looks[std::min<int>(s.first, Dark)].colour);
        const std::string& name = book_.species_name(species);
        const std::string number = std::to_string(species);
        const int nw = font.measure(number, kit::small);
        font.draw(out, b.x + b.w - 10 - nw, font.centred(kit::small, b.y + ch / 2), number, kit::small, look.muted);
        const int room = b.w - 30 - 16 - nw;
        font.draw(out, b.x + 30, font.centred(kit::small, b.y + ch / 2), font.fit(name, kit::small, room), kit::small,
                  look.ink);
    }
    // Where this page is in the book: drag along it.
    const Box r{m, bottom + 14, W - m * 2, 20};
    spot({m, bottom, W - m * 2, rail_h}, RailSpot, 0);
    sunken(out, look, r, 10);
    const int knob = std::max(48, r.w / dex_pages()),
              at = dex_pages() > 1 ? (r.w - knob) * dex_page_ / (dex_pages() - 1) : 0;
    raised(out, look, r.x + at, r.y - 2, knob, 24, 12, look.accent);
}

void PokemonScreen::entry(Canvas& out, const Look& look, const Font& font, uint64_t frame) {
    const Species s = book_.species(species_);
    const Box b{m, top, W - m * 2, H - m - top};
    spot(b, BackSpot, 0);
    card(out, look, b);
    picture(out, look, b.x + 12, b.y + 12, species_, frame, false);
    const int tx = b.x + 98, right = b.x + b.w - 14;
    const std::string number = std::to_string(species_);
    const int nw = font.measure(number, kit::body);
    font.draw(out, right - nw, b.y + 38, number, kit::body, look.muted);
    font.draw(out, tx, b.y + 38, font.fit(book_.species_name(species_), kit::title, right - tx - nw - 10), kit::title,
              look.ink);
    const int x = tx + type_chip(out, look, font, tx, b.y + 54, s.first) + 6;
    if (s.second != s.first && s.second < NoType) {
        type_chip(out, look, font, x, b.y + 54, s.second);
    }
    const int used = against(out, look, font, {b.x + 14, b.y + 100, b.w - 28, 150}, s, 0);
    // Base stats, two columns of bars.
    static constexpr const char* words[] = {"HP",           "Attack (stat)", "Defence (stat)",
                                            "Speed (stat)", "Sp. Atk",       "Sp. Def"};
    static constexpr int order[] = {0, 1, 2, 4, 5, 3};
    const int from = b.y + 100 + used + 8, cw = (b.w - 28 - 24) / 2;
    const int step = std::min(34, (b.y + b.h - 10 - from) / 3);
    int label = 0;
    for (const char* w : words) {
        label = std::max(label, font.measure(look.tr(w), kit::small));
    }
    label = std::min(label, 96) + 10;
    for (int i = 0; i < 6; ++i) {
        const int v = s.base[size_t(order[i])], cx = b.x + 14 + i / 3 * (cw + 24), cy = from + i % 3 * step + step / 2;
        font.draw(out, cx, font.centred(kit::small, cy), font.fit(look.tr(words[order[i]]), kit::small, label - 6),
                  kit::small, look.muted);
        const std::string n = std::to_string(v);
        font.draw(out, cx + cw - font.measure(n, kit::small), font.centred(kit::small, cy), n, kit::small, look.ink);
        meter(out, look, {cx + label, cy - 6, cw - label - 40, 12}, std::min(1.0, v / 160.0), look.accent);
    }
}

} // namespace play::ds
