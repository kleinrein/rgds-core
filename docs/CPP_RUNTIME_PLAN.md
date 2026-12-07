# Moving the Python runtime to C++

Status 2026-12-02: **`rgds-run` is the runtime.** Every package and image carries it (the build fails without it), the
launcher starts nothing else, and the switches back to Python (`RGDS_SHIP_RGDS_RUN`, `RGDS_PYTHON_RUNNER`,
`RGDS_PYTHON_HELPERS`, `RGDS_PYTHON_MEDIA`, `userdata/dev/python-runner`) are gone. The Python runner (`game_menu.py`,
`port_runner.py`, the run half of `emulators.py`) is not shipped: it lives in `tests/reference/`, where the tests compare
`rgds-run` with it. `runtime/emulators.py` keeps the launch plans (the same comparison) and the checks other scripts use.
Lid sleep and wake in a game by hand is still to be confirmed. The rest of this file is the record of the port.
The plan below is kept as written. Numbers measured on the RG DS
(RK3568, 4x Cortex-A55 at 1.99 GHz, governor `performance`, Python 3.14.5, read-only squashfs root) running image
`0.9.2-713b2f466abf-os2aba3fe7`, launcher idle at Home, load about 0.3, with a throwaway data folder in `/tmp` (the
owner's userdata was never read or written). Host numbers (Mac, Python 3.9) are about 10x lower and are not used.

## Why

`runtime/` is 74 Python modules, about 25,500 lines. Most of it is fine as Python: network jobs, tools and rare
pages. Four places are not, because they run on every launch or all through play:

1. **The launch helper.** Every game, app and port starts as `python3 runtime/emulators.py launch …`
   (`src/launcher/game_launch.hpp`). It stays alive for the whole session as the supervisor.
2. **The in-game supervisor loop** (`game_menu.GameMenu.poll`, 50 times a second while a game runs).
3. **The device worker** (`python3 -B runtime/device_services.py info|startup-info|library|…`, one process per
   request; `device.info` on every Control Center open). A launch waits up to 1 s for a running worker to finish.
4. **The small `-B` helpers** the launcher spawns per page (files, screenshots, microphone, storage usage, …):
   each pays an interpreter and its imports before it answers.

## Measured on the handheld

### The interpreter itself

| | ms |
|---|---|
| `python3 -c pass` | 89-99 |
| `python3 -S -c pass` / `-I -S` | 70 / 69 |
| Interpreter teardown after `import emulators` (normal exit vs `os._exit`) | ~110 |

Every helper pays about 90 ms before its first line and about 100 ms tearing down. A small static C++ binary starts
in a few ms.

### Process wall time per module (`python3 -c "import X"`, start to exit)

"No cache" is what the installed image does today (no `__pycache__` on squashfs, `-B` helpers never write one).
"Warm" uses `PYTHONPYCACHEPREFIX` with the bytecode already written (what the session script in the working tree now
sets up, `os/buildroot/rootfs/usr/libexec/rgds/session`).

| Module | No cache | Warm | Runs |
|---|---|---|---|
| `emulators` | 950 | 540-920 | every launch (stays as supervisor) |
| `port_runner` | 819 | 500 | every port and app launch |
| `portmaster` | 589 | 530 | every port launch (image still imports `urllib.request` eagerly: 139 ms) |
| `game_menu` | 769 | 480 | every launch (imported by `emulators`) |
| `device_services` | 479 | 380-430 | each Control Center open, Wi-Fi/BT pages, library actions |
| `achievements` | 730 | 680 | sign-in; `serve` during play when signed in |
| `app_store` | 669 | 600-630 | Store page |
| `migrate` | 569 | 400 | setup / Bring over |
| `beam` | 569 | 410 | Beam page |
| `nearby` | 490 | 340 | resident, one per profile |
| `system_controls` | 430 | 320 | volume/brightness/power |
| `files` | 380 | 300 | each Files command |
| `microphone_test` | 379 | 320 | mic test, Sound toy recording |
| `audio` | 360 | 310 | |
| `play_options` | 359 | 290 | |
| `apps` | 370 | 330 | app launches, store |
| `screenshots` | 330 | 280 | Album, after each screenshot |
| `media` | 329 | 290 | Music/Videos/Books open |
| `held_game` | 329 | 300 | |
| `library` | 310 | 290 | |
| `save_guard` | 300 | 230 | |
| `pocket_native` | 279 | 250 | |
| `drm_lease` | 269 | 180-200 | ports on RG DS OS |
| `profiles` | 250 | 220 | |

The first batch (higher `emulators` warm figure) ran under `nice -n 10`; repeat runs without nice gave 540-560 ms.

Largest single imports inside the launch helper (`-X importtime`, warm, cumulative): `urllib.request` 139 ms
(through `http.client`, `email`, `ssl`), `game_menu` 77 ms, `argparse` 56 ms, `re` 46 ms, `json` 58 ms (in
`game_menu`), `subprocess` 30 ms, `typing` 20 ms, `shutil`/`pathlib`/`zipfile` ~20 ms each, `configparser` 12 ms,
`ctypes` 14-17 ms, `ast` 15 ms (via `annotationlib`). Our own modules are cheap; the standard library is what costs.

### Inside the launch helper, before the engine starts (DS game, warm cache, in process)

| Step | ms |
|---|---|
| `import emulators` (and everything it pulls in) | 364-415 |
| `playtime` + `resolve_rom` + `held_game.find` | ~7 |
| `save_guard.protect` (empty history) | 6-8 |
| `launch_plan(prepare=False)` | 15-22 |
| `launch_plan(prepare=True)` | 384-412 |
| of which `activate.verify_engine` | 341 |
| of which SHA-256 `update` / file reads | 48 / 40 |
| of which `emulator_profiles.section_config` (configparser x3) | 93 |

So a DS launch spends about **0.9 s in Python** before `Popen` of the engine with a warm cache, and more on the
image as installed today. In C++ the same work (start, plan, environment, files) is a few ms to a few tens of ms;
the SHA-256 of the engine files (~50 ms) is the only part that would remain, and see Phase 0 for that.

`verify_engine` rehashes the runtime and engine files on every launch: its memo cache cannot be written next to a
release on the read-only squashfs, and most of its 341 ms is Python validating and walking the 836 manifest entries
(`Path` objects, `re`, set comparisons), not hashing.

### During play

The supervisor loop (`GameMenu.poll` every 20 ms, real classes, dummy child, two input devices, 15 s):
**4.2% of one core, 0.88 ms per tick, worst tick 14.5 ms**, 50 wake-ups a second. On a 4-core A55 where DSCore at
2x-3x and RG DS Play use three cores, this is CPU and heat taken from the game; the 14.5 ms worst tick is input
latency for the Home and volume keys. The real loop also has the engine log reader and `VolumeWatch` running.

Resident helpers at idle: `nearby.py` 23 MB RSS, ~0.3% CPU; `/usr/libexec/rgds/headphones` 11.5 MB.

## What stays Python

Rare, network-bound or tool-like work, where 0.3-0.7 s of start-up is lost in a download or a page load and where
Python's TLS, HTTP and archive libraries do real work:

- Artwork and metadata: `scraper`, `screenscraper`, `game_info`, `public_artwork`, `gw_art`, `portmaster.py artwork`.
- Network services: `app_store`, `homebrew_store`, `ota`, `os_update`, `update_crypto`, `net_sources`, `transfers`,
  `file_sharing`, `album_share`, `port_files`, `pictochat_net`, `achievements` (it is the TLS helper for DSCore and
  RG DS Play, which link no TLS library), `flashpoint`, `mdns`, `wpa_wifi`.
- One-off jobs: `migrate` (Bring over), `storage_usage`, `portmaster_compat` setup, `activate` (install-time), and
  everything in `tools/`.

They keep the pycache prefix and lazy imports. They can move later if a page feels slow, one at a time.

## Order

### Phase 0: no porting, this week (Python only)

Cheap and independent of the C++ work; worth about 0.5 s per launch.

1. Ship the bytecode cache already in the working tree (`PYTHONPYCACHEPREFIX=/data/rgds/cache/python`, warm-up
   after boot) and the lazy `urllib.request` in `portmaster.py`.
2. `verify_engine` on RG DS OS: the release under `/usr/share/rgds/releases` is inside the image, which the OTA
   installs as one signed piece, and the root is read-only. Trust it there (keep full verification for releases on `/data`
   and in `activate`), or keep its memo in `/data/rgds/cache` so it is computed once per boot. ~340 ms per launch.
3. `game_menu`/`emulators`: no `argparse`, `typing.NamedTuple`, `json` or `configparser` at module level on the
   launch path (lazy or replaced by the `fields` reader). Estimate 100-150 ms.
4. The launcher stops waiting for `device.info` before a launch (kill it at once instead of up to 1 s).

### Phase 1: the launch path and the supervisor for DS and RG DS Play (the first C++ phase)

A new program, **`bin/rgds-run`**, takes over `python3 runtime/emulators.py launch` with the same arguments, the same
environment variables (`RGDS_FORCE_AUTOLOAD`, `RGDS_START_FRESH`, `RGDS_GAME_TITLE`, `RGDS_RESUME_NOTE`), the same
display-handoff fd protocol, exit codes (including 77, refused state) and the same files under `session/`
(`core.json`, `emulator.control*`, `game-menu.*`, overlay and frame-stats files). The launcher execs it instead of
Python; nothing else in the launcher changes.

Scope of phase 1:

- Cores `rgds-experimental` (DSCore) and `rgds-play` for every system except 3DS (which goes through Tanuki3DS or
  Pocket Native). That is every DS game and every libretro system in RG DS Play: almost every launch.
- **For any other core** (`portmaster`, 3DS, media) `rgds-run` execs `python3 runtime/emulators.py launch …`
  unchanged. Same for a `RGDS_PYTHON_RUNNER=1` switch (environment or `userdata/dev/python-runner`), so the owner
  can fall back on a device in seconds if something regresses.
- Ported behaviour (from about 8,000 lines across these modules; only the parts on this path):
  `emulators` (`_run_once`, `launch_plan` for the two cores, `resolve_rom`, `base_environment`, play-together ticket,
  timezone, DS firmware/profile language, rumble, resume-state choice, last-frame keep, check-points of playtime),
  `emulator_profiles` (section configs, policy, game options, filters), `play_options` (system, view, shader,
  defaults, engine), `engines`, `library` (`game_key`, fields, playtime record), `records`, `fields`, `profiles`
  (`player_root`, `check_plan`), `hud_theme`, `integration` (hooks), `engine_log`, `save_guard.protect`, `held_game`
  (find/end/attach/park), `quick_resume.invalidate`, `direct_display`, the needed parts of `linux_platform`,
  `dsiware.kind`, the engine check (Phase 0 rule), and the supervisor: `game_menu` (`GameMenu`, `MenuInput`, menu
  helper start, save/load/switch/home protocol, screenshot and snapshot deadlines), `controls` (profiles, shortcuts,
  fast-forward button, evdev), `lid_sleep`, `idle_watch`, `game_clocks`, `audio.VolumeWatch`, `shared_audio`.
- The supervisor waits in `poll()` on its input, lid, power-key, child and control fds instead of a 20 ms sleep,
  with timers only for real deadlines.

Expected result: DS and Play launches about 0.9 s faster than today's warm-cache Python (more on the installed
image), the supervisor near 0% CPU during play, Home/volume handled within a ms of the key event.

