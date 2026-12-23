// memory_guard.hpp on a /proc of the test's making (tests/test_memory_guard.py):
//   memory_guard_probe <proc> <seconds since the game started, or =<MiB available from here on>>...
// prints what was read, then 1 for each sample that raised the alarm and 0 for the others.
#include "../src/runtime/memory_guard.hpp"

#include <iostream>

int main(int argc, char** argv) {
    auto sample = rgds::run::read_memory(argv[1]);
    std::cout << sample.available_kib << " " << sample.swap_total_kib << " " << sample.swap_free_kib << " "
              << sample.full_avg10 << " ";
    rgds::run::MemoryGuard guard(0);
    for (int i = 2; i < argc; i++) {
        if (argv[i][0] == '=') {
            sample.available_kib = std::atol(argv[i] + 1) * 1024;
            continue;
        }
        const double now = std::strtod(argv[i], nullptr);
        std::cout << (guard.due(now) ? guard.low(sample, now) ? "1" : "0" : "-");
    }
}
