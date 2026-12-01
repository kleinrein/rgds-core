// rgds-run: starts a game, an app or a port and watches it until it ends (docs/CPP_RUNTIME_PLAN.md).
//
//   rgds-run launch --app APP --data DATA --core CORE --rom ROM [--display-handoff-fd N]
//   rgds-run plan   --app APP --data DATA --core CORE --rom ROM [--json] [--prepare] [--fresh] [--identity PATH]
//   rgds-run catalog --app APP
//
// The same arguments, environment, files and exit codes as `python3 runtime/emulators.py`, which it replaces. What
// this build does not do yet (it throws Unsupported before touching anything) goes to that script unchanged, and so
// does everything when RGDS_PYTHON_RUNNER=1 or DATA/dev/python-runner exists: a way back on a handheld in seconds.
#include "common.hpp"
#include "launch.hpp"
#include "plan.hpp"
#include "supervisor.hpp"
#include "daemons.hpp"
#include "helpers.hpp"
#include "nearby.hpp"
#include "media.hpp"

using namespace rgds::run;

namespace {

struct Args {
    std::string action;
    LaunchArgs launch;
    bool json = false, prepare = false, fresh = false, rom_given = false;
    fs::path identity;
};

[[noreturn]] void usage(const std::string& message) {
    std::cerr << "usage: rgds-run {catalog,launch,plan} --app APP [--data DATA] [--core CORE] [--rom ROM]\n"
              << "rgds-run: error: " << message << std::endl;
    std::exit(2);
}

Args parse(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        auto value = [&](const std::string& name) -> std::string {
            auto at = arg.find('=');
            if (at != std::string::npos) {
                return arg.substr(at + 1);
            }
            if (i + 1 >= argc) {
                usage("argument " + name + ": expected one argument");
            }
            return argv[++i];
        };
        auto is = [&](const char* name) {
            return arg == name || starts_with(arg, std::string(name) + "=");
        };
        if (is("--app")) {
            a.launch.app = value("--app");
        } else if (is("--data")) {
            a.launch.data = value("--data");
        } else if (is("--core")) {
            a.launch.core = value("--core");
        } else if (is("--rom")) {
            a.launch.rom = value("--rom");
            a.rom_given = true;
        } else if (is("--display-handoff-fd")) {
            auto fd = parse_int(value("--display-handoff-fd"));
            if (!fd) {
                usage("argument --display-handoff-fd: invalid int value");
            }
            a.launch.handoff_fd = int(*fd);
        } else if (is("--identity")) {
            a.identity = value("--identity");
        } else if (arg == "--json") {
            a.json = true;
        } else if (arg == "--prepare") {
            a.prepare = true;
        } else if (arg == "--fresh") {
            a.fresh = true;
        } else if (!starts_with(arg, "-") && a.action.empty()) {
            a.action = arg;
        } else {
            usage("unrecognized arguments: " + arg);
        }
    }
    if (a.action != "catalog" && a.action != "launch" && a.action != "plan") {
        usage("argument action: invalid choice: '" + a.action + "' (choose from 'catalog', 'launch', 'plan')");
    }
    if (a.launch.app.empty()) {
        usage("the following arguments are required: --app");
    }
    if (!known_core(a.launch.core)) {
        usage("argument --core: invalid choice: '" + a.launch.core + "'");
    }
    return a;
}

// Hand the whole command to runtime/emulators.py, the same process (so the launcher's pid, fds and environment hold).
[[noreturn]] void python(const Args& a, char** argv, const std::string& why) {
    if (!why.empty()) {
        std::cerr << "rgds-run: " << why << "; runtime/emulators.py runs this one" << std::endl;
    }
    auto script = (a.launch.app / "runtime/emulators.py").string();
    std::vector<std::string> args = {"python3", script};
    for (int i = 1; argv[i]; i++) {
        args.push_back(argv[i]);
    }
    std::vector<char*> cargv;
    for (auto& s : args) {
        cargv.push_back(s.data());
    }
    cargv.push_back(nullptr);
    std::cout.flush();
    std::cerr.flush();
    ::execvp("python3", cargv.data());
    std::cerr << "rgds-run: python3: " << std::strerror(errno) << std::endl;
    std::_Exit(127);
}

