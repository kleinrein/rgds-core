#pragma once
// The in-game supervisor: runtime/game_menu.py (GameMenu, MenuInput) and what it needs (controls' shortcuts and
// evdev sources, lid_sleep, idle_watch, game_clocks, audio.VolumeWatch, shared_audio). OWNER: supervisor agent.
#include "common.hpp"

namespace rgds::run {

// game_menu.SwitchGame: the game switcher chose another game; the runner starts it next.
struct SwitchGame {
    std::string core;
    fs::path rom;
};

// game_menu.MenuInput: the Home/menu keys and the speed chord, read from evdev while a game runs.
class MenuInput;
// audio.VolumeWatch: the volume keys while a game runs.
class VolumeWatch;

// game_menu.GameMenu. port_runner.PortMenu (phase 2) derives from it, so what it overrides is virtual.
class GameMenu;

} // namespace rgds::run

#include "supervisor_impl.hpp"
