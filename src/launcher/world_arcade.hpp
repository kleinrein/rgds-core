#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>

namespace rgds {
// Board coordinates are row-major. Directions are left, right, up, down.
struct WorldArcade {
    std::array<int, 25> cells{};
    int position = 0, held = -1, powered = 0, lives = 3, lane = 1;
    bool stuck = false;
    uint32_t seed = 0;

    int random(int n) {
        seed = seed * 1664525u + 1013904223u;
        return int((seed >> 8) % n);
    }

    static int neighbour(int i, int dir, int width) {
        if ((dir == 0 && i % width == 0) || (dir == 1 && i % width == width - 1)) {
            return -1;
        }
        const int next = i + (dir < 2 ? 1 : width) * (dir % 2 ? 1 : -1);
        return next < 0 || next >= width * width ? -1 : next;
    }

    bool slide(int i) {
        if (std::abs(position / 3 - i / 3) + std::abs(position % 3 - i % 3) != 1) {
            return false;
        }
        std::swap(cells[position], cells[i]);
        position = i;
        return true;
    }

    int ordered() const {
        int n = 0;
        for (int i = 0; i < 8; ++i) {
            n += cells[i] == i + 1;
        }
        return n;
    }

    void shuffle() {
        for (int i = 0; i < 8; ++i) {
            cells[i] = i + 1;
        }
        position = 8;
        // A walk from the solved board preserves parity.
        do {
            for (int j = 0; j < 80; ++j) {
                slide(random(9));
            }
        } while (ordered() > 4);
    }

    // Each connector is a bit in direction order. Only reciprocal sockets conduct.
    void connect() {
        powered = 1;
        int before;
        do {
            before = powered;
            for (int i = 0; i < 16; ++i) {
                if (!(powered & (1 << i))) {
                    continue;
                }
                for (int d = 0; d < 4; ++d) {
                    int j = neighbour(i, d, 4);
                    if (j >= 0 && (cells[i] & (1 << d)) && (cells[j] & (1 << (d ^ 1)))) {
                        powered |= 1 << j;
                    }
                }
            }
        } while (before != powered);
    }

    void rotate(int i) {
        const int c = cells[i];
        cells[i] = ((c & 1) << 2) | ((c & 4) >> 1) | ((c & 2) << 2) | ((c & 8) >> 3);
    }

    void wire() {
        // Grow a spanning tree, then rotate each tile independently.
        for (int i = 1; i < 16; ++i) {
            const int d = i < 4 || (i % 4 && random(2)) ? 0 : 2;
            cells[i] |= 1 << d;
            cells[neighbour(i, d, 4)] |= 1 << (d ^ 1);
        }
        for (int i = 0; i < 16; ++i) {
            for (int n = random(4); n; --n) {
                rotate(i);
            }
        }
        connect();
        if (powered == 65535) {
            rotate(15);
            connect();
        }
    }

    // Smallest ring on a peg is always on top.
    int top(int peg) const {
        for (int i = 0; i < 4; ++i) {
            if (cells[i] == peg) {
                return i;
            }
        }
        return 4;
    }

    bool transfer(int peg) {
        if (held < 0) {
            if (top(peg) == 4) {
                return false;
            }
            held = top(peg);
        } else {
            if (top(peg) < held) {
                return false;
            }
            cells[held] = peg;
            held = -1;
        }
        return true;
    }

    void plant() {
        std::array<int, 16> free{};
        int n = 0;
        for (int i = 0; i < 16; ++i) {
            if (!cells[i]) {
                free[n++] = i;
            }
        }
        if (n) {
            cells[free[random(n)]] = random(5) ? 1 : 2;
        }
    }

    bool merge(int dir) {
        const auto old = cells;
        for (int row = 0; row < 4; ++row) {
            auto index = [&](int n) {
                int col = dir % 2 ? 3 - n : n;
                return dir < 2 ? row * 4 + col : col * 4 + row;
            };
            int end = 0, locked = 0;
            for (int n = 0; n < 4; ++n) {
                const int fruit = old[index(n)];
                cells[index(n)] = 0;
                if (!fruit) {
                    continue;
                }
                if (end > locked && cells[index(end - 1)] == fruit) {
                    ++cells[index(end - 1)];
                    locked = end;
                } else {
                    cells[index(end++)] = fruit;
                }
            }
        }
        if (old == cells) {
            return false;
        }
        plant();
        stuck = true;
        for (int i = 0; i < 16; ++i) {
            if (!cells[i] || (i % 4 && cells[i] == cells[i - 1]) || (i >= 4 && cells[i] == cells[i - 4])) {
                stuck = false;
            }
        }
        return true;
    }

    void glacier() {
        for (int i : {1, 6, 11, 14, 22}) {
            cells[i] = -1;
        }
        for (int i : {2, 4, 10, 12, 19, 20, 24}) {
            cells[i] = 1;
        }
    }

    bool glide(int d, int& flags) {
        const int start = position;
        for (;;) {
            const int next = neighbour(position, d, 5);
            if (next < 0 || cells[next] < 0) {
                return position != start;
            }
            position = next;
            flags += cells[next];
            cells[next] = 0;
        }
    }
};
} // namespace rgds
