// The parts of a 3DS launch that need a minute of play or the handheld's /sys (tests/test_ctr_launch.py).
#include "../src/runtime/launch.hpp"

using namespace rgds::run;
using namespace rgds::run::launch_detail;

int main(int argc, char** argv) {
    const std::vector<std::string> a(argv + 1, argv + argc);
    if (a.at(0) == "starts-over") { // <player> <core> <rom>
        std::cout << (together::starts_over(a.at(1), a.at(2), a.at(3), false) ? "fresh" : "continue");
    } else if (a.at(0) == "remember") { // <player> <core> <rom> <began> <ended>
        together::remember(a.at(1), a.at(2), a.at(3), std::stod(a.at(4)), std::stod(a.at(5)));
    } else if (a.at(0) == "played") { // <player> <id> <now>
        together::mark_played(a.at(1), a.at(2), std::stod(a.at(3)));
    } else if (a.at(0) == "finish") { // <player> <core> <rom> <wireless> <.net file> <began> <ended>
        together::finish(a.at(1), a.at(2), a.at(3), a.at(4), read_fields(a.at(5)), std::stod(a.at(6)),
                         std::stod(a.at(7)));
    } else if (a.at(0) == "gpu") { // <driver> <file>: what the file holds while a game runs
        GpuProfiling on(true, a.at(1));
        std::cout << read_text(a.at(2)).value_or("");
    }
    return 0;
}
