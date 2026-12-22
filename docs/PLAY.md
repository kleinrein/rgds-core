# RG DS Play

RG DS Play (`play/`) is the player for every system that isn't the DS: the game runs on the top screen and a companion (map, HUD, team, keyboard) on the bottom one. This is the developer overview; players want [SYSTEMS.md](SYSTEMS.md) and [GAMES.md](GAMES.md).

[Launch](#how-a-game-is-launched) · [Graphics](#graphics-settings) · [Shadow maps](#how-the-companion-finds-the-map) · [HUD split](#how-the-hud-moves) · [Panels](#windows-and-panels) · [Saves](#saves) · [RetroAchievements](#retroachievements) · [Build and test](#building-and-testing) · [Layout](#layout-of-play)

Related: [companion profiles](PLAY_PROFILES.md), [core notes](PLAY_CORES.md), [companion screen rules](COMPANION.md), [rewind](REWIND.md).

## How a game is launched

Other systems behave like DS games: same library, in-game menu, saves and statistics.

| Step | Where |
| --- | --- |
| System of a file (extension, then games folder) | `system_of` in `runtime/play_options.py`; `system_for_path` in `src/launcher/model.hpp` |
| Games folders (`/data/roms/<system>`) | `--system-dir` in `os/buildroot/rootfs/usr/libexec/rgds/session` |
| Engine choice (library, Last played, switcher, restart) | `engine_for()`: ports and apps to PortMaster, DS to DSCore, the rest to `rgds-play` |
| libretro core per system | `LIBRETRO_CORES`, `libretro_core()` |
| Launch command | `runtime/emulators.py`, `src/runtime/plan_impl.hpp` |
| Two-screens mark on covers | `src/launcher/dual_screen.hpp`, from the companion profiles |

- GBA, GB and GBC run on a linked libmgba; everything else loads a libretro core from `/usr/lib/libretro`.
- `rgds-play` is appended to the engine list (stored indexes keep their meaning) and is never offered as a DS engine.
- Other systems show in the library only with **Systems → All systems** (`show_systems` in `ui.ini`).
- The two-screens mark matches a GB/GBC cart by maker code or header title and a GBA cart by code. A zipped game shows no mark.
- A system's icon comes from the theme's icon style; see [the icon set](../assets/systems/README.md).

### In-game menu

The shared menu drives the player like any SDL engine: F5 saves to the state slot, F7 loads it, Tab toggles fast-forward, and quitting saves first when auto-save is on. Auto-load, quick resume, lid sleep, volume keys and playtime come from the runtime.

Systems in `NO_CHECKPOINTS` (Game & Watch, ScummVM, Flash, EasyRPG) get no Save, Load or Rewind tile.

## Graphics settings

| Menu row | Values | `play.ini` key |
| --- | --- | --- |
| Game screen | Sharp fill, Whole pixels, Smooth fill, 4:3 (SNES) | `fit` = `sharp`, `integer`, `smooth`, `4:3` |
| Second screen | Companion, Info screen, Off, Swap screens, Keyboard/keypad/etc. | `second` = `companion`, `info`, `off`, `swap`, `keyboard` |
| Bezel | Off, the system's machines, the owner's pictures | `frame` |
| Screen colours (GB, GBC) | see [SYSTEMS.md](SYSTEMS.md#game-boy-and-game-boy-color) | `palette` = `dmg`, `pocket`, `light`, `color`, `greys`; `colour` = `gbc`, `gbc-dim`, `vivid` |
| Shader | same carousel as DS games | shader id |

- Changes apply live through the bridge: `play-graphics:<fit>:<second>:<frame>` (`rgds_play_set_graphics`) and `play-color:<palette>:<correction>` (`rgds_play_set_color`). The bridge takes the rest of the command line, so frame names may hold spaces.
- A game's choices are kept in `userdata/library/<key>/play.ini` once the player confirms. It holds only keys that differ from the system default.
- System defaults (Settings → Library → System defaults) are `userdata/system-defaults/<system>.ini`: the same keys plus `filter` (shader id). The in-game page ends with **Save as system default**.
- The second screen's brightness (10 to 100 %) is in `userdata/emulators/rgds-play/second-screen.ini`.

For SNES, open **Graphics → Game screen → 4:3** during a game. Choose **Save as system default** to use it for other SNES games too. With **Bezel → Off**, the full picture fills the 4:3 panel without cropping.

### Screen colours

A colour step on a copy of the picture just before drawing (`play/src/ui/colour.cpp`, palettes in `gb_palettes.hpp`). It isn't a shader, so it also works on the direct KMS present, and the emulator, probes and HUD split still see the game's own greys.

Game Boy Color colours are the exception: the core draws them (`play/src/core/mgba_gb.c`, applied live). The companion's own drawing is not coloured.

### Bezels

- Built-in bezels are drawn from shapes and the launcher's font (`play/src/ui/frame.cpp`, "frames" in code), with no pictures of real consoles.
- The list is `play/src/ui/frame_styles.hpp`, shared by the player and the launcher picker. `FRAMES` in `runtime/play_options.py` repeats names and systems, and a test compares them.
- A frame kept for another system falls back to Off, unless the owner has a picture of that name in the game's frames folder.
- Picture bezels are PNGs in `userdata/frames/<system>/`. The game fills their see-through part (alpha below half), which is left fully clear.
- Don't ship third-party overlay packs: the common ones carry no licence and Nintendo's logo.

### Shaders

- The bridge's GL pass filters the game picture only, also for 240x160 and 160x144 textures; LCD grid presets use the game's own grid.
- With a shader on, the player draws its game texture plainly (no render target, `rgds_shader_live`) so the pass can take that draw.
- The companion and Info screen are never shaded.
- A game is offered Original presets (Off, Sharp bilinear), its own system's screens and two Pixel art presets. LCD 3x simulates RGB stripes and scales their strength with the picture. CRT Fast adds brightness-dependent scanlines and a fine phosphor mask. Both are original single-sample RGDS effects. DS looks stay with DS, 3DS and PSP games.
- `shader_for` in `runtime/play_options.py` resolves: game choice, system default, the system's own screen, then Settings → Library → Default shader.

| Id | Preset | What it does |
| --- | --- | --- |
| 29 | GBA Color | GBA LCD colour response (Pokefan531's model, darkened half as much) |
| 30 | GBA screen (GBA default) | 29 plus faint pixel gaps |
| 31 | Game Boy screen (GB default) | dot matrix with lighter backing in the gaps and a faint shadow |
| 32 | Game Boy Color screen (GBC default) | faint pixel gaps |
| 33 | GBA true colour | full-strength correction (higan model: LCD gamma 4.0 against 2.2) |
| 34 | GBA true screen | 33 plus pixel gaps |

## How the companion finds the map

A silent shadow copy of the game opens the map, so the live game is never paused, slowed or written to. The idea is from kyannon's [GBA DS](https://github.com/kyannon/gba-ds); the implementation is our own.

1. The live state (about 400 KB) is copied into the shadow (own memory, no sound, no battery file).
2. The shadow releases every button for two frames, then plays the profile's `open` buttons.
3. A capture is accepted only if the memory condition holds, the pixel probes match and the picture is still for `stable` frames. A few more frames are recorded so the marker blinks.
4. A failed or blank capture keeps the last good map.

- Captures run every `interval` frames (90), 10 frames after a `room` value changes and 12 frames after a fade to black, and only while `live` holds. On `menu` the map is dropped.
- The shadow starts with the live game's battery memory and gets it again after every save (some games keep the language there).
- The map is drawn at the largest whole scale on its own background colour. Larger changes cross-fade over 12 frames, and the panel is redrawn only on change.
- A capture costs about 80 ms on a worker at `nice 10` with the test cartridge, about 5% of one core. Real games open maps more slowly, so measure new profiles.

`tests/test_play.py` checks that the picture hash of every frame is the same with the companion off, in lockstep and racing the game.

## How the HUD moves

The live core gets a second mGBA software renderer (`play/src/core/mgba_split.c`) that mirrors every register, palette, VRAM and sprite write.

- It draws only the profile's HUD layers onto a key colour. While the `on` condition holds, the game's renderer leaves those layers out.
- Only drawing changes: the emulator state is identical with and without the split (checked by `tests/test_play.py`; set `RGDS_PLAY_ROMS` to include Super Circuit).
- `panel` boxes are placed in their slots at the largest whole scale, `trim` cuts to what was drawn, and `to_game` boxes go back onto the game screen.
- The scenery behind a HUD comes from a silent copy with only those layers, redrawn every ten seconds on its own thread.
- Without `panel` boxes the whole HUD is shown as wide as the panel takes it.
- Game Boy HUD bands use `strip`: the rows are cut from the game picture and drawn along the bottom screen, with no second renderer. With a shader on, the player names its texture to the bridge (`rgds_play_screen`); without that call the top screen keeps the whole picture.

Cost in a Super Circuit race on the RG DS: emulation 4.9 ms a frame alone and 5.3 ms split; drawing both panels in software takes 2.5 ms.

## Windows and panels

- The two windows take the launcher's Wayland roles (`org.rgds.top`, `org.rgds.bottom`).
- Each panel has its own window, renderer and GL context on one thread. Bind a panel's context for real (release, then make current) before touching it, and draw and present each window in one go (`use_panel` in `play/src/frontend/main.cpp`): SDL's idea of the current context drifts from EGL's on Mali.
- Renderer readbacks and the bridge's capture read the app's own buffers and hide such bugs. `tools/scanout.c` reads what the display controller scans out.

## Saves

Rules, enforced in `play/src/app/storage.cpp` and tested in `play/tests/play_tests.cpp` and `tests/test_play.py`:

- **Own folder.** Everything is under `userdata/emulators/rgds-play/` (`userdata/play/` for standalone tools). The DS library's files are never read or written.
- **Atomic writes.** `<name>.sav.writing` is fsynced, then renamed over the old file, on its own thread, when mGBA reports the write has settled.
- **Backups.** Each start keeps the previous save as `backups/<name>.sav.1`, `.2`, `.3`, unless nothing changed.
- **An unreadable save stops the start** rather than being replaced.
- **Import, never move.** With no save yet, `<name>.sav` or `<name>.srm` beside the ROM or in a `--save-source` folder is copied; the original stays.
- **Signals save too.** SIGTERM, SIGINT and SIGHUP exit through the same save path as quitting.

| What | Path (under `userdata/`) |
| --- | --- |
| Battery save | `emulators/rgds-play/saves/<system>/<rom name>.sav` |
| Backups | `emulators/rgds-play/saves/<system>/backups/` |
| Checkpoints | `emulators/rgds-play/states/` |
| Auto checkpoint | `library/<key>/auto-rgds-play.dss` |

All are included in **Back up all saves**. Core-specific save files are listed in [PLAY_CORES.md](PLAY_CORES.md), and player-facing save behaviour in [SAVES.md](SAVES.md).

A GBA/GB checkpoint is mGBA's state plus an extra-data block with cartridge RAM, without clock metadata. Loading puts the RAM in memory only; the battery file changes when the game next saves. Older machine-only checkpoints still load.

## RetroAchievements

The switch is per player (`achievements=1` in `ui.ini`), under Settings → Library → RetroAchievements.

- Sign-in runs `runtime/achievements.py login` once. The password goes on stdin and is never kept; the token is stored privately (`retroachievements.json`, and `retroachievements.token` in DSCore's "name, token" form).
- With the switch on, the runtime passes `--achievements`, `--achievements-helper`, `--achievements-badges` and `--achievements-list`.
- `play/src/app/achievements.cpp` runs rcheevos in softcore mode: identify by hash, evaluate every frame, reset progress on state load.
- Memory is read through `Core::achievement_memory` (rcheevos's GB/GBC/GBA maps for mGBA, `rc_libretro` for cores).
- The player has no TLS: requests go to `achievements.py serve` over two pipes (tab-separated requests, length-framed answers). If the helper dies, rcheevos keeps an unlock and resends it.
- Not supported: Pico, Amiga, Atari 5200, Game & Watch, PICO-8, ScummVM, Flash, EasyRPG and CHD discs.
- Unlocks and errors show as a card on the bottom screen (`frontend/achievement_toast.hpp`); `achievements.tsv` in the game's library folder feeds Game info.
- Not built: hardcore mode, leaderboards, challenge indicators.

Tests: `build/play/host/play-achievement-tests` (fake site) and `tests/test_achievements.py`.

## Building and testing

```bash
python3 tools/build_play.py host --fetch   # pinned mGBA, rgds-play, play-shot, tests
python3 tools/build_play.py device         # aarch64, glibc 2.17; run tools/engine_toolchain.py --fetch once
build/play/host/play-tests                 # unit tests
python3 -m unittest tests.test_play        # end to end on the test cartridge (needs Zig)
python3 tools/lint_companions.py           # every profile, see COMPANION.md
```

To put a build on the handheld, see [the device loop](DEVELOPMENT.md#device-loop). mGBA (MPL-2.0) is linked statically from the commit pinned in `tools/build_play.py`.

The test cartridge (`play/tests/testrom/`) is a homebrew GBA game with a title screen, twelve rooms, fades, a map on SELECT and an SRAM save. It has no Nintendo logo or BIOS data.

### play-shot

Runs a game headless from a script and writes both screens as one picture.

```bash
build/play/host/play-shot --rom GAME.gba --data /tmp/play --profiles play/profiles/gba \
  --fonts assets/fonts --script script.txt --out shots/
```

| Script line | Effect |
| --- | --- |
| `<frame> <buttons>` | held until the next line |
| `<frame> shot <name>` / `hudshot <name>` | screenshot / raw HUD layer |
| `<frame> capture` / `status` / `quit` | force a map capture / print status / stop |

Captures finish before the next frame, so runs repeat exactly; `--async` races them like the handheld. `--hashes FILE` and `--state-hashes FILE` write per-frame hashes, and `--bench` times each frame. `--core` and `--system` work as for the player, and `--drive` takes commands on stdin.

### The player

`rgds-play` opens one window per panel with two displays, else both stacked. On the RG DS it reads and grabs the pad's evdev device. Standalone, Home or Select+Start held for a second saves and quits.

Test inputs: `RGDS_PLAY_INPUT` (file of `FRAME BUTTONS` lines), `RGDS_PLAY_SHOTS` (folder for BMPs), `RGDS_PLAY_SHOT_EVERY` (frames, default 600), `RGDS_PLAY_QUIT_AT` (frame).

## Layout of `play/`

| Path | What |
| --- | --- |
| `src/core/` | `Core` interface, mGBA core and HUD split, libretro host |
| `src/companion/` | profiles, conditions, shadow capture, dock, rewind screen, team panels, views |
| `src/app/` | `Session` (one game), saves, timeline, achievements |
| `src/frontend/` | `rgds-play` (SDL2) |
| `src/ui/` | canvas, fonts, kit, bezels, colour |
| `src/tools/` | `play-shot`, `play-lint` |
| `src/reader/`, `src/media/` | manual reader and [media app](MEDIA.md) |
| `ruffle/` | the Flash core |
| `profiles/` | [companion profiles](PLAY_PROFILES.md) per system |
| `tests/` | unit tests and the test cartridge |
