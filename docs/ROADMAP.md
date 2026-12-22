# Roadmap

Open work, carried over from the old plan files. An item here is not a promise, and some may have been done since.

[DS and 3DS](#ds-and-3ds) · [Systems and companions](#systems-and-companions) · [Apps, store and media](#apps-store-and-media) · [Together](#together) · [Features](#features) · [OS and board](#os-and-board) · [Code](#code) · [Verify on hardware](#verify-on-hardware)

## DS and 3DS

- Re-run the DS frame-rate table on CORE OS, including the Hotel Dusk boot crash.
- Add the device PGO training scripts to the tree; measure the Balanced boost's battery cost.
- Tanuki3DS: build the Vulkan backend, turn `SPIKE_*` switches into settings, even out 3D Land's 30 fps pacing.
- [Pocket Native](3DS.md#pocket-native) still needs a kit version check and a frame cap in the RG DS menu.

## Systems and companions

- Rewind: keep moments on the card, merge with the Save gallery, translate its strings, add a hotkey.
- Ghosts (recorded input on the second screen) and speedrun splits.
- EasyRPG: map, party and story pages, touch menus, `.lsd` checkpoints, soundfont, titles and covers.
- Dreamcast: merge same-state polygons, skip unchanged bottom-screen presents.
- Companions: map pan, zoom and pins; more HUD games; fix the laggy Super Mario Kart road extension.
- RetroAchievements: hardcore mode, leaderboards, challenge indicators.

## Apps, store and media

- Store: packs, store games, listed entries (Moonlight, Syncthing), search, Kid install PIN, withdrawal.
- Store apps to consider: chess, radio, NitrousTracker ([licences](STORE.md)).
- Apps: sandbox, Lua runtime, `rgds app` tooling, packaged SDK.
- Ports: menu extras (save backups, controls, second-screen modes), update badges, upstream-drift guard.
- Ports: submit CORE OS support to PortMaster-GUI.
- Media: hardware decode, pinch zoom, comic panels, Jellyfin and SMB sources.
- Media: support CBR/CB7 or stop listing them (no RAR/7z support was found).
- Promo video: record a preview and decide what footage is allowed.

## Together

- DS local wireless: measure a race over the direct link (60 to 47 fps last time, over a router); try one game per
  handheld on that link; more than two players; GB link cable.
- Nearby: measure Pocket encounters range, closed-lid drain and return to deep sleep on both boards. Hosted Rooms.
- Beam: send from the game menu, optional saves, lower speed overhead.
- Network: phone setup page for places, uploads, LocalSend, RomM folder-based games and automatic save sync, Tailscale.

## Features

- Manuals: maps, picker, bookmarks, Game info button, upload, toggle hotkey.
- Profiles: time limits, volume cap, lock on wake.
- Saves: restore a whole backup, import from other emulators.
- Settings: one page table for Back and titles, then search and breadcrumbs; merge Default shader into System defaults.
- Quick settings in the in-game menu.

## OS and board

- Panels: move to mainline's jadard driver, keeping early power, sync and 60 Hz.
- Move the Plus to a mainline-based tree and `rgds-pad`, then drop the ROCKNIX joypad and its patches.
- Own U-Boot board instead of Quartz64's, with faster unpacking.
- Upstream the device tree and driver fixes.
- Lower the memory clock in Saver; verify RTC sleep checks before enabling them by default.
- Drop the stock-kernel PanVK build the release payload still requires.

## Code

- Run `play-lint` on CI.
- Port the remaining save, sleep and switcher tests, then delete `tests/reference/` and the Python launch plans.
- One shared SHA-256, `system_of` and fields reader; one systems table for launcher, runtime, Play and Python.
- Split the launcher into translation units and the largest files; share objects in `build_play.py`.
- Sort `tools/` into subfolders and clear root clutter.
- Remove stock-firmware branches left in the port code.

## Verify on hardware

- Sleep: drain over 30+ minutes; lid sleep and wake in a game under `rgds-run`.
- Plus: U-Boot I/O-domain and card-clock changes, deep sleep on battery.
- Test Pocket Native 0.7.1 on both RG DS models, including the shared menu, captures and in-game saves.
- Bluetooth: a real headset for each codec.
- Runtime: `update-auto` and `artwork index`.
- Systems: arcade (FBNeo, tall screen, two-monitor), DOS, Atari, WonderSwan, Neo Geo Pocket, Circle Pad Pro on 3DS.
- Companions: Pokémon Gold and Silver, and the 🧪 games in [GAMES.md](GAMES.md).
- Network and extras: SMB/SFTP, RomM, Beam (Wi-Fi off, lid close), DS reading mode, screenshots, Snake.
- Updating from a release without profiles.
