// SPDX-License-Identifier: GPL-3.0-or-later
// The teams in a DS Pokémon game's memory (Diamond to White 2), found by what they look like and not by address, so
// every language and most ROM hacks read alike. A team is {6, count, count records}; a record's data is encrypted and
// carries a checksum, which is what tells a team from other bytes. Formats: the pret decompilations (pokediamond,
// pokeplatinum, pokeheartgold) and Project Pokémon's notes on generations 4 and 5.
#pragma once
#include "ds/cartridge.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace play::ds {

struct Pokemon {
    uint32_t pid = 0, owner = 0;
    int species = 0, form = 0, item = 0, ability = 0, level = 0, hp = 0, max_hp = 0;
    uint32_t experience = 0, status = 0;
    bool egg = false, nicknamed = false;
    std::array<int, 4> moves{}, pp{};
    std::array<int, 5> stats{}; // attack, defence, speed, special attack, special defence
    std::string name;
    // In a generation 4 battle: its types as the cartridge numbers them, which moves can change; else -1.
    int first_type = -1, second_type = -1;
};

struct Team {
    uint32_t at = 0; // where in main memory
    std::vector<Pokemon> members;
};

// Size of one record in a team: 236 bytes in generation 4, 220 in generation 5.
constexpr uint32_t record_size(int generation) {
    return generation == 4 ? 236 : 220;
}

// One record; false when it is not a whole Pokémon (its checksum says so).
bool read_pokemon(const uint8_t* record, int generation, Pokemon& out);
// The team at `at`, false when there is none there now.
bool read_team(const uint8_t* ram, uint32_t size, uint32_t at, int generation, Team& out);
// Every team in memory. About 4 MB is read: for opening the companion and now and then after, not every frame.
std::vector<Team> find_teams(const uint8_t* ram, uint32_t size, int generation);

// What is going on: the player's team, and in a battle the other side and who is out.
struct Scene {
    bool found = false; // a team was found at all
    std::vector<Pokemon> team, foes;
    bool battle = false;
    std::vector<int> out, foes_out; // places in `team` and `foes` of who is fighting (two each in a double battle)
};

// Reads the scene from a copy of main memory. During a battle a game keeps the teams it was started with, the ones it
// works on and an open record of each Pokémon that is out; afterwards the first of those stay behind for a while, so
// only a second copy of the other side, and in generation 4 the open records, mean a battle. The records know more than
// the teams: what a Pokémon turned into, its types and its ability as they are at the moment.
class SceneReader {
public:
    explicit SceneReader(int generation) : generation_(generation) {}

    Scene read(const uint8_t* ram, uint32_t size);

private:
    int generation_;
    uint32_t home_ = 0; // the save's own copy of the player's team, once known
};

// Generation 4's own letters as UTF-8 (0xFFFF ends); generation 5 writes UTF-16.
std::string text4(const uint16_t* letters, size_t most);
std::string text5(const uint16_t* letters, size_t most);

} // namespace play::ds