Not in phase 1: ports, apps, 3DS, media, the device worker, any helper. Not changed: the menu UI
(`rgds-launcher --game-menu` stays the C++ helper it is), DSCore, RG DS Play, the bridge.

### Phase 2: ports and apps

`port_runner` (cgroups, binds, `PortMenu`, companion), `drm_lease` (per-process DRM leases on RG DS OS),
`portmaster.launch_plan` and `apps` launch, inside `rgds-run`. Port setup and downloads (`portmaster.py` install,
`portmaster_compat`, artwork) stay Python and are called only when needed. Win: ~1.0-1.3 s per port or app launch
(`port_runner` + `portmaster` imports today).

### Phase 3: the other engines

3DS (Tanuki3DS and Pocket Native plans), PSP, Dreamcast, N64, ScummVM, DOS, Flash: each is mostly a plan (binary,
arguments, environment) on top of phase 1. After this `emulators.py launch` is only the fallback, then removed.

### Phase 4: device worker and the launcher's small helpers

Move the frequent, local `device_services` operations (`info`, `startup-info`, `library`, `sharing-*`, Wi-Fi/BT
state) into the launcher itself on a worker thread, or a `rgds-run device …` subcommand. Same for local helpers
that answer a page: `files`, `screenshots` (thumbnails), `microphone_test`, `system_controls`, `profiles`,
`storage_usage`, `play_options` look-ups. Many of these rules already exist twice, in Python and in launcher
headers (`model.hpp` mirrors `play_options`/`apps`/`library`), so this also removes copies that can drift.

