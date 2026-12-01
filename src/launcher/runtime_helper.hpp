#pragma once
// Which program answers a runtime helper (docs/CPP_RUNTIME_PLAN.md, phase 4): the release's bin/rgds-run when it has
// one (`rgds-run <helper> <the script's arguments>`; it hands anything it does not do to the script itself), else the
// Python script as before. The arguments after these first words are the same either way.
#include <filesystem>
#include <string>
#include <unistd.h>
#include <vector>

namespace rgds {
inline std::vector<std::string> runtime_helper(const std::filesystem::path& app, const std::string& helper,
                                               const std::string& script) {
    const auto native = app / "bin/rgds-run";
    if (::access(native.c_str(), X_OK) == 0) {
        return {native.string(), helper};
    }
    return {"python3", "-B", (app / "runtime" / script).string()};
}
} // namespace rgds
