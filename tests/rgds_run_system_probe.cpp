// Test driver for tests/test_rgds_run_system.py: helpers::system::suspend_linux on its own (RG DS OS's token
// handshake with /usr/libexec/rgds/power), which the command line reaches only on the handheld.
//   rgds_run_system_probe RUNTIME COMMAND...
#include "helpers.hpp"

int main(int argc, char** argv) {
    if (argc < 3) {
        return 2;
    }
    std::vector<std::string> command(argv + 2, argv + argc);
    try {
        rgds::run::helpers::system::suspend_linux(command, argv[1]);
        std::cout << "returned" << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cout << "error: " << error.what() << std::endl;
        return 1;
    }
}