### Phase 5: resident helpers

`/usr/libexec/rgds/headphones` (in the OS image) and `nearby.py` as small C++ daemons, for RAM (~35 MB together)
more than speed.

## How it fits the build

- Sources in `src/runtime/` (C++17, headers like the launcher's, one translation unit `src/runtime/run_main.cpp`), no
  SDL. Shared pieces the launcher already has (fields reader, `game_key`, profiles, system tables in `model.hpp`)
  move to `src/common/` headers both include, so there is one copy.
- `tools/build.py` gets a third job beside `rgds-launcher` and `librgdsbridge.so`: same zig cross command for the
  device (`aarch64-linux-gnu.2.17`, `-mcpu=cortex_a55`, `-O2`, static libc++), clang++ on the host, same
  up-to-date check. A small TU keeps it a seconds-long compile, not the launcher's 3 minutes.
- `tools/package.py` puts `bin/rgds-run` in the release and `manifest.json`; `activate.py` and `verify_startup`
  treat it like `bin/rgds-launcher` (an AArch64 ELF check too).
- SHA-256: OpenSSL's `libcrypto.so.3`, already in the image (Python's `hashlib` uses it), loaded with `dlopen` so
  the static build needs no new link dependency.
- `sdk/appkit` is not involved; it is the drawing kit for apps, not a runtime library.

