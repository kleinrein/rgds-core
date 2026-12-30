# Development

How to build, preview, deploy and test RG DS Core. See [architecture](ARCHITECTURE.md) for how it fits together and [interface rules](UI.md) before changing screens.

[Setup](#setup) · [Build](#build) · [Host preview](#host-preview) · [Device loop](#device-loop) · [Tests](#tests) · [Format and lint](#format-and-lint) · [Crash reports](#crash-reports) · [Saves](#saves)

## Setup

| Task | Needs |
| --- | --- |
| Host preview | Python 3.9+, a C++17 compiler, SDL2 development files (`sdl2-config`) |
| Device launcher, runtime, bridge | Zig 0.13 |
| Engines | CMake, Ninja |
| Card image | The Lima ARM64 builder in `.cache/linux-builder/` |
| Regenerating fonts or previews | Pillow 13+ and fontTools; host EGL/GLES2 for shader previews |
| Signing updates | OpenSSL 3 |

Fonts and shader previews are checked in, so ordinary builds need none of the regeneration tools.

### Engine payloads

Packaging needs an ignored `vendor/engines/` bundle. Import it once from a system payload you own (it contains `bin/dsperate` and community `shaders/`):

```bash
python3 tools/provision_engines.py --source /path/to/owner-supplied/system
```

- The importer keeps notices and verifies an exact inventory.
- Do not fetch unspecified proprietary payloads. Provisioning does not settle redistribution rights ([third-party provenance](../THIRD_PARTY.md)).
- The supplied DSperate binary is not shipped; DSCore is built from source.

## Build

| Command | Result |
| --- | --- |
| `make build-host`, `make build-device` | Launcher and `rgds-run` in `build/host` or `build/device` |
| `make build-rgds-vulkan` | DSCore and its Vulkan renderer |
| `python3 tools/engine_toolchain.py --fetch` | SDL link SDK for the device builds (once) |
| `python3 tools/build_play.py device --fetch` | RG DS Play (`host` for the Mac) |
| `make package` | The release inside the image |
| `make image` | RG DS OS card image (Buildroot in the Lima VM) |
| `make release` | Card image, signed update and feed in `dist/release-os/`; uploads nothing |

- `make package` does not build RG DS Play; build it first.
- Builds record pinned commits, patched source, toolchain inputs and hashes. Packaging rejects stale or changed outputs.
- `tools/build.py` skips an unchanged launcher. `RGDS_REBUILD=1` forces the launcher and DS engine compiles.
- Publishing is covered in [releases and updates](OTA.md).

## Host preview

```bash
make dev
```

Keep it running while you edit. It uses the device's renderer, with both panels stacked in one window.

| Change | Result |
| --- | --- |
| Save `themes/default/light.ini` or `dark.ini` | The palette reloads in place; selection is kept |
| Save a `.cpp` / `.hpp` under `src/` | The launcher rebuilds and the preview restarts where it was |
| Compile error or invalid theme colour | The current preview stays; fix and save again |
| Escape or B | One level back; from the library it closes. Ctrl+C ends the watcher |

```bash
make dev THEME=themes/default/dark.ini
python3 tools/dev.py --rom-dir /path/to/your/NDS --theme themes/default/light.ini
make preview        # one-off preview, no watcher
make settings       # opens in Settings
make game-menu      # the in-game menu, with simulated save and load
```

- Keys: S opens Settings, N the Control Center, Q and E act as L2 and R2.
- The preview never starts an emulator or a Wi-Fi share. Its data is in `build/dev/`.
- A theme file holds the palette and `mode=light|dark`. A saved colour mode wins over `THEME`, so pick the matching mode in Settings.
- `RGDS_PREVIEW_SCALE=1.6` opens at the RG DS Plus size, also for `--screenshot`.
- In `--input-script` files, a `key` without a matching `key-up` is a tap. Two `finger-*` ids make a pinch.

### Regenerating assets

- Fonts: `tools/bake_font.py`, see [languages](I18N.md).
- Shader previews: `tools/build_shader_previews.py` (`--shader-dir` selects another community pack). Run it when the shader pipeline changes; preview manifests are bound to the pipeline source.

## Device loop

The handheld runs RG DS OS from its own card (`tools/own_os_card.py` flashes a spare one). Join Wi-Fi in Settings and SSH in as `root@rgds.local`. Authentication is by key: put `rgds-setup/authorized_keys` on the card's boot partition before the first boot.

```bash
make image          # full build
make push           # image into the inactive slot, on trial, then restart
make quick-push     # launcher and root filesystem only, then push
make ssh
make shot           # both panels as one PNG in build/shots/
```

- `make quick-push` is the fast loop for launcher and runtime changes. It deletes the cached card images, so run `make image` before `make release` or after engine changes.
- `own_os_build.py` takes the launcher from `build/device` (and refuses one older than the tree), and runtime, themes and assets from the checkout.
- A push arms the same boot trial as an over-the-air update ([OTA](OTA.md)), so a broken one falls back. Games and saves stay on the data partition.
- Logs are in `/data/rgds/logs` and `/run/rgds/messages`; boot marks in `/run/rgds/boot-times`.

### USB cable

The USB-C port is a network card (CDC NCM, no driver on macOS, Linux or Windows 10+). The handheld is `10.55.0.1`; the computer gets an address but no route.

- `make push`, `shot` and `ssh` use the cable when it answers, else `rgds.local`. `DEVICE=` overrides.
- File sharing also works over the cable without Wi-Fi: `smb://10.55.0.1`.
- Settings > Connectivity > USB data transfer turns it off across boots (`/data/rgds/usb-off`); charging still works.
- Use as USB drive (same page) unmounts `/data` and hands the partition to the computer. Eject, pull the cable or press A to get it back; SSH stays up.

### Hand-running on the handheld

- Init respawns the menu when it exits (`killall rgds-launcher` restarts it).
- To keep it down, bind-mount an executable copy of `/usr/libexec/rgds/session` that waits instead.
- The launcher opens input devices at start, so create a virtual uinput keyboard first.
- BusyBox `pgrep -f` matches its own SSH command; anchor the pattern or read `/proc/*/cmdline`.
- Mute in Settings > Sound before launching for a quiet test.

### Screenshots and measuring

`make shot` runs `tools/device_shot.py`; while a game runs it captures through the bridge. Options go in `SHOT_ARGS`, for example `--style float|device|plus|plain`, `--layout stack|side`, `--scale`, `--raw`, `--copy`, and `--from TOP.bmp BOTTOM.bmp` to restyle saved panels.

| Tool | Use |
| --- | --- |
| `userdata/session/capture-request` | The launcher writes `ui-snapshot-{top,bottom}.bmp` for its next frame |
| `tools/scanout.c` | What the panels actually show (a capture request draws a fresh frame instead) |
| `RGDS_FRAME_LOG=FILE` | One line a second: frame time by stage, frame gaps, draw calls, texture uploads |
| `RGDS_BENCH_OFF=sound,haptics,rowtext,rows,slivers` | Leaves parts out to find what a frame pays for |
| `os/device-bench/` | Device benchmarks (`ccbench.py` for the Control Center) |

Frame-rate methods are in [performance](PERFORMANCE.md).

## Tests

```bash
make test                               # build, all tests, self-test, one preview frame
python3 tools/test.py music ota         # modules whose name matches
python3 tools/test.py --ci --built      # what CI runs, after tools/build.py host
PYTHONDONTWRITEBYTECODE=1 PYTHONPATH=tests:runtime python3 -m unittest test_game_menu
```

- `tools/test.py` runs the test classes in separate processes with `SDL_AUDIODRIVER=dummy`. Failure logs go to `build/test-logs/`.
- UI tests drive real SDL input with temporary data and skip without the host launcher.
- A long class is dealt out over several processes (about 30 s each, from the last run's timings), so tests of one class must not depend on each other.
- `--until-idle` ends a scripted preview once the script is done and nothing has moved, loaded or waited for half a second; `--seconds` is then the limit. Leave it out of a test that proves something over time, such as "at most N frames in two seconds".
- `tools/build_apps.py` notes the files each app was compiled from (`build/apps/<target>/.<id>.inputs`), so only a header an app includes rebuilds it.
- `--ci --built` runs all modules except the slow PortMaster assembly test and, when the shader pack is absent, the modules that require it.
- `test_shader_pixels` needs a real EGL/GLES (Mesa or the Android emulator's SwiftShader).
- `tools/benchmark_runtime_idle.py --output build/runtime-overhead.json` measures runtime overhead on the host.
- The GPU renderer has its own [raster rules test](RASTER_RULES.md).

CI (`.github/workflows/ci.yml`, on main and develop) has a `check` job (Python syntax, host launcher, tests, flasher) and a `style` job (format and lint).

## Format and lint

```bash
make format                             # rewrite in place
make format-check                       # list files that need it
python3 tools/format.py --changed       # only files changed against HEAD
make lint                               # fail on warnings not in the baseline
make lint-baseline                      # shrink the baseline after fixing some
python3 tools/lint.py --all src/        # every warning, baselined too
python3 tools/lint.py --deep            # adds the clang static analyzer (slow)
```

- Python uses yapf (`.style.yapf`), C and C++ clang-format (`.clang-format`; DSCore keeps a two-space indent), both at 120 columns.
- Braces on every `if`, `else`, `for`, `while` and `do`, each `case` on its own line, blank lines between top-level definitions. One-line functions only inside a class.
- Versions are pinned in `requirements-format.txt` and installed to `.cache/format-tools`. Vendored and generated files are listed in `.clang-format-ignore` and `.yapfignore`.
- Formatting under `dscore/` changes the fork's source hash: rebuild the engines before packaging.
- Don't reformat or move byte-pinned build drivers or `src/platform/game_shader.hpp` without checking their build records.
- `make lint` runs clang-tidy over our C/C++ (not DSCore). Known warnings are in `tools/lint_baseline.tsv`.

## Crash reports

A launcher crash writes `userdata/logs/crashes.log` (signal, frames, memory map, screen, game count). Save device report (on the Updates page in Settings) bundles the logs into `userdata/support/report-*.tar.gz`; network names and addresses are removed, ROM file names are not.

```bash
tools/symbolize_crash.py crashes.log
```

`tools/build.py device` keeps symbols in `dist/symbols/` by build id (needs `llvm-objcopy`: `brew install llvm`). `dist/` is not in git, so keep the folder for every build given to testers.

| Where | Holds |
| --- | --- |
| `rgds/logs/launcher.log` | Ends in the exit status, plus `dmesg` after a failure; five runs kept |
| `rgds/logs/pstore/` | Kernel panic records (the handheld restarts after 5 s) |
| `rgds/logs/messages.txt`, `dmesg.txt` | Written every minute while logging and at shutdown; `*.prev.txt` is the previous boot |

A hard freeze loses at most the last minute; a power-off records nothing. Memory is backed by 512 MiB of zram swap (off with `rgds/zram-off`); a non-zero `Used` in `/proc/swaps` after a crash means memory was tight.

## Saves

A game's own save must survive every update, engine rebuild and test run. Where saves live is in [saves](SAVES.md).

- An OS update writes only a root slot and its boot files. The data partition is formatted only while labelled `rgds-new`, on first boot.
- DSCore and RG DS Play fsync the file and folder around the save's rename.
- A DS game with no DSCore save takes the newest one beside the ROM or from a retired engine's folder; the old file stays.
- A resume point older than the `.sav` is skipped and overwritten on quit, so anything that rewrites a `.sav` costs the player their place.
- Test runs never use a player's `userdata`: pass `--data` a copy, as `os/device-bench/real_trial.sh` does.

### Save history

`runtime/save_guard.py` copies a game's saves before each launch to `userdata/save-history/<game key>/<time>` (10 copies; 3DS and PSP share `3ds` and `psp` folders). The resume point goes to `<game key>/resume` (2 copies, plus `before-<build>` for the last 4 updates).

```bash
python3 save_guard.py <userdata>                    # list copies
python3 save_guard.py <userdata> restore <copy>     # restore, keeping what it replaces
```

### Resume points across updates

| Engine | Rule |
| --- | --- |
| DS | Never raise `OLDEST_READABLE_VERSION` in an update; add fields with `more()`. `DS_STATE_FORMATS` in `runtime/emulators.py` must match |
| Libretro systems | Keep a core's pin unless its old states are known to load after the bump |
| 3DS | Fields are stored by name (`src/savestate.c` in the fork). Run `tools/tanuki3ds/state-check.sh` with the previous engine, then `state-diff.py` |

`tools/resume_check.py` loads a resume point from every earlier release (`tests/resume-fixtures/ds`) in the new DS engine and adds this one. `tools/own_os_release.py` stops if one fails.
