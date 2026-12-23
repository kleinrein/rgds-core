# Cheats

Switch cheats on and off while the game runs, from the **Cheats** tile in the game menu (bottom row, beside the game
switcher). Which codes are on is remembered per game.

[Using the page](#using-the-page) · [DS database](#ds-the-database) · [Twin-stick DS games](#analog-controls-twin-stick-ds-games) ·
[Nintendo 3DS](#nintendo-3ds) · [Other systems](#other-systems-rg-ds-play) · [How it works](#how-it-works)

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

## Nintendo 3DS

**New, not tried on a handheld yet.**

A list with codes for about 640 games comes with the 3DS engine. It is made from
[Sharkive](https://github.com/FlagBrew/Sharkive), and nothing is downloaded while you play. Nobody has checked all of
those codes. The list is matched by title ID, so a code can also be for another region or version of the game.

**Your own codes** are the first group, *Your codes*. Send a `.txt` file from **Game options → Updates & mods → Add
files**, or put it on the card. The first of these that exists is used:

1. `userdata/emulators/rgds-play/cheats/3ds/<title ID>.txt`
2. `userdata/emulators/rgds-play/cheats/3ds/<ROM name>.txt`
3. `<ROM name>.txt` beside the game

The file is the text form of Gateway and Luma codes, up to 1 MB and 2,000 codes:

```text
[Infinite coins]
*What it does, in a line of its own
0065C50C 000F423F
D2000000 00000000
```

- A code the engine cannot run (types F, C1, C2 and DF, or a mistyped line) is listed as **This code can't be used here.**
- Some codes only act while you hold buttons. The name usually says which.
- With a [game update](3DS.md#updates-extra-content-and-mods) on, a built-in code may be for the game without it.
- If the game stops within a minute after a code begins to act, that code is off at the next start, and the page says
  so. When they all began at the start of the game, all are off. They stay off, also after a run that ended well, until
  you switch a cheat. Those you do not switch on again are then forgotten.
- [Playing together](NETWORK.md#playing-together) starts with every cheat off.
- A cheat can spoil a save inside the game. The [copies before launch](SAVES.md#how-it-works) are the way back.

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
keeps them while names match. 3DS choices are in `userdata/emulators/rgds-play/cheats/3ds/<title ID>.on`, by a checksum
of name and code. `<title ID>.trying` beside it lists the cheats to leave off if the run stops now. DSCore does not support `C2` and `C4` (native code injection) types; they are skipped
with a log line.