## How the tests keep covering behaviour

The 205 Python test files stay the specification throughout. About 49 touch `emulators`/`launch_plan`, 25 touch
`game_menu`.

1. **A plan you can print.** `rgds-run plan --json --core … --rom … --app … --data …` prints the launch plan
   (command, cwd, env, display) without launching. While both exist, a differential test runs the Python
   `launch_plan` and `rgds-run plan` over a fixture matrix (every system, profiles, resume/fresh, play-together,
   DSiWare, archives, missing BIOS) and requires identical output. Existing assertions that read Python plan
   dicts move to a helper that can call either; after Python's copy is deleted they read the JSON.
2. **The supervisor as a state machine.** Input events, lid, power key, timers and control-file results go in;
   actions (spawn menu helper, write request, pause child, sleep, quit) come out. `rgds-run supervise --script`
   reads events as JSON lines on stdin and writes actions on stdout, so `tests/test_game_menu*.py`,
   `test_lid_sleep.py`, `test_idle_watch.py`, `test_held_game.py` can drive it from Python on the Mac (no evdev).
   Unit tests for the pure parts go in `tests/*.cpp` like `beam_test.cpp`.
3. **End-to-end on the host.** The existing launcher tests that launch a fake engine (`test_launch_feedback.py`,
   `test_launcher_return.py`, `test_launch_preparation.py`) run against `rgds-run`, unchanged, through the
   launcher.
4. **On the handheld.** Before phase 1 ships: a DS and a GBA launch, Home menu, save/load state, switcher, lid
   sleep and resume, volume keys, held game, quit; measured launch time and supervisor CPU against these numbers.
   Only on a copy of userdata, never on the panels while the owner plays.
5. `tools/test.py` keeps running everything; CI's known-red list does not grow.

## Risks

- **Saves.** The resume-state choice, `save_guard` history and the save/load/switch protocol guard the owner's
  saves. The differential plan test and the supervisor script tests must cover every branch of
  `dsperate_resume_state`, `keep_resume_point` and the switch/park paths before anything ships.
- **Two implementations for a while.** Changes to the launch path during phase 1 must land in both; the
  differential test catches the ones that don't.
- **Size.** Phase 1 is the largest piece (the supervisor alone is ~1,600 lines of Python with many timed paths). It
  can be split: DS first (one core, most played), then RG DS Play systems.

## Phase 1 is done when

