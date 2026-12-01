#pragma once
// Launch plans: runtime/emulators.py launch_plan/resolve_rom and what they call (emulator_profiles, play_options,
// shaders, integration, controls paths, dsiware, achievements sign-in, audio capture device). OWNER: plan agent.
#include "common.hpp"

namespace rgds::run {

// emulators.resolve_rom for the cores rgds-run plays. Throws Unsupported for what it leaves to Python.
fs::path resolve_rom(const fs::path& rom, const fs::path& data, const std::string& core);

// emulators.launch_plan. identity: the ROM the launcher named (empty = rom). Throws LaunchError (ValueError),
// ProfileError, OsError, or Unsupported (the launch goes to runtime/emulators.py unchanged).
Plan launch_plan(const std::string& core, const fs::path& app, const fs::path& data, const fs::path& rom, bool prepare,
                 const fs::path& identity = {}, bool fresh_start = false);

// play_options.engine_for: DSCore for DS games, RG DS Play for the rest.
std::string engine_for(const fs::path& rom, const std::string& core);
// emulator_profiles.game_options(player, rom)['core'] (-1 = the default engine).
int game_options_core(const fs::path& player, const fs::path& rom);
// emulators.find_binary
std::optional<fs::path> find_binary(const std::string& core, const fs::path& app);

} // namespace rgds::run

#include "plan_impl.hpp"
