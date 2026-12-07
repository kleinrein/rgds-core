# Pocket Native on the RG DS

[Pocket Native](https://github.com/whovian64/pocket-native) (MIT, Rust, 0.6.6) is a fork of Zakuro that plays 3DS
games recompiled ahead of time to ARM64: the owner rebuilds each game from their own dump with Pocket Native's kit
(Windows/Linux PC) or its Android app, and the handheld runs the result (`title.so`) inside a small engine with the
3DS's services, a GLES 3.1 renderer and a handheld frontend. We ship the engine and integrate it into the 3DS shelf;
we ship no game, no build and no shader list.

Status 2026-11-30: built, running on RG DS OS on the RG DS (both panels, bottom touch, our pad), wired into the launch
path and the shared game menu (menu and Home tried on hardware), measured against Tanuki3DS with Mario Kart 7. Uncommitted, not in an image, not
played by hand by the owner. Tool notes: [tools/pocket_native/README.md](../tools/pocket_native/README.md).

## Decision

**The 3DS shelf keeps Tanuki3DS as its engine. A game the owner has built with Pocket Native plays that build;
Game options > 3DS engine lets each game pick Tanuki3DS again (Default / Tanuki3DS / Pocket Native).**

- No existing launch changes: a game with no build launches on Tanuki3DS exactly as before. A game only moves to
  Pocket Native when the owner copies its build onto the card. Default prefers the build: the owner's choice,
  2026-11-30 ("if it has the pocketnative build that makes sense").
- Saves are separate. Tanuki3DS keeps its saves in `emulators/rgds-play/3ds/...`, Pocket Native in
  `emulators/pocket-native/<title id>/` (per profile). Switching a game's engine does not carry its progress across.
  Copying a save between the two is possible later (both store the 3DS's own save data), not built.
- No checkpoints: Pocket Native has no save states, so its games are treated like Flash/ScummVM in the game menu
  (`RGDS_NO_CHECKPOINTS`): no Save/Load/Rewind tiles, "Save from the game's own menu", Home quits the game (games
  save themselves; the engine flushes on quit).

## Where builds go (documented for the owner)

Copy the kit's output folder `Pocket Native` into the 3DS games folder as it is:

```
roms/3ds/Mario Kart 7.cci                                                 the game on the shelf (unchanged)
roms/3ds/Pocket Native/pocket-native/games/0004000000030700/title.so      the kit's build of it
```

Also found: `roms/3ds/pocket-native/games/<title id>/` and `roms/3ds/games/<title id>/`, and the same one folder up
(a game in a subfolder). A build is matched by title id: a card's media id at 0x108 (NCSD) or a program's id at
0x118 (NCCH). The kit's own copy of the game (`games/<id>/game.3ds`, 0.7 GB for MK7) is never used and may be
deleted; the shelf skips every build folder, so it is never listed twice. The kit's launcher scripts (`*.sh`) and
its `pocket-native` program in that folder are ignored: our engine runs the build. Any kit 0.6.6 build works; a
build from a different kit version may not match our engine (recompiler ABI), rebuild it with the matching kit.

## What is built

| Part | Files |
|---|---|
| Engine fork, branch `rgds` (upstream 0.6.6 + one module) | `~/dev/pocket-native-rgds/frontend/src/rgds.rs`, hook in `frontend/src/lib.rs` |
| Build and stage | `tools/pocket_native/build.sh`, `stage_engine.py`, `power.sh`, `README.md` |
| Image | `tools/own_os_build.py` `stage_pocket_native`: `/usr/share/rgds/engines/pocket-native` when staged (optional) |
| Launch plan | `runtime/pocket_native.py`; `emulators.launch_plan` tries it for 3DS games before Tanuki3DS |
| Game menu | `game_menu.keeps_no_checkpoints` honours `RGDS_NO_CHECKPOINTS`; `main.cpp` hides the tiles |
| Launcher | `src/launcher/pocket_native.hpp`; Game options' 3DS engine row (`game_options.hpp` `engine_3ds`, `game_preferences.hpp`, `settings_screen.hpp`, `input_handling.hpp`); `model.hpp` skips build folders |
| Tests | `tests/test_pocket_native.py` (runtime, staging, launcher via `tests/pocket_native_test.cpp`); fork unit tests in `rgds.rs`, cross-built and run on the handheld |

### The engine on RG DS OS

Upstream's frontend already ran unmodified: it opens `/dev/dri/card0`, finds DSI-2 on top and DSI-1 under it
(the same as our port runner's leases), draws one 640x960 GBM surface stacked over both panels with the system Mesa
(Panfrost, GLES 3.1, Mesa 25.0.7), reads `retrogame_joypad` (our `rgds-pad`) as Anbernic's RK3566 numbering, and both
Goodix touch screens, `fe5e0000.i2c` as the bottom one (the plan passes `ZAKURO_TOUCH_BOTTOM` from `RGDS_TOUCH_DEV`
for the Plus). It needs no DRM lease: like Tanuki3DS it runs while the launcher has let go of the display. Engine
size: 5 MB stripped (Tanuki3DS with its Mesa: 45 MB); the OS update cap of 512 MiB is no concern.

The fork's `rgds.rs` speaks the shared game menu, as Tanuki3DS's `rgds_bridge.c` does:

- `RGDS_CONTROL_FILE`: quit / quit-discard / save-quit / park end the game; save and load answer failed.
- `.blocked`: the game holds still; the menu's picture (`RGDS_OVERLAY_FILE`, two 640x480 premultiplied panels)
  is drawn over both panels through Pocket Native's own overlay path, then acknowledged.
- `.capture`: both 3DS screens as BMPs for the menu's backdrop and the album (the screens at render size, not the
  panels with their layout).

The plan sets (`pocket_native.native_plan`): saves and settings per profile in
`emulators/pocket-native/<title id>`, the GPU's built programs per handheld in `userdata/cache/pocket-native`
(XDG cache: Pocket Native's program binaries and Mesa's cache; /root is RAM on RG DS OS), `POCKET_NATIVE_POWER` to a
script that changes nothing (our power modes and game clocks decide), the build folder as working directory (its
`sysdata`: the system font and Mii parts the kit made).

Pocket Native's own menu (L3 + R2) stays: layout, frame cap, per-game advanced settings, button mapping. Its Power
row does nothing here. Its Reset exits with code 3, which our launch treats as quitting to Home.

## Measurements (RG DS, RG DS OS 0.9.2, Mario Kart 7 EUR)

Same day (2026-11-30), same route (the Tanuki heat runs' `input-mk7-long.txt`: A every 100 frames from boot, which
plays a 50cc Grand Prix), same clocks (Performance as shipped: CPU 1992 MHz fixed, GPU 800 MHz, trips 80/85 C), each
started at about 51 C, 10 minutes, on the charger. Pocket Native's frame cap set to 60 for the run (its handheld
default is 30). Scripts: `/data/rgds/pn-test/pn-heat.sh` and `tk-heat.sh` on the handheld.

| | Pocket Native 0.6.5 (fork) | Tanuki3DS (installed, 17cb6e9a) |
|---|---|---|
| Frame rate in races | 56.8 fps, steady (284 pictures per 5 s), speed 100-106% | 60-62 fps |
| Frame rate, whole run | 55.6 fps average; 16-20 fps for ~10 s on three load/result screens | 60.6 fps average; lowest 5 s 45 fps, five windows under 55 |
| Temperature at 1 / 2 / 5 min | 61.7 / 66.9 / 66.9 C | 63.9 / 65.6 / 72.8 C |
| Peak, end | 70.0, 69.4 C | 73.9, 73.3 C |
| Throttling | none | none |
| CPU time, busy threads | about 1.3 cores (game 43%, GL 47%, GPU thread 36%) | about 1.6 cores |
| First start | 583 s building 1590 programs with the kit's precache (once); later starts a few seconds | shader lists warm from earlier play |
| Engine size | 5 MB | 45 MB with its Mesa |

So on this game Pocket Native runs about 4 C cooler on a fifth less CPU, at 57 fps against Tanuki's 60: not a speed
win on the RK3568 for MK7, which Tanuki already runs at full speed. Its case is games Tanuki cannot hold, lighter
heat over a long session, and the frame cap (30) for battery. Pokemon Alpha Sapphire, the other game named for the
comparison, is not on this handheld; Super Mario 3D Land, Ocarina of Time 3D and Smash are, and are the next to try.
Battery draw is not compared: both runs were on the charger (charge current 467 vs 516 mA, not a load measurement).
On 2026-11-20 the same Tanuki run peaked at 68.1 C, so today's room was warmer for both.

## Unresolved

- **First start is long**: with the kit's Precache shaders, MK7 built 1590 GPU programs before the game, 583 s (9.7 min)
  with a progress screen, once per handheld (and after a Mesa change). Without precache the game stutters instead.
  The cache for MK7 is 235 MB on /data (200 MB program binaries, 35 MB Mesa). Neither may ship (game-derived).
- **Frame cap**: Pocket Native caps handhelds at 30 fps by default, per game in its own menu. Tanuki3DS runs MK7 at
  60. Not yet set from our side; candidates: 60 for games that hold it, or a row in our menu.
- **Our in-game menu on hardware**: run through the real launch path on a userdata copy (2026-11-30): MK7 started
  from its shelf entry on the build, the menu came up in 337 ms (capture 71 ms) with both screens captured, the
  engine acknowledged the menu picture, Home sent quit-discard and the engine quit (exit 0), playtime recorded.
  Not seen by eye (no panel capture on this unit), and the 3DS engine row and the hidden save tiles need a
  launcher build on the handheld.
- **Screenshots** are the 3DS screens without our layout or frames; shaders/frames from our Graphics page do not apply
  (Pocket Native has its own layouts).
- **Playtime, Recents, Home, switcher, power modes** come from the launch path unchanged (emulators.py records them
  for any engine); seen in the launch-path run, not yet in the owner's hands.
- **Kit version coupling**: a build must come from the kit version our engine is built from (0.6.6 since 2026-12-06). An engine update
  means the owner rebuilds games (the kit's Rebuild all games, from its kept copies). No version check yet: a check of
  the library's `RECOMP_ABI` against the engine's would give a clear message instead of a crash.
- **RG DS Plus**: not run. The panels are 1024x768; Pocket Native lays out for that size (listed upstream for
  BananaOS/ROCKNIX), and our overlay is drawn stretched over each panel.
- **Fork home**: `kleinrein/pocket-native-rgds` does not exist yet; build.sh expects it. The owner creates and pushes.
