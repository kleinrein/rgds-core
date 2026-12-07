# Code cleanup and architecture plan

Started 2026-12-01 from an outside review of `develop`, checked against the tree the same day. Nothing below is done yet unless it says so.

## Where the tree stands

What the review got right, measured today:

- **The launcher is one translation unit.** `src/launcher/` is 135 `.hpp` files and one `main.cpp` (4,741 lines). `main.cpp` holds 85 helper includes, the `class App` declaration (lines 226 to about 4,380, with every data member) and then about 50 "part" headers of out-of-line `App::` bodies. `tools/build.py` compiles that one file with `-O3 -flto`: about 3 minutes, single-threaded, and any edit to any header rebuilds all of it.
- **The new C++ runtime repeats the pattern.** `src/runtime/` (rgds-run, about 18.7k lines, untracked) is `run_main.cpp` plus 30 headers, several of them `*_impl.hpp`.
- **Big files**: `emulator_bridge.cpp` 2,443, `input_handling.hpp` 2,353, `control_center_screen.hpp` 2,120, `profiles_screen.hpp` 2,049, `supervisor_impl.hpp` 1,709; Python `beam.py` 1,678, `game_menu.py` 1,571, `emulators.py` 1,491.
- **Two runtimes.** rgds-run shipped in image os9e1d2942 on both handhelds; the Python path (`emulators.py launch`, `game_menu.py`, `nearby.py`) was a fallback behind `RGDS_PYTHON_RUNNER=1` until 2026-12-02 (see below: it is now only a test reference in `tests/reference/`).
- **Mirrored tables.** `model.hpp` `systems()`, `runtime/play_options.py` `FOLDER_SYSTEMS`/`FOLDER_EXTENSIONS` and `play/src/ui/frame_styles.hpp` (and now `src/runtime/plan_options.hpp`) must agree by hand.
- **Red checks.** Format check and lint run in CI (`style` job), but 55 files are off-format (mostly new rgds-run and app-store work), so CI is red. `tools/test.py` leaves out 4 `KNOWN_RED` and 7 `NEEDS_BUILD` modules; `test_ota_ui` fails on stale settings indices. No CI job builds C++.
- **Layout.** 79 scripts flat in `tools/`; 21 `*_PLAN.md` beside the user docs in `docs/`; `sheet.png`, `reports/`, `research_notes/` at the root.

What the review missed or got wrong: formatting and lint are already wired into CI (`style` job, 2026-12-01); the Python services it calls "too big" are partly being replaced by rgds-run, so splitting `game_menu.py` or `emulators.py` now would be wasted work.

## Rules for every step

- Several sessions edit this tree. Before touching a shared file (main.cpp, input_handling.hpp, build.py), ask live sessions to stay out and wait for replies; apply moves with a script that asserts the file did not change between read and write.
- Moves are whitespace-identical: no behaviour changes in the same step as a move. Check bodies match before and after.
- Each step ends with `tools/build.py host`, `--self-test`, the affected UI tests, and `make format-check` / `make lint` clean for the touched files.
- Byte-pinned build drivers (`recipe_sha256`, `driver_sha256`, ...) and `game_shader.hpp` (`pipeline_sha256`) are not reformatted or moved without checking their build records first.
- The owner commits. Each phase ends as a set of working-tree changes with a list of touched files.

## Phase 0: a green baseline

1. `make format` on the files the check lists, leaving out byte-pinned drivers; owner commits it alone so later diffs stay readable.
2. Fix `test_ota_ui` (settings indices after the regroup) and the 4 `KNOWN_RED` modules, or delete tests whose feature is gone. Empty `KNOWN_RED`.
3. Add a CI job that builds the host launcher and runs the `NEEDS_BUILD` UI tests with `SDL_AUDIODRIVER=dummy`, so UI tests stop rotting silently.

Done when: CI is green on develop with `KNOWN_RED = []`.

