// tests/test_rgds_run_plan.py's window into src/runtime/plan.hpp alone (no supervisor, no launch code), so the plan
// port can be compared with runtime/emulators.py while the rest of rgds-run is still being written.
//
//   probe plan CORE APP DATA ROM PREPARE(0|1) IDENTITY('' = none) FRESH(0|1)
//   probe resolve ROM DATA CORE
//   probe system ROM
// One JSON line on stdout: the result, or {"error": "ValueError"|"OSError"|"Unsupported"|"crash", "message": ...}.
// PROBE_RGDS_OS=1 plays an RG DS OS handheld (linux_platform.rgds_os), so its display paths are compared on the Mac.
#define rgds_os rgds_os_real
#include "common.hpp"
#undef rgds_os

namespace rgds::run {
inline bool rgds_os(const fs::path& os_release = "/etc/os-release") {
    return getenv_opt("PROBE_RGDS_OS").value_or("") == "1" || rgds_os_real(os_release);
}
} // namespace rgds::run

#include "plan.hpp"

using namespace rgds::run;

static void fail(const char* kind, const std::string& message) {
    Json j;
    j["error"] = kind;
    j["message"] = message;
    std::cout << "@@" << json_dumps(j) << std::endl;
}

int main(int argc, char** argv) {
    std::vector<std::string> a(argv + 1, argv + argc);
    try {
        Json out;
        if (a.size() == 8 && a[0] == "plan") {
            auto plan = launch_plan(a[1], a[2], a[3], a[4], a[5] == "1", a[6].empty() ? fs::path() : fs::path(a[6]),
                                    a[7] == "1");
            out = plan.to_json(true);
        } else if (a.size() == 4 && a[0] == "resolve") {
            out["path"] = resolve_rom(a[1], a[2], a[3]).string();
        } else if (a.size() == 2 && a[0] == "system") {
            out["system"] = system_of(a[1]);
            out["engine"] = engine_for(a[1], "rgds-experimental");
        } else {
            std::cerr << "usage: probe plan|resolve|system ..." << std::endl;
            return 2;
        }
        std::cout << "@@" << json_dumps(out) << std::endl;
    } catch (const Unsupported& e) {
        fail("Unsupported", e.what());
    } catch (const LaunchError& e) {
        fail("ValueError", e.what());
    } catch (const OsError& e) {
        fail("OSError", e.what());
    } catch (const std::exception& e) {
        fail("crash", e.what());
    }
    return 0;
}
