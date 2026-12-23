// SPDX-License-Identifier: GPL-3.0-or-later
#include "ds/pokemon_team.hpp"

#include <cstring>

namespace play::ds {

namespace {

void put(std::string& out, uint32_t c) {
    if (c < 0x80) {
        out += char(c);
    } else if (c < 0x800) {
        out += char(0xC0 | c >> 6);
        out += char(0x80 | (c & 63));
    } else {
        out += char(0xE0 | c >> 12);
        out += char(0x80 | (c >> 6 & 63));
        out += char(0x80 | (c & 63));
    }
}

// The games' generator, xored over 16-bit words.
void decrypt(uint8_t* p, size_t bytes, uint32_t seed) {
    for (size_t i = 0; i + 1 < bytes; i += 2) {
        seed = seed * 0x41C64E6Du + 0x6073u;
        const uint16_t v = uint16_t(u16(p + i) ^ (seed >> 16));
        p[i] = uint8_t(v);
        p[i + 1] = uint8_t(v >> 8);
    }
}

// Where blocks A, B, C and D sit, by the order number: all 24 orders of four in turn.
std::array<int, 4> places(uint32_t order) {
    std::array<int, 4> left{0, 1, 2, 3}, block{};
    int remaining = 4;
    for (uint32_t i = 0, f = 6; i < 4; ++i) {
        const int pick = int(order / f);
        order %= f;
        block[i] = left[size_t(pick)]; // the block that is written i-th
        for (int k = pick; k + 1 < remaining; ++k) {
            left[size_t(k)] = left[size_t(k + 1)];
        }
        --remaining;
        f = f == 6 ? 2 : 1;
    }
    std::array<int, 4> at{};
    for (int i = 0; i < 4; ++i) {
        at[size_t(block[size_t(i)])] = i;
    }
    return at;
}

} // namespace

std::string text4(const uint16_t* letters, size_t most) {
    // 0x15F..0x19E: the accented letters À to ÿ in Latin-1's order, then Œ œ.
    std::string out;
    for (size_t i = 0; i < most && letters[i] != 0xFFFF; ++i) {
        const uint16_t c = letters[i];
        if (c >= 0x121 && c <= 0x12A) {
            put(out, uint32_t('0' + c - 0x121));
        } else if (c >= 0x12B && c <= 0x144) {
            put(out, uint32_t('A' + c - 0x12B));
        } else if (c >= 0x145 && c <= 0x15E) {
            put(out, uint32_t('a' + c - 0x145));
        } else if (c >= 0x15F && c <= 0x19E) {
            put(out, uint32_t(0xC0 + c - 0x15F));
        } else if (c >= 0x02 && c <= 0x4F) {
            put(out, uint32_t(0x3041 + c - 0x02)); // hiragana, checked against no Japanese cartridge yet
        } else if (c >= 0x52 && c <= 0xA0) {
            put(out, uint32_t(0x30A1 + c - 0x52));
        } else {
            switch (c) {
            case 0x19F:
                put(out, 0x152);
                break;
            case 0x1A0:
                put(out, 0x153);
                break;
            case 0x1AB:
                out += '!';
                break;
            case 0x1AC:
                out += '?';
                break;
            case 0x1AD:
                out += ',';
                break;
            case 0x1AE:
                out += '.';
                break;
            case 0x1AF:
                put(out, 0x2026);
                break;
            case 0x1B1:
                out += '/';
                break;
            case 0x1B2:
            case 0x1B3:
                out += '\'';
                break;
            case 0x1B9:
                out += '(';
                break;
            case 0x1BA:
                out += ')';
                break;
            case 0x1BB:
                put(out, 0x2642);
                break;
            case 0x1BC:
                put(out, 0x2640);
                break;
            case 0x1BD:
                out += '+';
                break;
            case 0x1BE:
                out += '-';
                break;
            case 0x1C2:
                out += '&';
                break;
            case 0x1C4:
                out += ':';
                break;
            case 0x1DE:
            case 0xE000:
                out += ' ';
                break;
            default:
                break;
            }
        }
    }
    return out;
}

std::string text5(const uint16_t* letters, size_t most) {
    std::string out;
    for (size_t i = 0; i < most && letters[i] != 0xFFFF; ++i) {
        const uint16_t c = letters[i];
        if (c == 0xFFFE) {
            out += ' ';
        } else if (c == 0x246D || c == 0xE08E) {
            put(out, 0x2642); // the games' own male and female signs
        } else if (c == 0x246E || c == 0xE08F) {
            put(out, 0x2640);
        } else if (c == 0x2019) {
            out += '\'';
        } else if (c >= 0x20 && (c < 0xD800 || c >= 0xF900)) {
            put(out, c);
        }
    }
    return out;
}

bool read_pokemon(const uint8_t* record, int generation, Pokemon& out) {
    uint8_t d[236];
    const uint32_t size = record_size(generation);
    std::memcpy(d, record, size);
    const uint32_t pid = u32(d);
    const uint16_t flags = u16(d + 4), sum = u16(d + 6);
    // Bit 0 and 1: the game has the live numbers and the data open to work on; bit 2: it found the data damaged.
    if (flags & ~3u) {
        return false;
    }
    if (!(flags & 2)) {
        decrypt(d + 8, 128, sum);
    }
    if (!(flags & 1)) {
        decrypt(d + 0x88, size - 0x88, pid);
    }
    uint16_t total = 0;
    for (int i = 0; i < 128; i += 2) {
        total = uint16_t(total + u16(d + 8 + i));
    }
    const auto at = places((pid >> 13 & 31) % 24);
    const uint8_t *a = d + 8 + at[0] * 32, *b = d + 8 + at[1] * 32, *c = d + 8 + at[2] * 32, *live = d + 0x88;
    Pokemon p;
    p.pid = pid;
    p.species = u16(a);
    p.item = u16(a + 2);
    p.owner = u32(a + 4);
    p.experience = u32(a + 8);
    p.ability = a[0x0D];
    for (size_t i = 0; i < 4; ++i) {
        p.moves[i] = u16(b + i * 2);
        p.pp[i] = b[8 + i];
    }
    const uint32_t genes = u32(b + 0x10);
    p.egg = (genes >> 30 & 1) != 0;
    p.nicknamed = (genes >> 31) != 0;
    p.form = b[0x18] >> 3;
    p.status = u32(live);
    p.level = live[4];
    p.hp = u16(live + 6);
    p.max_hp = u16(live + 8);
    for (size_t i = 0; i < 5; ++i) {
        p.stats[i] = u16(live + 10 + i * 2);
    }
    // While the data is open its checksum is the old one; the numbers must still make sense.
    if ((!(flags & 2) && total != sum) || p.species < 1 || p.species > 2047 || p.level < 1 || p.level > 100 ||
        p.max_hp < 1 || p.max_hp > 999 || p.hp > p.max_hp || p.moves[0] > 2047) {
        return false;
    }
    uint16_t letters[11];
    for (size_t i = 0; i < 11; ++i) {
        letters[i] = u16(c + i * 2);
    }
    p.name = generation == 4 ? text4(letters, 11) : text5(letters, 11);
    out = std::move(p);
    return true;
}

bool read_team(const uint8_t* ram, uint32_t size, uint32_t at, int generation, Team& out) {
    if (at + 8 > size || u32(ram + at) != 6) {
        return false;
    }
    const uint32_t count = u32(ram + at + 4), step = record_size(generation);
    if (count < 1 || count > 6 || at + 8 + step * 6 > size) {
        return false;
    }
    Team team;
    team.at = at;
    for (uint32_t i = 0; i < count; ++i) {
        Pokemon p;
        if (!read_pokemon(ram + at + 8 + i * step, generation, p)) {
            return false;
        }
        team.members.push_back(std::move(p));
    }
    out = std::move(team);
    return true;
}

std::vector<Team> find_teams(const uint8_t* ram, uint32_t size, int generation) {
    std::vector<Team> found;
    for (uint32_t at = 0; at + 8 <= size; at += 4) {
        if (ram[at] != 6 || !ram[at + 4] || ram[at + 4] > 6) {
            continue;
        }
        Team team;
        if (read_team(ram, size, at, generation, team)) {
            found.push_back(std::move(team));
        }
    }
    return found;
}

namespace {

bool same_team(const Team& a, const Team& b) {
    if (a.members.size() != b.members.size()) {
        return false;
    }
    // By who is in it, in any order: switching in a battle may reorder the copy it works on.
    for (const Pokemon& p : a.members) {
        bool there = false;
        for (const Pokemon& q : b.members) {
            there |= p.pid == q.pid;
        }
        if (!there) {
            return false;
        }
    }
    return true;
}

// Fighting only ever takes HP and PP from what a team came with.
int strength(const Team& t) {
    int sum = 0;
    for (const Pokemon& p : t.members) {
        sum += p.hp * 8;
        for (int pp : p.pp) {
            sum += pp;
        }
    }
    return sum;
}

// Generation 4's open record of a Pokémon that is out, 0xC0 bytes: species, five stats, moves (0x0C), changes of its
// stats (0x18, 6 is none), types (0x24), form, ability, PP (0x2C), level (0x34), HP (0x4C), most HP and its number (0x68).
constexpr uint32_t record_bytes = 0xC0;

bool is_record_of(const uint8_t* at, const Pokemon& p) {
    if (u32(at + 0x68) != p.pid || u16(at) < 1 || u16(at) > 2047 || at[0x34] < 1 || at[0x34] > 100 ||
        u32(at + 0x50) < 1 || u32(at + 0x50) > 999 || u32(at + 0x4C) > u32(at + 0x50)) {
        return false;
    }
    for (int i = 0x18; i < 0x20; ++i) {
        if (at[i] > 12) {
            return false;
        }
    }
    return true;
}

void take_record(const uint8_t* at, Pokemon& p) {
    p.species = u16(at);
    p.form = at[0x26] & 31;
    p.ability = at[0x27];
    p.first_type = at[0x24];
    p.second_type = at[0x25];
    p.level = at[0x34];
    p.hp = int(u32(at + 0x4C));
    p.max_hp = int(u32(at + 0x50));
    for (size_t i = 0; i < 4; ++i) {
        p.moves[i] = u16(at + 0x0C + i * 2);
        p.pp[i] = at[0x2C + i];
    }
}

} // namespace

Scene SceneReader::read(const uint8_t* ram, uint32_t size) {
    Scene scene;
    const std::vector<Team> teams = find_teams(ram, size, generation_);
    // One group a team, its copies in address order.
    std::vector<std::vector<const Team*>> groups;
    for (const Team& t : teams) {
        bool placed = false;
        for (auto& g : groups) {
            if (same_team(*g.front(), t)) {
                g.push_back(&t);
                placed = true;
                break;
            }
        }
        if (!placed) {
            groups.push_back({&t});
        }
    }
    if (groups.empty()) {
        return scene;
    }
    // The player's: the one at the save's place, else the one there are most copies of (the save's, and in a battle two
    // more), the first of them in memory.
    const std::vector<const Team*>* mine = nullptr;
    for (const auto& g : groups) {
        if (home_ && g.front()->at == home_) {
            mine = &g;
            break;
        }
        if (!mine || g.size() > mine->size()) {
            mine = &g;
        }
    }
    home_ = mine->front()->at;
    const Team* own = mine->front();
    scene.found = true;

    const Team* foes = nullptr;
    const uint8_t* records = nullptr;
    for (const auto& g : groups) {
        if (&g == mine) {
            continue;
        }
        const Team* now = g.front();
        for (const Team* t : g) {
            now = strength(*t) < strength(*now) ? t : now;
        }
        std::vector<int> out, foes_out;
        if (g.size() < 2) {
            continue;
        }
        if (generation_ == 4) {
            // Four records side by side: the player's, the foe's, and the partners of both.
            for (uint32_t at = 0; foes_out.empty() && at + record_bytes * 4 <= size; at += 4) {
                const uint32_t pid = u32(ram + at + 0x68);
                for (const Pokemon& lead : own->members) {
                    if (pid != lead.pid || !is_record_of(ram + at, lead)) {
                        continue;
                    }
                    out.clear();
                    for (uint32_t k = 0; k < 4; ++k) {
                        const auto& side = k & 1 ? now->members : own->members;
                        for (size_t i = 0; i < side.size(); ++i) {
                            if (is_record_of(ram + at + k * record_bytes, side[i])) {
                                (k & 1 ? foes_out : out).push_back(int(i));
                                break;
                            }
                        }
                    }
                    records = ram + at;
                    break;
                }
            }
        } else {
            for (size_t i = 0; i < now->members.size() && foes_out.empty(); ++i) {
                if (now->members[i].hp > 0) {
                    foes_out.push_back(int(i));
                }
            }
        }
        if (!foes_out.empty()) {
            foes = now;
            scene.out = std::move(out);
            scene.foes_out = std::move(foes_out);
            break;
        }
    }
    if (foes) {
        scene.battle = true;
        scene.foes = foes->members;
        // The copy being fought with is the one that is no longer as the save has it.
        for (const Team* t : *mine) {
            if (strength(*t) != strength(*mine->front())) {
                own = t;
            }
        }
        if (scene.out.empty()) {
            const auto& first = mine->front()->members;
            for (const Pokemon& p : own->members) {
                for (size_t i = 0; i < first.size() && scene.out.empty(); ++i) {
                    if (p.hp > 0 && first[i].pid == p.pid) {
                        scene.out.push_back(int(i));
                    }
                }
            }
            if (scene.out.empty()) {
                scene.out.push_back(0); // all down: the battle is being lost
            }
        }
    }
    scene.team = own->members;
    // A copy may keep its members in another order than the one `out` was read from.
    if (foes && own != mine->front()) {
        for (int& i : scene.out) {
            const uint32_t pid = mine->front()->members[size_t(i)].pid;
            for (size_t k = 0; k < own->members.size(); ++k) {
                if (own->members[k].pid == pid) {
                    i = int(k);
                    break;
                }
            }
        }
    }
    if (foes && records) {
        for (uint32_t k = 0; k < 4; ++k) {
            auto& side = k & 1 ? scene.foes : scene.team;
            for (int i : k & 1 ? scene.foes_out : scene.out) {
                if (is_record_of(records + k * record_bytes, side[size_t(i)])) {
                    take_record(records + k * record_bytes, side[size_t(i)]);
                }
            }
        }
    }
    return scene;
}

} // namespace play::ds
