// SPDX-License-Identifier: GPL-3.0-or-later
#include "ds/pokemon_book.hpp"

#include <algorithm>
#include <cstring>

namespace play::ds {

namespace {

struct Files {
    const char* code; // the game code's first three letters
    int generation;
    const char *personal, *moves, *icons, *text;
    int species, move_names, abilities, items; // members of `text`
};

// clang-format off
constexpr Files games[] = {
    {"ADA", 4, "poketool/personal/personal.narc", "poketool/waza/waza_tbl.narc", "poketool/icongra/poke_icon.narc", "msgdata/msg.narc", 362, 588, 552, 344},
    {"APA", 4, "poketool/personal_pearl/personal.narc", "poketool/waza/waza_tbl.narc", "poketool/icongra/poke_icon.narc", "msgdata/msg.narc", 362, 588, 552, 344},
    {"CPU", 4, "poketool/personal/pl_personal.narc", "poketool/waza/pl_waza_tbl.narc", "poketool/icongra/pl_poke_icon.narc", "msgdata/pl_msg.narc", 412, 647, 610, 392},
    {"IPK", 4, "a/0/0/2", "a/0/1/1", "a/0/2/0", "a/0/2/7", 237, 750, 720, 222},
    {"IPG", 4, "a/0/0/2", "a/0/1/1", "a/0/2/0", "a/0/2/7", 237, 750, 720, 222},
    {"IRB", 5, "a/0/1/6", "a/0/2/1", "a/0/0/7", "a/0/0/2", 70, 203, 182, 54},
    {"IRA", 5, "a/0/1/6", "a/0/2/1", "a/0/0/7", "a/0/0/2", 70, 203, 182, 54},
    {"IRE", 5, "a/0/1/6", "a/0/2/1", "a/0/0/7", "a/0/0/2", 90, 403, 374, 64},
    {"IRD", 5, "a/0/1/6", "a/0/2/1", "a/0/0/7", "a/0/0/2", 90, 403, 374, 64},
};
// Attacker by row, defender by column, in Type's order: 0 none, 1 half, 2 even, 4 double.
constexpr uint8_t chart[17][17] = {
    {2,2,2,2,2,1,2,0,1,2,2,2,2,2,2,2,2}, // Normal
    {4,2,1,1,2,4,1,0,4,2,2,2,2,1,4,2,4}, // Fighting
    {2,4,2,2,2,1,4,2,1,2,2,4,1,2,2,2,2}, // Flying
    {2,2,2,1,1,1,2,1,0,2,2,4,2,2,2,2,2}, // Poison
    {2,2,0,4,2,4,1,2,4,4,2,1,4,2,2,2,2}, // Ground
    {2,1,4,2,1,2,4,2,1,4,2,2,2,2,4,2,2}, // Rock
    {2,1,1,1,2,2,2,1,1,1,2,4,2,4,2,2,4}, // Bug
    {0,2,2,2,2,2,2,4,1,2,2,2,2,4,2,2,1}, // Ghost
    {2,2,2,2,2,4,2,2,1,1,1,2,1,2,4,2,2}, // Steel
    {2,2,2,2,2,1,4,2,4,1,1,4,2,2,4,1,2}, // Fire
    {2,2,2,2,4,4,2,2,2,4,1,1,2,2,2,1,2}, // Water
    {2,2,1,1,4,4,1,2,1,1,4,1,2,2,2,1,2}, // Grass
    {2,2,4,2,0,2,2,2,2,2,4,1,1,2,2,1,2}, // Electric
    {2,4,2,4,2,2,2,2,1,2,2,2,2,1,2,2,0}, // Psychic
    {2,2,4,2,4,2,2,2,1,1,1,4,2,2,1,4,2}, // Ice
    {2,2,2,2,2,2,2,2,1,2,2,2,2,2,2,4,2}, // Dragon
    {2,1,2,2,2,2,2,4,1,2,2,2,2,4,2,2,1}, // Dark
};
// clang-format on

// Generation 4 keeps a "???" at 9 and the later types one further on.
Type type_of(int raw, int generation) {
    if (generation == 4) {
        if (raw == 9) {
            return NoType;
        }
        raw -= raw > 9;
    }
    return raw >= 0 && raw < NoType ? Type(raw) : NoType;
}

uint32_t pixel(uint16_t c) {
    const uint32_t r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31;
    return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16 | 0xFF000000u;
}

// The block of a Nitro graphics file (NCLR, NCGR) whose tag reads `tag`; null when it has none.
const uint8_t* block(Archive::View file, const char* tag, size_t& size) {
    if (!file.data || file.size < 0x10) {
        return nullptr;
    }
    size_t at = u16(file.data + 0x0C);
    while (at + 8 <= file.size) {
        const size_t length = u32(file.data + at + 4);
        if (length < 8 || length > file.size - at) {
            return nullptr;
        }
        if (!std::memcmp(file.data + at, tag, 4)) {
            size = length;
            return file.data + at;
        }
        at += length;
    }
    return nullptr;
}

} // namespace

int effect(Type move, Type first, Type second) {
    if (move >= NoType || first >= NoType) {
        return 4;
    }
    const int one = chart[move][first];
    return one * (second >= NoType || second == first ? 2 : chart[move][second]);
}

int effect(Type move, const Species& on, int ability) {
    switch (ability) {
    case 26: // Levitate
        if (move == Ground) {
            return 0;
        }
        break;
    case 10: // Volt Absorb
    case 78: // Motor Drive
        if (move == Electric) {
            return 0;
        }
        break;
    case 11: // Water Absorb
    case 87: // Dry Skin
        if (move == Water) {
            return 0;
        }
        break;
    case 18: // Flash Fire
        if (move == Fire) {
            return 0;
        }
        break;
    case 157: // Sap Sipper
        if (move == Grass) {
            return 0;
        }
        break;
    default:
        break;
    }
    const int plain = effect(move, on.first, on.second);
    return ability == 25 && plain <= 4 ? 0 : plain; // Wonder Guard
}

int PokemonBook::generation_of(const std::string& code) {
    for (const Files& f : games) {
        if (code.size() == 4 && !code.compare(0, 3, f.code)) {
            return f.generation;
        }
    }
    return 0;
}

const std::string& PokemonBook::at(const std::vector<std::string>& names, int i) {
    static const std::string none;
    return i >= 0 && size_t(i) < names.size() ? names[size_t(i)] : none;
}

std::vector<std::string> PokemonBook::strings(const Archive& text, int file) const {
    std::vector<std::string> out;
    const Archive::View v = text[size_t(file)];
    if (!v.data || v.size < 16) {
        return out;
    }
    std::vector<uint16_t> letters;
    if (generation_ == 4) {
        const size_t count = u16(v.data);
        const uint32_t seed = u16(v.data + 2);
        for (size_t i = 0; i < count && 4 + (i + 1) * 8 <= v.size; ++i) {
            const uint32_t half = seed * 0x2FD * uint32_t(i + 1) & 0xFFFF, key = half | half << 16;
            const size_t at = u32(v.data + 4 + i * 8) ^ key, length = u32(v.data + 8 + i * 8) ^ key;
            letters.clear();
            uint16_t k = uint16_t(0x91BD3 * (i + 1));
            if (length < 4096 && at <= v.size && length * 2 <= v.size - at) {
                for (size_t j = 0; j < length; ++j, k = uint16_t(k + 0x493D)) {
                    letters.push_back(uint16_t(u16(v.data + at + j * 2) ^ k));
                }
            }
            out.push_back(text4(letters.data(), letters.size()));
        }
        return out;
    }
    const size_t count = u16(v.data + 2), section = u32(v.data + 12);
    for (size_t i = 0; i < count && section + 4 + (i + 1) * 8 <= v.size; ++i) {
        const uint8_t* row = v.data + section + 4 + i * 8;
        const size_t at = section + u32(row), length = u16(row + 4);
        letters.clear();
        uint16_t k = uint16_t(0x7C89 + i * 0x2983);
        if (at <= v.size && length * 2 <= v.size - at) {
            for (size_t j = 0; j < length; ++j, k = uint16_t(k << 3 | k >> 13)) {
                letters.push_back(uint16_t(u16(v.data + at + j * 2) ^ k));
            }
        }
        out.push_back(text5(letters.data(), letters.size()));
    }
    return out;
}

bool PokemonBook::open(const Cartridge& cartridge) {
    const Files* game = nullptr;
    for (const Files& f : games) {
        if (cartridge.code().size() == 4 && !cartridge.code().compare(0, 3, f.code)) {
            game = &f;
        }
    }
    if (!game) {
        return false;
    }
    generation_ = game->generation;
    personal_ = Archive(cartridge.file(game->personal));
    moves_ = Archive(cartridge.file(game->moves));
    icons_ = Archive(cartridge.file(game->icons));
    const Archive text(cartridge.file(game->text));
    // The Japanese and Korean releases number their text files a little differently: names are looked for near where
    // the others keep them, by how many there are.
    const auto near = [&](int file, size_t fewest, size_t many) {
        for (int step = 0; step <= 12; ++step) {
            for (int side : {-step, step}) {
                auto names = file + side < 0 ? std::vector<std::string>{} : strings(text, file + side);
                if (names.size() >= fewest && names.size() <= many) {
                    return names;
                }
            }
        }
        return std::vector<std::string>{};
    };
    const bool four = generation_ == 4;
    species_names_ = near(game->species, four ? 494 : 650, four ? 520 : 720);
    move_names_ = near(game->move_names, four ? 468 : 560, four ? 480 : 700);
    ability_names_ = near(game->abilities, four ? 124 : 165, four ? 130 : 170);
    item_names_ = near(game->items, four ? 460 : 620, four ? 540 : 700);
    if (four) {
        // The one list of eighteen whose tenth reads "???".
        for (int step = 0; step <= 40 && type_names_.empty(); ++step) {
            for (int side : {-step, step}) {
                auto names = strings(text, game->abilities + 15 + side);
                if (names.size() == 18 && names[9] == "???") {
                    type_names_ = std::move(names);
                    break;
                }
            }
        }
    }
    return personal_.size() > 400 && moves_.size() > 400;
}

std::string PokemonBook::type_name(Type type) const {
    // The game shouts its types; here they are words among others.
    std::string name = at(type_names_, type >= Fire ? type + 1 : type);
    for (size_t i = 1; i < name.size(); ++i) {
        name[i] = name[i] >= 'A' && name[i] <= 'Z' ? char(name[i] + 32) : name[i];
    }
    return name;
}

Species PokemonBook::species(int species, int form) const {
    Species out;
    if (generation_ == 5 && form > 0) {
        const Archive::View v = personal_[size_t(species)];
        const int own = v.size > 0x20 ? u16(v.data + 0x1C) : 0;
        if (own && form < v.data[0x20]) {
            species = own + form - 1;
        }
    }
    const Archive::View v = personal_[size_t(species)];
    if (v.size < 9) {
        return out;
    }
    for (size_t i = 0; i < 6; ++i) {
        out.base[i] = v.data[i];
    }
    out.first = type_of(v.data[6], generation_);
    out.second = type_of(v.data[7], generation_);
    out.catch_rate = v.data[8];
    return out;
}

Species PokemonBook::species(const Pokemon& fighting) const {
    Species out = species(fighting.species, fighting.form);
    if (fighting.first_type >= 0) {
        out.first = type_of(fighting.first_type, generation_);
        out.second = type_of(fighting.second_type, generation_);
    }
    return out;
}

Move PokemonBook::move(int move) const {
    Move out;
    const Archive::View v = moves_[size_t(move)];
    if (v.size < 7) {
        return out;
    }
    if (generation_ == 4) {
        out.kind = v.data[2] == 0 ? MoveKind::Physical : v.data[2] == 1 ? MoveKind::Special : MoveKind::Status;
        out.power = v.data[3];
        out.type = type_of(v.data[4], 4);
        out.accuracy = v.data[5];
        out.pp = v.data[6];
    } else {
        out.type = type_of(v.data[0], 5);
        out.kind = v.data[2] == 1 ? MoveKind::Physical : v.data[2] == 2 ? MoveKind::Special : MoveKind::Status;
        out.power = v.data[3];
        out.accuracy = v.data[4] > 100 ? 0 : v.data[4];
        out.pp = v.data[5];
    }
    return out;
}

// One byte a species says which of the three palettes its icon wears (generation 5: a nibble for each sex). The list
// is in the program, at a place of its own in every release: it starts with an empty entry and the first fifteen
// species, whose order no other bytes that small share, and goes on to the last one.
bool PokemonBook::find_palettes(const Bytes& ram) {
    static constexpr uint8_t begins[] = {0, 1, 1, 1, 0, 0, 0, 0, 2, 2, 1, 1, 0, 1, 2, 2};
    const size_t want = generation_ == 4 ? 494 : 650;
    for (size_t at = 0; at + want <= ram.size(); at += 4) {
        if (std::equal(std::begin(begins), std::end(begins), ram.begin() + long(at),
                       [](uint8_t want_low, uint8_t b) { return (b & 15) == want_low; }) &&
            std::all_of(ram.begin() + long(at), ram.begin() + long(at + want),
                        [&](uint8_t b) { return (b & 15) < 3 && b >> 4 < (generation_ == 4 ? 1 : 3); })) {
            palette_of_.assign(ram.begin() + long(at), ram.begin() + long(at + want));
            return true;
        }
    }
    return false;
}

const PokemonBook::Icon& PokemonBook::icon(int species, const Bytes& ram) {
    static const Icon none;
    if (const auto found = shown_.find(species); found != shown_.end()) {
        return found->second;
    }
    if (palette_of_.empty() && (searched_ || ram.empty() || !find_palettes(ram))) {
        searched_ |= !ram.empty(); // not there: names only, and no second look
        return none;
    }
    const size_t file = generation_ == 4 ? size_t(species) + 7 : size_t(species) * 2 + 8;
    if (size_t(species) >= palette_of_.size() || file >= icons_.size()) {
        return none;
    }
    size_t colours_size = 0, shapes_size = 0;
    const uint8_t* colours = block(icons_[0], "TTLP", colours_size);
    const uint8_t* shapes = block(icons_[file], "RAHC", shapes_size);
    if (!colours || !shapes || colours_size < 0x18 + 96 || shapes_size < 0x20 + 1024) {
        return none;
    }
    const uint8_t* palette = colours + 0x18 + size_t(palette_of_[size_t(species)] & 15) * 32;
    Icon& out = shown_[species];
    for (size_t step = 0; step < 2; ++step) {
        auto& px = out[step];
        px.assign(32 * 32, 0);
        for (size_t tile = 0; tile < 16; ++tile) {
            for (size_t i = 0; i < 64; ++i) {
                const uint8_t two = shapes[0x20 + step * 512 + tile * 32 + i / 2];
                const int c = i & 1 ? two >> 4 : two & 15;
                if (c) {
                    px[(tile / 4 * 8 + i / 8) * 32 + tile % 4 * 8 + i % 8] = pixel(u16(palette + c * 2));
                }
            }
        }
    }
    return out;
}

} // namespace play::ds
