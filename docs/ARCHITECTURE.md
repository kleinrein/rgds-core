# Architecture

RG DS OS boots straight into a native launcher, which hands the panels to one game, app or port at a time. This is what runs, where the code is and what talks to what.

[Repository](#repository) · [Processes](#processes) · [Game runner](#game-runner) · [In-game menu](#in-game-menu) · [Engines](#engines) · [Settings files](#settings-files) · [Shaders](#shaders) · [First-run setup](#first-run-setup) · [Second card](#second-card)

## Repository

| Path | Holds |
| --- | --- |
| `src/launcher/` | The menu (`rgds-launcher`): C++ and SDL2, one translation unit (`main.cpp` plus headers) |
| `src/runtime/` | `rgds-run`, the C++ game runner and helpers |
| `src/platform/` | The in-engine bridge and shared device code |
| `src/pad/` | `rgds-pad`, which merges buttons, sticks and rumble into one pad |
| `src/music/` | The music engine |
| `play/` | RG DS Play, the player for non-DS systems ([guide](PLAY.md)) |
| `dscore/` | DSCore, the DS engine |
| `runtime/` | Python services and helpers shipped in the release |
| `os/buildroot/` | RG DS OS; `os/device-bench/` device benchmarks |
| `sdk/appkit/`, `apps/` | App drawing kit and built-in apps ([apps](APPS.md)) |
| `flasher/` | RG DS Flasher (Go) |
| `assets/`, `themes/` | Fonts, locales, shaders, palettes |
| `packaging/`, `tools/` | Release trust files; build, push and check scripts |
| `tests/` | Python and C++ tests; `tests/reference/` is the old Python runner |
| `vendor/` | Ignored; owner-supplied [engine payloads](DEVELOPMENT.md#engine-payloads) |

## Processes

```
init -> /usr/libexec/rgds/session -> rgds-launcher (menu)
                                       |-- helpers: rgds-run <name>, or runtime/*.py
                                       `-- rgds-run launch
                                             |-- engine, port or app (bridge preloaded)
                                             `-- rgds-launcher --game-menu (in-game menu)
```

- The root filesystem is read-only squashfs; games, saves and settings are on `/data`. The release is under `/usr/share/rgds/releases/`, named by `/usr/share/rgds/active`.
- `session` is respawned by init. It sets the SDL/KMSDRM environment, starts background jobs and runs the launcher on CPUs 0-2; CPU 3 is the emulation core.
- The launcher saves its state and starts `rgds-run launch` with a `--display-handoff-fd`. When the engine is ready, the launcher closes SDL and the engine takes the panels.
- After every game, app or port, and before each launcher start, `rgds-run display-recover` clears a stuck display controller.

## Game runner

`bin/rgds-run` starts every game, app and port and supervises it until it ends. It is built by `tools/build_runtime.py` with no SDL; packaging fails without it.

| Command | Does |
| --- | --- |
| `launch --app APP --data DATA --core CORE --rom ROM` | Run a game, app or port |
| `plan ... [--json]` | Print the launch plan without launching |
| `catalog --app APP` | List engines |
| `media`, `screenshots` | Media player runner; Album and screenshots |
| `device`, `files`, `microphone`, `artwork index`, `system` | Launcher page helpers |
| `audio sync\|set`, `lid-state` | Used by OS scripts |
| `nearby`, `headphones` | Resident helpers |

- A helper takes exactly its Python script's arguments and execs the script for anything it does not do. Where a release has no `rgds-run`, the launcher runs the script (`src/launcher/runtime_helper.hpp`).
- Python still does network, TLS and archive work: artwork, store, OTA, sharing, achievements, PortMaster setup, imports.
- `runtime/emulators.py` still holds the Python launch plans. Tests compare them, and `tests/reference/game_runner.py`, with `rgds-run`, so a launch-path change lands in both (`tests/test_rgds_run_*.py`).
- The launcher passes `RGDS_FORCE_AUTOLOAD`, `RGDS_START_FRESH`, `RGDS_GAME_TITLE` and `RGDS_RESUME_NOTE` in the environment.
- Runner and engines exchange files in `userdata/session/` (`core.json`, `emulator.control*`, `game-menu.*`, overlay and frame statistics).
- The runner trusts a release inside the read-only image without rehashing it on each launch.

## In-game menu

The runner owns the menu process and both hardware menu keys.

- By default it pauses the engine and runs `rgds-launcher --game-menu` in its own windows. A live background through shared canvases is opt-in.
- If the menu draws nothing in time (5 s; 3 s for the live overlay), the game is restored.
- The bridge (`src/platform/emulator_bridge.cpp`, preloaded into engines) filters Guide/Home before the engine sees them and drops queued menu input on resume.
- A checkpoint save waits for a changed, stable engine slot and flushes its own copy before replacing the old one. A failed save keeps the old one and offers retry, resume or leave without saving.
- DSCore's load reply acknowledges dispatch only, not restored progress.

## Engines

DSCore (ID `rgds-experimental`) is the only DS engine, a fork of DSperate at a pinned commit (`dscore/FORK.md`, [renderer](RGDS_VULKAN.md)). Nothing builds or ships DSperate itself.

- Engine IDs 0-3 (DraStic, DSperate, NNDDSS, melonDS) are retired. Their slots stay because settings store the index; a saved choice of one falls back to DSCore.
- `tools/engine_toolchain.py` holds the shared cross-build pieces for DSCore, its Vulkan renderer and RG DS Play.

## Settings files

All are under `userdata/` (on the host preview, `build/dev/`).

| File | Holds |
| --- | --- |
| `preferences.ini` | Base appearance, default engine |
| `ui.ini` | Later choices: language, filters, views, layout, zoom (older builds can still read `preferences.ini`) |
| `system.ini` | Timezone, `dst`, `time_format` |
| `library/<key>/game.ini` | Per-game overrides and favourite |
| `setup.ini`, `ds.ini`, `boot.ini` | Setup progress, DS name (`nickname`), start-up screen |

## Shaders

- `assets/shaders/catalog.tsv` holds versioned IDs; 0, 1 and 2 are Off, Sharp and LCD. The launcher and the Python adapters both read it.
- Original effects are in `assets/shaders/`, community presets in `vendor/engines/shaders/`. All engines use the shared SDL/GLES shader path.
- Effects that draw pixel structure use the source's own pixel grid, anti-aliased from `u_target_size`, and fade out below 2x. That keeps them right at 2.5x (RG DS) and 4x (Plus).
- A library choice applies at launch; an in-game choice updates the running renderer.

## First-run setup

`src/launcher/welcome_screen.hpp` is the wizard on a new card; Settings > System > Run setup again opens it. Steps: language, colour, name, Home, DS or all systems, time, Wi-Fi, adding games, tips.

- **When:** the session passes `--first-run`, and setup runs unless `userdata/setup.ini` says `done=1`. With no `setup.ini`, any of `preferences.ini`, `ui.ini`, `system.ini`, `pictochat.ini`, `ds.ini` or `device/status.ini` marks the card as used: `done=1` is written and setup never appears. `library/` does not count.
- **Saving:** choices go to the normal settings files at once. `setup.ini` keeps `step=N`, so a power cut or Use as USB drive returns to the same step.
- **Input:** `welcome_items()` lists the rectangles for D-pad and touch. Timezone, Wi-Fi and the name keyboard are the normal pages, returning through `welcome_detour`.
- **Name:** `ds.ini` `nickname` is the handheld's DS name (a game's own DS nickname wins) and PictoChat's profile name.
- **Testing:** `tests/test_welcome_ui.py`; put `step=N` in `setup.ini` and run `--preview --boot-startup --first-run --data <folder>`.

### Bring over

Imports from BananaOS, Anbernic's stock system (RG DS and Plus) or ROCKNIX (`runtime/migrate.py`). The step appears only if `device_services import-scan` finds something.

| Source | Where |
| --- | --- |
| Flasher bundle | `/data/rgds/import/flasher.tar.gz`, copied by `usr/libexec/rgds/handoff` on first boot |
| Old card | Second slot or USB reader (never this card or eMMC), read-only, ext4 with `noload` |
| Folder | `/data/import` |

- `import-apply` brings saves, play time (`stats.ini`), favourites (`game.ini`) and missing BIOS files first, then games. It never replaces an existing save, state or game.
- `import-games` copies games, or moves them from `/data/import`. A bundle that won't unpack is renamed `.bad`. Play time is added once per source (`import/done.ini`).
- States come over only as resume states, and only where the old system ran the same libretro core (BananaOS's FCEUmm, Snes9x, PicoDrive, PCSX-ReARMed, Mupen64Plus-Next). DS states never do.
- Stock layout: games in `Roms/<SYS>` (`STOCK_FOLDERS`), RetroArch saves in `saves_RA/Roms/<system>/`, standalone saves in `save/Roms/<system>/`, DraStic DS saves in `deep/drastic*/backup/*.dsv` on the vendor partition. Stock play time, favourites and states are not imported.
- A stock games card already mounted in the Plus's second slot is read in place; its games stay on it.
- Preview scans only with `RGDS_IMPORT_PREVIEW=1`; `RGDS_IMPORT_ROMS`, `_BIOS`, `_WORK` and `_FOLDER` move its folders. Tests: `tests/test_migrate.py`, `tests/test_welcome_ui.py`.
- Not yet tried with a real ROCKNIX card or real stock saves.

## Second card

On the RG DS Plus (which boots only from TF1), an exFAT or FAT32 card in TF2 is a second games library while it is in. Games launch from the card; nothing is copied.

### Mounting

`usr/libexec/rgds/games-card` mounts it read-write at `/media/tf2` and writes `/run/rgds/games-card.ini` (`point`, `device`, `fs`, `id` = card CID, `label`).

- rcS runs `games-card boot` before the launcher, then `games-card watch`, which polls every 2 s. rcK runs `games-card stop`.
- It never touches the boot card (`/run/rgds/disk`), the eMMC or a disk mounted elsewhere; with the boot card unknown it mounts nothing.
- It uses the largest exFAT or FAT partition, skipping RG DS OS boot and root slots. A card that won't mount gets one `fsck.exfat -p` from `watch`, then waits until pulled.
- A pulled card is unmounted and the state file removed. A swapped card is recognised by its CID.
- Settings > System > Device information shows a **Second card** row; A ejects (`device_services games-card-eject`).
- Sleep leaves it mounted; the power script's `sync` flushes it.

### Library

- The session exports `RGDS_GAMES_CARD_STATE` (`--games-card FILE` in tests). `apply_games_card()` (`library_boot.hpp`) runs before each scan; `watch_games` compares the state file every 4 s.
- Folders are `roms/<system>` or stock `Roms/<SYS>` (roms folder matched in any case). `NDS` joins the DS roots; other known names join if the session has that shelf.
- Folder names are mapped in both `games_folder` (`src/launcher/model.hpp`) and `FOLDER_SYSTEMS` (`runtime/play_options.py`). Stock `Roms/PICO` is PICO-8, `roms/pico` is the Sega Pico (told apart by the `Roms` spelling).
- Saves, resume states, play time and favourites stay in userdata on TF1, keyed by system and file name or game path. Nothing is pruned when the card leaves.
- Files lists the card as a place. Deleting there is permanent, since the trash is on the system card.

Tests: `tests/test_games_card.py`, `test_games_card_library.py`, `test_games_card_ui.py` and `--self-test`. Not yet run on a Plus: hot-plug timing, the CID check after deep sleep, scan time for a large stock card.