Status 2026-12-01 (working tree, not committed, not yet run on GitHub):
- C/C++ formatted by the "C++ formatting strictness" session (stricter `.clang-format`); Python formatted here (24 files). `format.py --check` reports 0.
- `KNOWN_RED` emptied. The failures were stale tests, except two real ones:
  - `test_game_switcher`: expected melonDS (retired 2026-10-29). Now expects DSCore.
  - `test_core_refinement`: the icon count was hard-coded (21, now 26); the ScreenScraper test read the developer's gitignored `runtime/screenscraper-app.json` and now runs a copy of `scraper.py`.
  - `test_shader_preview`: brightness floors predated the deliberate LCD-grid darkening in b220a7b; floors now sit just under today's 82% / 84%.
  - `test_companion_lint` (real): Zelda's `Magic` was not in the locales (added in all 23), and the ScummVM mouse row's `.` and `F5` keys were 40 px wide (now span 2, about 70 px).
  - `test_shader_preview_validation`: the format pass changed `game_shader.hpp` bytes only (checked: HEAD run through the new clang-format is identical), so the manifest's `pipeline_sha256` was updated rather than the previews regenerated.
  - `test_ota_ui`: Files joined the Settings root above Updates on 2026-11-24.
- CI: the `check` job builds the host launcher and runs `tools/test.py --ci --built`, so about 64 UI modules that silently skipped now run. `--built` refuses to run without the binary. The shader-pack modules (`NEEDS_SHADERS`) still need `vendor/engines/shaders` and are left out on CI.
- Still open: `play-lint` (the screen half of `test_companion_lint`) skips on CI, which has no RG DS Play build.
- `tools/test.py` puts its temp folders under `/tmp` with short names. macOS's `/var/folders/...` paths went past the 104-byte socket limit, which failed 12 Beam tests.
- **Exposed debt:** with the launcher built, 73 tests in 24 modules fail (reproduced twice, not flakes). They are back in `KNOWN_RED` with a marker comment so CI is meaningful, and they are the next burn-down:
  - Moved rows and indices: `settings`, `systems_ui`, `achievements_ui`, `haptics`, `visual_options`, `profiles_ui`.
  - Profile work in progress: `profile_visibility`, `profile_lock`, `profiles`, `profile_upgrade`.
  - Behaviour drift: `rgds_experimental` net mode, `play_runtime` (`.cia`, frame lists), `scraper` (local credentials file again).
  - Possible real bugs: `emulator_bridge` aborts (-6), `play` save size, `cover_browser`, `launcher_return`, `launch_feedback`, `menu_music` / `menu_sounds`.

## Phase 0.5: a fast inner loop

The owner wants edit → check in seconds. Measured 2026-12-01:

| Step | Today | Why |
|---|---|---|
| `format.py --check` | over 2 min | one formatter process per file (~1,265 files) on every run; yapf alone takes about 4 s on `beam.py` |
| `lint.py` | about 45 s | clang-tidy re-runs every unit even when nothing changed |
| `build_play.py host` | minutes | every Play binary (player, play-lint, each test binary) recompiles all ~40 sources itself |
| launcher `build.py host` | about 3 min | one translation unit (phase 1) |
| `test.py --ci --built` | 3 to 12 min | the UI tests drive the real launcher; heavy under other sessions' builds |

Python start-up is about 60 ms per command, so the drivers are not the problem; the tools they call and the repeated work are. In order:

1. Done 2026-12-01: `format.py` keeps `.cache/format-tools/clean.json` (file bytes known formatted, keyed on the pins and every style file). An unchanged `--check` went from 69 s to 1.6 s. `--no-cache` bypasses it.
2. Done 2026-12-01: `lint.py` keeps `.cache/format-tools/lint-cache.json` per unit (hashes of every repository file from `clang -MM`, flags, `.clang-tidy`, pins). Unchanged went from 44 s to 0.3 s; a `kit.hpp` change re-lints only its 38 units. Skipped units and files edited mid-run are not cached.
3. `build_play.py`: compile each source to an object once (with depfiles) and link every binary from the shared objects.
4. yapf → `ruff format` (a Rust formatter, about 100x faster). It changes the Python layout once across the tree, so it is the owner's call.
5. Launcher units (phase 1) plus `ccache` where the build allows it.
6. `make check` = format and lint on changed files, rebuild, and the tests whose modules or sources changed.

