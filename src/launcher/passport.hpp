#pragma once
#include <algorithm>

namespace rgds {
// Keep a separate place in each half of the book. Nearby can add or remove
// friends while the Journal is open, so never trust a saved row on its own.
struct PassportCursor {
    static constexpr int columns = 4, page_size = 12;
    bool friends = false;
    int stamp = 0, person = 0;

    int count(int people) const { return friends ? people : page_size; }

    int index(int people) const { return friends ? std::clamp(person, 0, std::max(0, people - 1)) : stamp; }

    void select(int next, int people) {
        if (next >= 0 && next < count(people)) {
            (friends ? person : stamp) = next;
        }
    }

    void turn(int direction, int people) {
        if (friends && people > page_size) {
            const int pages = (people + page_size - 1) / page_size;
            const int page = (index(people) / page_size + pages + direction) % pages;
            person = page * page_size;
        }
    }

    void move(int code, int people) {
        const int current = index(people);
        if (code == 11) {
            friends = !friends;
        } else if (code == 13 || code == 14) {
            const int direction = code == 13 ? -1 : 1;
            if (friends && people > page_size) {
                turn(direction, people);
            } else {
                select(current + direction, people);
            }
        } else if (code == 0 || code == 1) {
            select(current + (code == 0 ? -1 : 1), people);
        } else if (code == 8) {
            select(current - columns, people);
        } else if (code == 9 && (current / columns + 1) * columns < count(people)) {
            select(std::min(count(people) - 1, current + columns), people);
        }
    }
};
} // namespace rgds