// dsiware.Unreadable's words, which the launcher shows instead of "LAUNCH ERROR 1".
bool dsiware_refusal(const std::string& message) {
    return message == "DSiWare needs the DS and DSi BIOS files in the BIOS folder" ||
           message == "This .cia is encrypted: copy the decrypted DSiWare file instead" ||
           message == "This .cia is not a DSiWare file";
}

// emulators.launch_message: src/launcher/game_launch.hpp reads this file.
void launch_message(const fs::path& data, const std::string& message) {
    try {
        auto target = player_root(resolve(data)) / "emulators/rgds-play/launch-message.txt";
        make_dirs(target.parent_path());
        std::ofstream(target, std::ios::trunc) << message.substr(0, 90) << "\n";
    } catch (const std::exception&) {}
}

bool python_requested(const Args& a) {
    return getenv_opt("RGDS_PYTHON_RUNNER").value_or("") == "1" || path_exists(a.launch.data / "dev/python-runner");
}

int catalog(const Args& a) {
    Json j = Json::Object{};
    auto app = resolve(a.launch.app);
    for (auto& core : CORES()) {
        auto binary = find_binary(core, app);
        j[core] = binary ? binary->string() : std::string();
    }
    std::cout << json_dumps(j, false, 2) << std::endl;
    return 0;
}

int plan(const Args& a) {
    if (!a.rom_given) {
        usage("--rom is required for launch/plan");
    }
    auto app = resolve(a.launch.app), data = resolve(a.launch.data), rom = resolve(a.launch.rom);
    auto p = launch_plan(a.launch.core, app, data, rom, a.prepare,
                         a.identity.empty() ? fs::path() : resolve(a.identity), a.fresh);
    // As the Python dry run: never the inherited environment, unless --json asks for the whole plan (tests).
    std::cout << json_dumps(p.to_json(a.json), false, 2) << std::endl;
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    // Long-running and per-page helpers (phases 4 and 5): their own arguments, as their Python scripts take them.
    if (argc > 1 && std::string(argv[1]) == "nearby") {
        return rgds::run::nearby::main(argc, argv);
    }
    if (argc > 1 && std::string(argv[1]) == "media") {
        return rgds::run::media::dispatch(argc, argv);
    }
    if (argc > 1 && std::string(argv[1]) == "headphones") {
        return rgds::run::daemons::headphones();
    }
    if (argc > 1 && std::string(argv[1]) == "audio") {
        return rgds::run::daemons::audio(argc, argv);
    }
    if (argc > 1 && std::string(argv[1]) == "lid-state") {
        return rgds::run::daemons::lid_state(argc, argv);
    }
    if (auto r = rgds::run::helpers::main(argc, argv)) {
        return *r;
    }
    auto a = parse(argc, argv);
    if (a.action == "launch" && python_requested(a)) {
        python(a, argv, "");
    }
    try {
        if (a.action == "catalog") {
            return catalog(a);
        }
        if (a.action == "plan") {
            return plan(a);
        }
        if (!a.rom_given) {
            usage("--rom is required for launch/plan");
        }
        auto launch = a.launch;
        launch.app = resolve(launch.app);
        launch.data = resolve(launch.data);
        return run(launch);
    } catch (const Unsupported& why) {
        // Tests ask for no hand-over (RGDS_RUN_NO_FALLBACK=1), to know which implementation ran.
        if ((a.action == "plan" && a.json) || getenv_opt("RGDS_RUN_NO_FALLBACK").value_or("") == "1") {
            std::cerr << "rgds-run: unsupported: " << why.what() << std::endl;
            return 3;
        }
        python(a, argv, why.what());
    } catch (const OsError& error) {
        std::cerr << "RGDS emulator: " << error.what() << std::endl;
        return error.code == EROFS ? 78 : 1;
    } catch (const LaunchError& error) {
        std::cerr << "RGDS emulator: " << error.what() << std::endl;
        if (a.action == "launch" && dsiware_refusal(error.what())) {
            launch_message(a.launch.data, error.what());
        }
        return 1;
    } catch (const std::exception& error) {
        std::cerr << "RGDS emulator: " << error.what() << std::endl;
        return 1;
    }
}