- `rgds-run` launches DS and RG DS Play games on the RG DS and the RG DS Plus with the behaviour above, and falls
  back to Python for every other core and on the switch.
- Python tests for the ported modules pass against `rgds-run` (plan diff, supervisor script), plus new C++ unit
  tests.
- Measured on the handheld: time from START to the engine's `exec` under 100 ms, supervisor under 0.5% of one core
  during play.
- The owner has played DS and GBA games on it by hand.

## Where it stands

`rgds-run` is one program (`src/runtime`, ~17,600 lines of headers and one `run_main.cpp`), built by
`tools/build_runtime.py host|device` (seconds; `make build-host`/`build-device` run it too). Each command takes exactly
its Python script's arguments, and anything it does not do yet execs that script unchanged in the same process.

| Phase | Command | What is native | Still Python (exec'd or a child) |
|---|---|---|---|
| 0 | — | `activate.verify_engine` trusts a release in the read-only image (`image_release`) | — |
| 1 | `rgds-run launch`, `plan` | every DS and RG DS Play launch, 3DS (Tanuki, Pocket Native), the supervisor (`game_menu`, lid, power key, idle dim, volume keys, save slots, switcher, parking) | the suspend itself (`system_controls.py sleep*`), slot ZIP export |
| 2 | `rgds-run launch --core portmaster` | ports and apps: plans, cgroups, binds, DRM leases, `PortMenu`, held-game resume | PortMaster compat install/update, `portmaster.py open`, artwork refresh after a port |
| 3 | `rgds-run media`, `screenshots` | the media player's runner, the Album and in-game screenshots (own PNG/BMP code, zlib loaded at run time) | — |
| 4 | `rgds-run device`, `files`, `microphone` | `info`, `startup-info`, storage, clear-cache, USB, Bluetooth on/off; Files commands and peeks; mic levels/recording | network/update/store/import device actions, archive extract, image peeks |
| 5 | `rgds-run nearby`, `headphones` | Nearby (wire-compatible with the Python helper), the headphone watcher (`usr/libexec/rgds/headphones` is now a wrapper; the script is `headphones.py`) | — |

The launcher starts games with `bin/rgds-run` (`src/launcher/game_launch.hpp`), or in a repo checkout (the Mac preview)
with `build/host/rgds-run` from `make build-host`; without either a launch says so instead of starting. The helpers
run their scripts when there is no rgds-run (`runtime_helper.hpp`).

Tests (Mac, each compares Python and C++ on identical fixtures where Python can run there):
`tests/test_rgds_run_{plan,supervisor,launch,ports,helpers,media,screenshots,nearby}.py`, all passing.

Before shipping (`RGDS_SHIP_RGDS_RUN=1` in an image): on the handheld, with a copy of userdata, never on the panels
while the owner plays — plan dry runs against the real library (Python vs C++), a DS and a GBA launch, Home, save/load,
switcher, lid sleep and resume, volume keys, park and resume, a port and an app (DRM leases, cgroups), media, Album,
Control Center info, Files, Nearby with a Python peer, headphones in and out; then START-to-engine time and supervisor
CPU against the numbers above. Known follow-ups: one shared SHA-256/`system_of`/ordered fields reader in `common.hpp`
(each part has its own copy today); the supervisor still wakes every 20 ms like Python did (cheap now; measure first).

## Measured on the handheld with rgds-run

RG DS, image `0.9.2-713b2f466abf-osfca7854a`, 2026-12-01. Launches ran with the session held (`session_hold.sh`),
the launcher's environment, and throwaway userdata holding only copies of the owner's `*.ini` (no save was read or
written); `rgds-run` from `/tmp`, so the release itself was unchanged.

| | Python | rgds-run |
|---|---|---|
| Launch plans for the real library (42 games, every system), dry run | identical output | identical output |
| … time for all 42 | 51.8 s | 0.52 s (a DS plan 9 ms vs ~1,170 ms) |
| DS game (Big Brain Academy): runner start → engine process | 1,190 ms | 200-260 ms |
| GBA game (2048 Advance): runner start → engine process | 910 ms | 120-140 ms |
| App (hello): runner start → app process | 1,230 ms | 380 ms |
| Runner CPU while a game plays | 7.2% of a core, ~65 wake-ups/s | 0.6%, ~20 wake-ups/s |
| Runner CPU while an app runs | 9.4% | 2% |
| Runner memory | 26-27 MB | 4-5 MB |
| `device info` (Control Center) | 1,149 ms | 130 ms, same `status.ini` |

Also seen working there: quitting (exit 0, playtime in `stats.ini`, `core.json` cleared), the in-game menu opened by
the bridge's trigger and quit from it, SIGTERM on an app (143, no cgroup or mount left), the headphone watcher.
Fixed on the way: the C++ read whole files where Python reads a header (the 8 MB engine for its ELF check, a 3DS game
for its title id, ZIP central directories, state thumbnails, the menu overlay), which had made plans take 70-200 ms;
and the supervisor now sleeps up to 100 ms when nothing is in flight, woken at once by inotify on the session folder.

Second round, same day (RG DS, then the RG DS Plus), Python and rgds-run on the same steps, through the menu's own
request file (`session/game-menu.request`) and injected key events:

- Save slots (GBA): checkpoint save, slot 1 save, slot 1 load, checkpoint load, quit: the same messages, the same
  files (slot catalog, index, object folder, preview), one session in `stats.ini`.
- Volume keys during play: up 0 -> 5, down 5 -> 0 in the game's `volume.ini`, both runners.
- A Flash game held behind Home: Return home parks it (engine stopped, `held.json`), the next launch takes the same
  process back ("Back to the game held behind Home"), quitting then ends it. Same with both runners.
- RG DS Plus: DS 350 ms and GBA 160 ms from runner start to engine, 0.7% CPU while playing, menu open and quit.
- Nearby on the Plus with its own key: rgds-run announced the USB gadget address (10.55.0.1) where Python announces the
  Wi-Fi one; fixed (interfaces in index order, the kernel's broadcast per interface, as pictochat_net asks) and now
  identical. Neither runner's helper heard the RG DS on that network, Python's included, so handheld-to-handheld
  Nearby rests on the loopback tests (both directions befriend and exchange presence).

Left for the owner: lid sleep and wake under rgds-run (it suspends the handheld), playing DS and GBA games by hand on an
image built with `RGDS_SHIP_RGDS_RUN=1`, and saying when that flag becomes the default.

## After the first install (2026-12-01, late)

`rgds-run` shipped on both handhelds in image `os9e1d2942`. Since then, not yet in an image:

- `rgds-run system …` replaces `runtime/system_controls.py` for the launcher (every volume and brightness step at
  Home, status, sleep from Home) and for the supervisor's in-game suspend (`src/platform/system_controls.hpp`,
  `supervisor_hw.hpp`). On the RG DS: `status` 640 -> 19 ms, `volume` 589 -> 30 ms, `brightness` 579 -> 20 ms, the
  same status lines and the same raw backlight value; `tests/test_rgds_run_system.py` (18 cases).
- `rgds-run audio sync|set` (runtime/audio.py's CLI) for `usr/libexec/rgds/audio` after a route change and for the
  bridge's fallback volume sync; `rgds-run lid-state` for `usr/libexec/rgds/power`'s lid check. Both scripts and the
  bridge keep Python where a release has no `rgds-run`.
- 2026-12-03, the last Python the launcher started on a timer or at every boot:
  - `rgds-run device update-auto` (`helpers_device.hpp`, `update_auto`). The launcher starts this check every 60 s
    at Home. It gives `OsUpdater.auto`'s early answers itself: switched off, preview, no feed, a game running, an
    update pending, or checked less than 6 h ago. Before writing anything, it hands the request to
    `device_services.py` when a check is due, when there is a trial to commit or a trial record, when a record is
    unreadable, or when the handheld is not on RG DS OS. Python used to import `ota` and `emulators` (~0.5-1 s) only
    to return.
  - `rgds-run artwork index` (`helpers_artwork.hpp`) for `scraper.py index`: DS banner icons and titles after boot
    and library scans, byte for byte as `library.index_banner`. Loose `.nds/.dsi/.srl/.cia` files are indexed here;
    a `.zip` that needs indexing, and every other scraper command, go to `scraper.py`.
  - Both compared with Python in `tests/test_rgds_run_helpers.py` (`update_auto`, `artwork`). Not yet measured or run
    on a handheld.
