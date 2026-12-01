# EasyRPG (RPG Maker 2000/2003 games): plan

Status, 1 December 2026: phase 0 (spike) and phase 1 (a plain system) done and checked on the Mac; see [PLAY.md, EasyRPG](PLAY.md#easyrpg). Not yet built in the image VM, not on a handheld.

**Phase 1 left over:** an image build (the two packages have never run in Buildroot; ICU's size in the image is unmeasured), MIDI quality (FmMidi only, no soundfont measured), titles from `RPG_RT.ini` (the folder name for now), the title-screen cover, the "RPG Maker 2000/2003 games" subtitle (the Systems page has no subtitle line), the website's systems grid, and Beam sending a game folder (only a zipped game is one file).

The shelf is called **EasyRPG** (owner, 2026-12-01): it is the engine, as the ScummVM shelf is named after its engine, and it keeps KADOKAWA's "RPG Maker" trademark off the shelf. "RPG Maker 2000/2003 games" is the shelf's subtitle and a search alias.

RPG Maker 2000 and 2003 games (Yume Nikki, Ib, OFF, The Witch's House, Mad Father, Corpse Party's first version, thousands of fan games) run on [EasyRPG Player](https://easyrpg.org), an open reimplementation of RPG_RT.exe (GPLv3) with an official libretro core. It goes through RG DS Play like every non-DS system: same library, in-game menu, saves, statistics (see docs/PLAY.md).

The interesting part is not running the games. That is easy: 320×240, light on the CPU. The interesting part is that **EasyRPG is source, not an emulated machine**. We don't have to guess at RAM addresses the way the GB/GBA companions do. The core knows the map, every event, the party and every line of dialogue, and a small patch can hand all of it to Play. That gives RPG Maker games the best second screen on the device.

## What the libretro core does today (checked, 2026-12-01)

- **Saves:** the game's own `Save##.lsd` files. **No save states**, so no rewind and no netplay ([libretro docs](https://docs.libretro.com/library/easyrpg/)).
- **Input:** the libretro core reads the RetroPad and the analog sticks only. It reads no mouse, no pointer and no keyboard (see the spike below).
- **Latest release:** 0.8.1.1 "Stun – Patch 1" (June 2025).

## Spike results (phase 0, 2026-12-01, Mac)

EasyRPG Player 0.8.1.1 + liblcf 0.8.1 + fmt 11.1.4 + inih r58 were built as `easyrpg_libretro.dylib` (6.6 MB with no optional audio libraries; FmMidi is built in) and run in `build/play/host/play-shot --core … --system easyrpg`. EasyRPG's TestGame-2000, TestGame-2003 and TestGame-Maniac all boot, take A and reach their maps. The 320×240 picture fills the 640×480 top panel at exactly 2×.

- **The game's clock and sound come from callbacks Play doesn't implement.** The core advances time only in `RETRO_ENVIRONMENT_SET_FRAME_TIME_CALLBACK` and writes sound only in `SET_AUDIO_CALLBACK`. Under Play both are refused, so the game stood still on a black screen. The spike patch (`0001`, ~20 lines in `src/platform/libretro/ui.cpp`, kept with the Mac build in `.cache/easyrpg-spike/`) notes whether the frontend took each callback; when it didn't, `retro_run` advances one frame of game time and writes that frame's sound itself. That is frame-driven like every other core, which is what Play's audio pacing and fast-forward expect. This patch is needed whatever else we do.
- **No mouse in the libretro core, and no mouse in menus anywhere.** `platform/libretro/ui.cpp` polls the joypad and analog only. No EasyRPG build lets a click choose a menu item. `MOUSE_LEFT` and the mouse position are read only by event commands (Maniac Patch, Ineluki, Key Input Processing). So both halves of touch are our patch:
  - (a) feed `BaseUi::mouse_pos` + `Keys::MOUSE_LEFT` from `RETRO_DEVICE_MOUSE`/`POINTER`. This is small, and it is what the Flash-style pad needs for mouse games.
  - (b) hit-test `Window_Selectable` / `Window_Message` for taps in menus, battles and text. This is ours, as planned in `rgds_rpg_tap`.
- **No save states:** `retro_serialize_size` returns 0, as documented. Patch 0002 stays as planned.
- **Saves land in the game folder.** The libretro core never asks for the save directory. Patch: `FileFinder::SetSaveFilesystem` to Play's per-game save folder, the same thing `--save-path` does on desktop.
- **The system directory must be writable.** The core writes `easyrpg-player/config.ini` and `EasyRPG-Player.log` there. It reads the RTP from `<system dir>/rtp/2000` and `rtp/2003` (also from the core-assets dir), `wildmidi.cfg` from there, and the soundfont as `easyrpg.soundfont`. So EasyRPG gets a userdata system folder, not `/usr/share/libretro` (ScummVM's, which is read-only).
- **ICU is needed.** liblcf's `LIBLCF_WITH_ICU=OFF` leaves windows-1252 only, so Japanese, Chinese, Korean and Russian games would show broken text. Phase 1 builds ICU with a data filter (code-page converters + charset detection only) and measures what it adds to the image.
- **Every game is `RPG_RT.ldb`.** Play named the run's save `RPG_RT.sav` for all three test games, so the game's identity (library key, save folder, playtime) must come from its folder, as for ScummVM.
- **Mac build gotcha:** a Mono.framework install hands CMake an old `png.h` (1.4), and the core then fails with "Couldn't allocate PNG structure". Configure with `-DCMAKE_FIND_FRAMEWORK=LAST`. The rest of the recipe: `cmake`/`ninja` from a uv venv, ICU from Homebrew's `icu4c@79`, expat from the SDK, inih as a hand-built static lib, and `git submodule update --init builds/libretro/libretro-common`.
- **Not measured yet:** CPU on the A55s, FluidLite cost, and a real RTP game. These are phase 1 on the device.

## The two screens

### Which game makes use of a touch pad?

The touch pad makes sense, but only for some games. Vanilla RPG Maker 2000/2003 has **no mouse at all**: the games are played with arrows, Decision, Cancel and Shift. A Flash-style pad would sit idle for most of the library. Mouse games exist (Maniac Patch titles and point-and-click 2k3 games, more common in newer fan games), and for those the pad is the right tool, exactly as in Flash.

So the pad is **one page of the second screen**, opened first only for games that use the mouse. It isn't the whole second screen. For everything else, touch is used as follows.

### Top screen: the game, touched directly

- 320×240 → 640×480 is exactly 2×. The game fills the RG DS top panel with whole pixels and needs no bezel. On the Plus (1024×768), Whole pixels gives 3× with a thin border, and Sharp fill fills the panel.
- **Tap to walk** on the map: a finger on a tile walks the hero there (A* over the map's own passability, in the core patch). Tapping an NPC, door or chest walks next to it, turns to face it and presses Decision. A held finger keeps the hero walking towards it (a "follow the finger" mode, like DS Zelda). Any D-pad press cancels a walk, and so does a message window opening.
- **Tap in menus and battles:** a tap on a window item selects it, and a second tap on it confirms (Decision). No EasyRPG build does this (spike), so the patch hit-tests `Window_Selectable`. Mouse games get the finger as the mouse in game pixels (`pointer_in_pixels`, as Flash/ScummVM).
- **Tap a message window** = Decision (advance the text). This is the most common action in these games, and the touch target is huge.
- Same reader as Flash: `aim_top` in `play/src/frontend/main.cpp`.

### Bottom screen: four pages

Pages are switched with L/R tabs like other companions. Each game remembers the page it was left on (as the keyboard-first systems do).

1. **Map** (default for most games). The current map drawn whole from the game's own chipset at small scale, with the hero marked. Events are drawn as their own sprites, and transfer events (doors, stairs, map edges) are marked. The map's name comes from `RPG_RT.lmt`. Tap the map to walk (same path as the top screen), pinch or double-tap to zoom (the library zoom kinetics). This is the DS-RPG layout: picture on top, where-am-I below, and it stays useful in games with no mouse at all.
   - **Spoiler rule:** horror and exploration games (Yume Nikki) are about not knowing the map. Setting **Map: Explored only** (default) / Whole map / Off. "Explored" reveals tiles within a radius of where the hero has walked, kept per map in the game's save folder. This is the same idea as our Metroid II automap.
2. **Party.** Faces (the game's own FaceSet), name, level, HP/MP bars, conditions, gold and the in-game play time. It stays visible during battle, so the top screen keeps the fight and the bottom shows the team, as DS RPGs do. Tapping a member opens the game's status for them, if the patch can do it safely; otherwise the page is read-only.
3. **Story (text log).** Every message window the game shows, in order, with the speaker's face. It scrolls by flick (`kinetics.hpp`). Missed a line? It's here. The log is kept per game across sessions (`saves/easyrpg/<game>/log.txt`, capped).
4. **Pad & keys.** The Flash pad page, reused: `rpg_pc()` in `keyboard.cpp` beside `flash_pc`/`scummvm_pc`. The pad moves the mouse, with Left/Right click. The bottom row has Decision, Cancel, Shift, the arrows, then ABC → the PC keys page (numbers 0–9, + − * /, which RPG Maker 2003 key input processing reads). This page **opens first when the game uses the mouse** (the patch reports Maniac Patch / mouse commands in the database).

**Second screen** in Graphics stays as on every system: Companion (the pages above) · Info screen · Off · Swap screens. With Swap, the game is on the lower panel and is touched directly (useful for mouse games on the RG DS, where only the lower panel is touch); the pages then sit on the top panel without touch.

## How Play gets the game's state: the core patch

This is a package patch on EasyRPG Player (`os/buildroot/package/libretro-easyrpg/0001-rgds-hooks.patch`), read by Play through `dlsym` like the existing `retro_rgds_overlay_visible`, `PPU` and `PicoMem` hooks in `play/src/core/libretro_core.cpp`.

- `rgds_rpg_snapshot(struct rgds_rpg*)`: scene (map/menu/battle/title/message), map id, size, hero x/y/direction, a change counter, party (actor id, name, face file + index, level, hp/mp/max, states), gold, play time, the mouse flag, and the map name.
- `rgds_rpg_map(...)`: tile layers + passability for the current map, plus event positions/sprites/"is transfer". Sent only when the change counter moves.
- `rgds_rpg_tiles(...)`: a render of the map at 1 px per tile or at full chipset size into a buffer Play owns. This uses EasyRPG's own Tilemap, so autotiles and animation are right without Play redoing RPG Maker tile rules.
- `rgds_rpg_walk_to(x, y, act)`: path and walk. It is refused unless the scene is the map, no event is running and the hero can move.
- `rgds_rpg_tap(x, y)`: a tap on a window/message, in game pixels.
- Mouse: `RETRO_DEVICE_MOUSE`/`POINTER` fed into `BaseUi::mouse_pos` and `MOUSE_LEFT`, for Maniac Patch / mouse games.
- Save folder: `FileFinder::SetSaveFilesystem` to the folder Play passes.
- `rgds_rpg_messages(cursor, ...)`: message lines since a cursor (text, face, speaker if `\n[]`).
- Checkpoints: see below.

All are read once per frame on the emulation thread, after `retro_run`, so there are no locks.

## Saves, checkpoints and resume

Consistency means the shared Save/Load gallery, auto-save on quit, auto-load and quick resume, all of which need `retro_serialize`. The core has none, but EasyRPG can already write and read a full `.lsd` savegame, including the running event interpreters.

- **Patch 0002:** `retro_serialize` = write the current game as an `.lsd` into the buffer (plus BGM name/position). `retro_unserialize` = load it and enter the map scene. The size is ~10–100 KB.
- **Refused where `.lsd` can't hold the moment:** battle, shop, name entry and the title screen. `retro_serialize` returns false. Play already handles a refused state for DOS (`still_loading`, the previous checkpoint kept, quit writes `.skip`), and RPG Maker follows the same path. Quitting mid-battle resumes from the last map moment. The game menu's Save tile shows "Can't save during a battle" as a toast instead of failing silently.
- The game's own `Save##.lsd` files go to `userdata/emulators/rgds-play/saves/easyrpg/<game folder>/` (the core writes into the game folder by default; the patch sets the save folder per game, as for ScummVM) and are in **Back up all saves**.
- **Rewind:** possible on `.lsd` states but coarse (map moments only). The tile stays hidden at first (`rewind_tile_shown`, as Flash/ScummVM), and we decide after measuring the cost of a write.

## The library

- **System id `easyrpg`**, shown as "EasyRPG" with "RPG Maker 2000/2003 games" under it. The icon exists in `src/launcher/system_icons.hpp` under the key `rpgmaker` (aliases `RPGMAKER,EASYRPG`); its key becomes `easyrpg` and `rpgmaker` stays an alias.
- **Folders:** `/data/roms/easyrpg` (also `rpgmaker`, `rpg2000`, `rpg2003`). A game is a folder holding `RPG_RT.ldb` + `RPG_RT.lmt`, or a `.zip` / `.easyrpg` file (EasyRPG reads zips itself, so don't unpack, as with ScummVM's archives). `scan_system` lists folders as ScummVM's do.
- **Title:** `RPG_RT.ini` `GameTitle` (Shift-JIS/other code pages decoded), else the folder name.
- **Cover without scraping:** the game's own title screen (`Title/<name from the database>`), scaled. This works offline for every game, including fan games no scraper knows. ScreenScraper/libretro thumbnails are a check in phase 1, not something to count on.
- Favourites, Recents, Last played, playtime, game switcher, screenshots and Kid profiles all work as for every system. Return home ends the game (it is not a held game like Flash, and has no checkpoints until phase 4), so unsaved progress is lost; the game menu says to save from the game's own menu. There are no RetroAchievements (rcheevos has no RPG Maker) and no cheats.
- Removing a game removes its whole folder; Beam and Bring over move the whole folder; saves that came with a game (`Save*.lsd` beside it) are copied into its save folder on its first launch. Two games in folders of the same name share a save folder (as ScummVM's do).

## What the owner must bring: the RTP

Many games need the RPG Maker 2000 or 2003 **Run-Time Package** (the shared graphics and sounds). It is free to download from the publisher but not ours to ship.

- Folders: `<system dir>/rtp/2000` and `rtp/2003` (checked in the source, `filefinder_rtp.cpp`), in EasyRPG's userdata system folder.
- When a game asks for a missing RTP file, EasyRPG logs it. Play then shows one toast: "This game needs the RPG Maker 2000 RTP", with the upload QR (the port-files QR/web upload, reused) pointing at that folder.
- Many games ship standalone (RTP included) and need nothing.

## Music: MIDI

RPG Maker 2000 games are mostly MIDI. Their sound is the difference between "charming" and "ringtone".

- EasyRPG always has FmMidi (FM synth, cheap) and uses FluidSynth/FluidLite when it finds a soundfont (`easyrpg.soundfont` in the system dir).
- Phase 1 measures FluidLite on an A55 with a small freely licensed soundfont (TimGM6mb, ~6 MB, GPL) against FmMidi. Ship it if a game's music costs well under a core. GeneralUser GS sounds better but is ~30 MB against the 512 MiB OTA cap; it would be an optional download.
- Owner's own `.sf2` in the system dir wins.

## Buttons

| RG DS | RPG Maker |
|---|---|
| D-pad / left stick | arrows (stick as D-pad, `stick_as_buttons`) |
| A | Decision |
| B | Cancel / menu |
| X | Cancel (menu), the RPG_RT habit |
| Y | Shift (dash in many games) |
| L / R | second-screen page tabs |
| Select | EasyRPG's own settings (F1), hidden behind a long press |
| Start | the game's menu (Cancel on the map) |

Fast-forward through the shared menu (EasyRPG runs extra frames happily). Text-skip-friendly: holding A with fast-forward skips cutscenes.

## Phases

**0. Spike (Mac): done 2026-12-01, see Spike results.** Build the EasyRPG libretro core from tag 0.8.1.1 with liblcf on the Mac. Run [EasyRPG's TestGame](https://github.com/EasyRPG/TestGame) and one RTP game through `play-shot`. Answer:
- Does the libretro core take mouse/pointer, and do clicks select menu items?
- Where does it write saves, and what is the RTP folder name?
- Can liblcf be built without ICU? ICU is ~30 MB in the image. The CMake wiki lists it as required; read `option()` in liblcf's CMakeLists.
- Frame pacing at 60 Hz.

**1. A plain system (game on top, pad page below): done on the Mac 2026-12-01, leftovers listed at the top.**
- `os/buildroot/package/liblcf` and `libretro-easyrpg` (pixman, libpng, freetype/harfbuzz, libvorbis, opusfile, mpg123, libsndfile, speexdsp, fmt, libxmp, fluidlite; check what Buildroot already has), and `tools/check_cores` / image gates.
- `runtime/play_options.py` (SYSTEMS, folders, `engine_for`, `NO_CHECKPOINTS` until phase 4, shaders: Original only, `monitor` bezel list), `migrate.py`, `beam.py`, `screenscraper.py`/`public_artwork.py` (if a source exists), session `/data/roms/easyrpg`.
- Launcher model/games folder, title from `RPG_RT.ini`, title-screen cover, translations of the subtitle "RPG Maker 2000/2003 games" (26 locales; "EasyRPG" is a name, not translated), website systems grid.
- `keyboard.cpp` `rpg_pc()`, the button table and second screen opened on the pad.
- MIDI measurement and the soundfont decision.
- `docs/PLAY.md` "### EasyRPG", THIRD_PARTY (EasyRPG GPLv3, liblcf MIT).

**2. Core hooks (patch 0001)** and Play's reader. Unit test with TestGame in headless Play.

**3. The second screen pages:** Map (with Explored only), Party, Story, then tap-to-walk and taps on the top screen. New views in `play/src/companion/` (`rpg_map.cpp`, `rpg_party.cpp`, `rpg_story.cpp`), native-scaled Canvas for the Plus. `play_tests` shots at 640 and 1024.

**4. Checkpoints (patch 0002):** gallery, auto-save, auto-load and quick resume. Decide on rewind.

**5. On the handheld:** RG DS and Plus, real games (one RTP game, one standalone, one Maniac Patch mouse game, one Japanese), with a copy of userdata.

## Open decisions for the owner

1. ~~The system name~~: **EasyRPG**, decided 2026-12-01.
2. Ship a small soundfont in the image, or keep FmMidi unless the owner adds one?
3. The map's default: **Explored only** (no spoilers) or the whole map?
