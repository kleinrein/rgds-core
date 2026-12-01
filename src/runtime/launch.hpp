#pragma once
// Running a game: runtime/emulators.py run/_run_games/_run_once and what they call (held_game, save_guard.protect,
// quick_resume, engine_log, direct_display, keep_last_frame, the display handoff). OWNER: launch agent.
#include "common.hpp"
#include "plan.hpp"
#include "supervisor.hpp"

namespace rgds::run {

struct LaunchArgs {
    std::string core = "rgds-experimental";
    fs::path app, data = "userdata", rom;
    int handoff_fd = -1;
};

// emulators.run: the session's exit code. Throws Unsupported before anything is touched when Python must do it.
int run(const LaunchArgs& args);

} // namespace rgds::run

#include "launch_impl.hpp"
