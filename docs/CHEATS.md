# Cheats

Switch cheats on and off while the game runs, from the **Cheats** tile in the game menu (bottom row, beside the game
switcher). Which codes are on is remembered per game.

[Using the page](#using-the-page) · [DS database](#ds-the-database) · [Twin-stick DS games](#analog-controls-twin-stick-ds-games) ·
[Other systems](#other-systems-rg-ds-play) · [How it works](#how-it-works)

## Using the page

- **Tabs** (L/R or tap): **All** lists every code, **Groups** opens the database's groups (ungrouped codes sit under
  *Other cheats*; A opens, B returns), **On** lists what is on. A database without groups has only All and On.
- **Inside a group**, Left/Right steps to the next group. In a *One at a time* group, turning a code on turns the
  others off. In All and On, Left/Right moves a page of rows.
- **Search** (X) matches names and descriptions. Start lists the matches; B or changing tabs clears it.
- The top screen shows the focused group or code, its description, how many are on and the keys.
- **Notes** (entries without code words) cannot be toggled.

Codes stay on across checkpoints and restarts. Some change memory the game checks at start: if one does nothing, save,
return home and start again with it on.

## DS: the database

DSCore runs Action Replay codes from a `usrcheat.dat` file, the same one R4 cards use. It looks in this order:

1. `usrcheat.dat` beside your games (`Roms/NDS/usrcheat.dat`). Your own copy here wins.
2. `userdata/emulators/rgds-experimental/cheats/usrcheat.dat`. The release's database is copied here the first time; a
   file you put here is kept.
3. DSCore's fallback beside its configuration.

A game is matched by game code and header checksum. With no entry, or another emulator, the tile stays muted and says
why.

## Analog controls (twin-stick DS games)

About 200 DS games have `CPAD …` codes (shocoman's patches, see
[the technique notes](../dscore/docs/techniques/07-3ds-circle-pad-cheats.md)). They appear in the list even without a
`usrcheat.dat` entry.

While one is on, the left stick moves and, where the patch uses them, the right stick turns the camera or aims and
L2/R2 act as ZL/ZR. A game with both a plain `CPAD` and a `[with Nub stick, ZL and ZR]` code only does that with the
second. The right stick then stops moving the pen; touch works as always.

- **Metroid Prime Hunters** starts with `CPAD [with Nub stick, ZL and ZR] (upstream)` on: left stick walks, right stick
  looks, R2 changes visor. The one without "(upstream)" also puts weapons on the D-pad, Scan Visor on Select and Morph
  Ball on X. Turn it off and your choice is kept.
- A patch matches one exact ROM revision.
- A two-handheld (twin) session starts with every cheat off.

## Other systems (RG DS Play)

GBA, Game Boy, NES, SNES, Mega Drive, N64 and the other RG DS Play systems use libretro `.cht` files (the RetroArch and
libretro-database format). The file is named like the ROM without its extension
(`Metroid Fusion (USA).gba` → `Metroid Fusion (USA).cht`) and looked for in:

1. `userdata/play/cheats/<system>/`
2. beside the ROM
3. `userdata/play/cheats/`

Without one, the tile stays muted and says so. Codes are one flat list, switch live and are saved by name in
`userdata/play/cheats/<system>/<game>.on`. GBA and Game Boy run them in mGBA's cheat device; other systems hand them to
their core (`retro_cheat_set`), whose code formats apply.

## How it works

The engine's bridge writes the loaded codes (name, description, group, state) to `session/emulator.control.cheats` and
rewrites it after each change. The menu sends `cheat:<index>:<0|1>`; the bridge calls `rgds_set_cheat` between frames
and answers `cheat-on`, `cheat-off` or `cheat-failed`. RG DS Play exports the same `rgds_cheat_*` functions as DSCore.

DS choices are stored by name in `userdata/emulators/rgds-experimental/states/<GAMECODE>.cheats`, so a newer database
keeps them while names match. DSCore does not support `C2` and `C4` (native code injection) types; they are skipped
with a log line.
