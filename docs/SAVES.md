# Saves and checkpoints

Saves live under `userdata/` and survive application updates.

[Two kinds of save](#two-kinds-of-save) · [Checkpoints and starting](#checkpoints-and-starting) ·
[Save points and other files](#save-points-and-other-files) · [Low memory](#when-memory-runs-low) ·
[Save gallery and backup](#save-gallery-importexport-and-backup) · [Resume after power off](#resume-after-power-off) ·
[Locations](#locations) · [Importing by hand](#before-attempting-a-manual-import) · [How it works](#how-it-works)

## Two kinds of save

- **In-game (battery) save:** what the game's own Save command writes. Raw DS cartridge saves can sometimes move
  between emulators, but wrappers, sizes and names differ, so an extension alone proves nothing.
- **Checkpoint (save state):** a snapshot of one emulator's memory. It belongs to the emulator that made it, and even
  an update to that emulator can break it. Never load another emulator's `.dss`.

**Changing emulators does not transfer progress**, and there is no conversion feature. Keep using the game's own Save
command as well: a successful menu save proves a state file was written, not that the game's battery save works.

## Checkpoints and starting

**Settings → Library → Starting games** has two settings:

- **When a game starts:** Continue, Ask each time, or From the start. Each system can choose its own
  (`system-defaults/<system>.ini`, `start=continue|ask|over`).
- **Save when you leave:** auto-save on Return home.

After [playing together](NETWORK.md#playing-together) for a minute or more, an older checkpoint would undo what you did.
The next start asks whether to continue from it or start over, until you save a newer one.

## Save points and other files

A 3DS checkpoint fits only the [updates and mods](3DS.md#updates-extra-content-and-mods) it was made with. **This is
new and not tried on a handheld yet.**

- When you have changed them, the start asks: **Continue as it was**, or **Start with the new files** from the title
  screen. Neither touches your in-game saves.
- The checkpoint is kept with the copies before launch before anything can replace it.
- If the files it needs are gone, the game does not start and says so. Put them back, or start with the
  new files. A Little kid's profile, which is asked nothing, starts with the new files.
- A gallery slot made with other files is refused before anything is saved or loaded.
- New extra content never gets in the way. Removing extra content the checkpoint uses does.
- A game without updates, extra content and mods saves exactly as before, so an older version can still read it. A
  checkpoint made with them needs this version or later. An older one sets it aside without loading it.

## When memory runs low

**New, not tried on a handheld yet.** A heavy game can use up the memory. The handheld then saves the game and returns
to Home instead of letting it be stopped. Press A on the game to go on. If the checkpoint fails, or the game keeps none,
it goes on and asks you to save in the game.

## Save gallery, import/export and backup

Open **Game menu → Save checkpoint** or **Load checkpoint** while playing, or **Game options → Save gallery** from the
library. Each game and emulator has nine slots with a preview and timestamp.

| Button | Does |
| --- | --- |
| **A** | The page's action: *Save here*, *Load*, or (library) *Export*. Replacing or loading asks first |
| **X** | Delete the slot, after asking |
| **Y** | In game: Export slot, Undo last slot change, Undo last load. Library: Import into this slot, Undo, Import help |

- **Undo last slot change** reverses the latest save, replace or delete.
- **Undo last load** restores the progress you had before loading.

**Export** writes a `.rgdssave.zip` to `userdata/exports/`. To import it elsewhere, copy it to that installation's
`userdata/imports/`, open the game's gallery and choose **Y → Import into this slot**. The import checks the ROM hash,
emulator and checksum, and refuses another emulator's state.

**Settings → Library → Back up all saves** (with no game running) makes a ZIP in `userdata/exports/` with slot history,
checkpoints, native saves of every profile and a SHA-256 list. It leaves out games, BIOS and network passwords. Copy it
off the card. There is no whole-backup restore; unpack it by hand.

## Resume after power off

Turn on **Settings → System → Startup → Resume after power off**, return home with a successful save, then power off
from RG DS Core. The next start opens that game once.

A failed attempt is not repeated, starting another game cancels it, and an update's first boot opens the launcher
instead. A crash or forced power loss creates no resume ticket.

## Locations

All paths are under `userdata/`. Another profile has the same paths under `userdata/profiles/<id>/` and starts empty
([PROFILES.md](PROFILES.md)). Ports keep saves in their own folders, and loose C64/ZX disk images are written in place;
both are shared by all profiles.

| Save | Where |
| --- | --- |
| DS in-game | `emulators/rgds-experimental/saves/<ROM basename>.sav` |
| DS native states | `emulators/rgds-experimental/states/` (by game code) |
| DSiWare | `.../saves/<GAMECODE>.pub` and `.prv`, photos in `saves/dsi-photos`, SD card in `.../dsi-sd/` |
| GBA, GB and other RG DS Play systems | `emulators/rgds-play/saves/<system>/`, states in `emulators/rgds-play/states/` |
| PS1 memory cards | `emulators/rgds-play/*.mcd` |
| PlayStation 2 (`.iso`, `.cso`, `.chd`, `.elf`) | `emulators/rgds-play/armsx2/memcards/` (in-game saves only) |
| PlayStation 2 (other formats, Play!) | `emulators/rgds-play/home/Play Data Files/vfs/mc0/` and `mc1/` (in-game saves only) |
| PSP | `emulators/rgds-play/PSP/SAVEDATA/`, states in `PSP/PPSSPP_STATE/` |
| 3DS (Tanuki3DS) | `emulators/rgds-play/3ds/.local/share/Tanuki3DS/3ds/{savedata,extdata,sdmc}` |
| 3DS updates and mods that are on | `library/<game key>/addons.ini` (nothing there means the usual choice) |
| 3DS cheats, your own and which are on | `emulators/rgds-play/cheats/3ds/` |
| 3DS ([Pocket Native](3DS.md#pocket-native)) | `emulators/pocket-native/<title id>/` (save in the game, no RG DS checkpoints) |
| Auto-save checkpoint | `library/<game key>/auto-<engine>.dss` |
| Gallery slots | `library/<game key>/slots/` |
| Copies taken before each launch | `save-history/` |
| Resume-after-power-off ticket | `resume/` |

Retired DS emulators (DraStic, DSperate, melonDS) keep their folders under `emulators/`. No game starts in them, but
they are included in backups.

## Before attempting a manual import

1. Save in the game, exit, and back up both the source and destination save folders. Never edit files while a game runs.
2. Use the same game, region and revision, and check the raw save format and size. Do not just rename a `.dsv` or a
   state to `.sav`.
3. Turn auto-load off for the first start, or an old checkpoint can undo the imported save.
4. Check progress in the game's own Load screen, save, exit and start again.

## How it works

- **Auto-load** picks the newer of RG DS Core's checkpoint and DSCore's own `<GAMECODE>.auto.dss` (the former wins a
  tie). A newer in-game `.sav` beats both, so progress is never rolled back.
- A native state is only used when its header matches this ROM (game code, header and size). Unmatched files are kept
  and the game starts normally.
- The **game key** comes from the game's path (the ZIP's path for archives). Renaming or moving a game changes it.
- Replaced native manual slots are kept in `library/<game key>/manual-state-backups/<engine>/`.
- **3DS:** a checkpoint made with updates, extra content or mods carries the list of them at its end
  (`src/platform/ctr_content.hpp`). The menus and the start compare it with the files that are on, and the engine checks
  again before it changes anything.
- **After a session** `library/<game key>/session.ini` holds the time it ended. A checkpoint older than that is not
  loaded without asking. The next checkpoint removes the file.
- **Low memory** (`src/runtime/memory_guard.hpp`): three readings in a row with less than 128 MiB available, and swap
  missing, nearly full or the system stalling. Nothing in the first 20 s of a game. If the save fails, the game goes
  on, and the next try waits until 192 MiB were available again or half of what was left is gone.
- Slot objects are immutable, checked by SHA-256 and never pruned.
- **Copies before launch** (`runtime/save_guard.py`): the last 10 distinct in-game saves and 2 resume points per game,
  plus those found by each of the last 4 updates and, for 3DS, before each of the last 4 changes of updates or mods
  (`content-…`). `save_guard.py DATA` lists them; `save_guard.py DATA restore C` puts
  one back.
