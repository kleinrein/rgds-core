// Test driver for rgds-run's Nearby helper (tests/test_rgds_run_nearby.py) until run_main.cpp dispatches it:
//   rgds_run_nearby nearby --folder ... (the same arguments as `rgds-run nearby`)
#include "nearby.hpp"

int main(int argc, char** argv) {
    if (argc < 2 || std::string(argv[1]) != "nearby") {
        std::cerr << "usage: rgds_run_nearby nearby --folder DIR ..." << std::endl;
        return 2;
    }
    return rgds::run::nearby::main(argc, argv);
}