## Phase 1: the launcher as real translation units

The part headers already hold out-of-line `void App::name()` bodies, so the split is mostly mechanical:

1. Move `main.cpp` lines 1 to the end of `class App` into `src/launcher/app.hpp`. `main.cpp` keeps `main()` only.
2. Audit the 85 helper headers for anything that breaks with more than one TU: non-`inline` free functions and globals defined in headers (21 `static` functions or anonymous namespaces at file scope today, each would be copied per TU). Make them `inline`, or move them to a `.cpp`.
3. Turn each part header into a `.cpp` that includes `app.hpp`, grouping small parts so there are about 10 to 15 units of similar size (home, library, settings, picker, input, panels, game launch, network, media screens, control center, profiles, run loop).
4. `tools/build.py` compiles the units in parallel and links with `-flto` so the shipped binary keeps cross-unit inlining. Keep the build record and skip logic per unit.
5. Measure: clean host and device build time, one-file-edit rebuild time, binary size, and Home/menu frame time on the handheld against today's build.

Done when: a one-screen edit rebuilds one unit plus the link, the device binary is within noise on frame time, and all UI tests pass.

Then the same for `src/runtime/` while it is still uncommitted and has one author: `plan`, `launch`, `supervisor`, `nearby`, `helpers` as units.

## Phase 2: one runtime

Once the owner has signed off the rgds-run device checklist (lid sleep, held game, the Plus) and flipped `RGDS_SHIP_RGDS_RUN` on by default:

1. Delete the Python launch and supervise paths rgds-run replaced (`emulators.py launch`, `game_menu.py` supervision, `nearby.py` daemon) and `RGDS_PYTHON_RUNNER`. Keep Python only where it is still the sole implementation (OTA, scraping, PortMaster tooling, Beam until ported).
2. Move the Python tests that covered those paths onto `rgds-run plan --json` / `supervise --script`.

Done 2026-12-02: rgds-run ships in every build and the Python runner does not (it moved to `tests/reference/`). Left:
port the save, sleep and switcher tests that only exist against it, then delete it, and the Python launch plans.

Done when: one implementation of launch planning and supervision is left.

## Phase 3: one systems table

Replace the hand-mirrored lists with one data file (`assets/systems.tsv` or similar: id, folder, extensions, core, frame style, shader rule). Generate a header for the launcher, rgds-run and Play at build time; Python reads the file. A test fails if any generated copy is stale.

## Phase 4: split what is still too big

Only after phase 1, so splits are new `.cpp` files rather than more headers:

- `input_handling.hpp`: per-screen input handlers next to their screens; keep a small dispatcher.
- `control_center_screen.hpp`, `profiles_screen.hpp`, `music_screen.hpp`, `files_screen.hpp`: model / layout / drawing / input.
- `emulator_bridge.cpp` into `src/platform/bridge/` by concern (overlay, game menu, audio, reader, hooks).
- `supervisor_impl.hpp` in rgds-run the same way.
- Python: `beam.py` only if it is not about to be ported.

## Phase 5: layout

- `tools/` into `build/`, `device/`, `assets/`, `audit/` subfolders; update the Makefile, CI, docs and any build record that stores a script path. Do it in one step with a path map so nothing is half moved.
- `docs/plans/` for the `*_PLAN.md` files, each with a one-line status at the top (shipped, in progress, shelved); `docs/` keeps the user and developer docs.
- Root: remove `sheet.png` if nothing uses it; `reports/` and `research_notes/` move under `docs/` or into `.gitignore`.

## Order and size

| Phase | Risk | Rough size | Needs the handheld |
|---|---|---|---|
| 0 Baseline | low | 1 session | no |
| 1 Launcher units | medium (ODR, LTO, perf) | 1 to 2 sessions | yes, a frame-time check |
| 1b Runtime units | low | half a session | no |
| 2 One runtime | medium | 1 session | yes, owner checklist first |
| 3 Systems table | low | 1 session | no |
| 4 Splits | low per file | ongoing | no |
| 5 Layout | low, wide | 1 session | no |
