// SPDX-License-Identifier: GPL-3.0-or-later
// What a DS Pokémon cartridge knows about its species, moves and abilities: names in the game's own language, types,
// base stats and party icons, read from the player's own cartridge (nothing of it ships with RG DS). File numbers and
// layouts: the pret decompilations and Project Pokémon's notes; HeartGold (USA) is the one checked by hand.
#pragma once
#include "ds/cartridge.hpp"
#include "ds/pokemon_team.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace play::ds {

// The seventeen types, numbered as generation 5 does.
enum Type : uint8_t {
    Normal,
    Fighting,
    Flying,
    Poison,
    Ground,
    Rock,
    Bug,
    Ghost,
    Steel,
    Fire,
    Water,
    Grass,
    Electric,
    Psychic,
    Ice,
    Dragon,
    Dark,
    NoType
};

struct Species {
    std::array<int, 6> base{}; // HP, attack, defence, speed, special attack, special defence
    Type first = NoType, second = NoType;
    int catch_rate = 0;
};

enum class MoveKind : uint8_t {
    Physical,
    Special,
    Status
};

struct Move {
    Type type = NoType;
    MoveKind kind = MoveKind::Status;
    int power = 0, accuracy = 0, pp = 0; // power 0 or 1: none or its own rule
};

// How hard a move of one type hits, in quarters: 0, 1, 2, 4 (even), 8 or 16.
int effect(Type move, Type first, Type second);
// The same with an ability that shrugs the type off (Levitate, Flash Fire, ...).
int effect(Type move, const Species& on, int ability);

class PokemonBook {
public:
    // False when the cartridge is not one of the nine games, or its files are not where they should be.
    bool open(const Cartridge& cartridge);

    int generation() const { return generation_; } // 4 or 5

    // "" when out of range or the text could not be read.
    const std::string& species_name(int species) const { return at(species_names_, species); }

    const std::string& move_name(int move) const { return at(move_names_, move); }

    const std::string& ability_name(int ability) const { return at(ability_names_, ability); }

    const std::string& item_name(int item) const { return at(item_names_, item); }

    // A type as the game writes it, "" where the cartridge's list was not found.
    std::string type_name(Type type) const;

    int species_count() const { return int(species_names_.size()) - 1 - (generation_ == 4 ? 2 : 0); } // no egg entries

    // A form with its own stats (Rotom, Deoxys, ...) where the cartridge says which.
    Species species(int species, int form = 0) const;
    // The one fighting: with the types it has at the moment, where the battle says so.
    Species species(const Pokemon& fighting) const;
    Move move(int move) const;

    // The 32x32 party icon's two steps as canvas pixels (0: see-through); empty when it cannot be read. `ram` is main
    // memory, where the running game keeps the list of which palette each icon wears.
    using Icon = std::array<std::vector<uint32_t>, 2>;
    const Icon& icon(int species, const Bytes& ram);

    // The generation a game code belongs to (its first three letters), 0 for any other game.
    static int generation_of(const std::string& code);

private:
    static const std::string& at(const std::vector<std::string>& names, int i);
    std::vector<std::string> strings(const Archive& text, int file) const;
    bool find_palettes(const Bytes& ram);

    int generation_ = 0;
    std::vector<std::string> species_names_, move_names_, ability_names_, item_names_, type_names_;
    Archive personal_, moves_, icons_;
    std::vector<uint8_t> palette_of_;
    bool searched_ = false;
    std::map<int, Icon> shown_;
};

} // namespace play::ds
