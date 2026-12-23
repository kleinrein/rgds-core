# Companion screen rules

The second screen looks like the launcher, follows the Theme settings, speaks every launcher language, takes touches and reads at a glance. These rules hold for every [profile](PLAY_PROFILES.md), and `tools/lint_companions.py` (with `play-lint`) checks them.

[Look](#look) · [Touch](#touch) · [Motion](#motion) · [Usefulness](#usefulness) · [Modes](#second-screen-modes) · [DS games](#ds-games) · [Lint](#running-the-lint)

All screens are drawn with the kit (`play/src/ui/kit.hpp`), so a rule changed there changes everywhere. *(lint: …)* marks what is checked.

## Look

1. **The launcher's settings.** Colour mode, accent, high contrast, grid, Typeface, Icon style and Animations come from `userdata/preferences.ini` and `ui.ini` via `src/launcher/settings.hpp` and `accent.hpp`. No theme colour literals in a view; game colours (type chips, HP bars) are fine if their ink passes contrast.
2. **The DS ground.** Start every screen with `backdrop()`: 20 px tiles (Grid) or faint ruling (Plain).
3. **Cards, not boxes.** `card()`, `raised()` (glossy pill), `sunken()` (empty), `meter()`. Radius 14 for cards, 12 for icon boxes and tiles, h/2 for pills.
4. **Launcher units** on the 640x480 panel: 24 px side margins, 12 px gaps, 44 px icon badges.
5. **No screen filter.** Shaders filter the game picture only.
6. **Baked text sizes only:** 16, 20, 24, 28, 36, one atlas texel to a pixel. Pixel classic draws 5x7 dots at whole scales (`launcher/pixel_text.hpp`). *(size)*
7. **Readable:** 4.5:1 contrast (3:1 from 24 px); 7:1 and 4.5:1 with High contrast. *(contrast)*
8. **Inside the glass:** text 8 px clear of edges, never overlapping text. *(edge, overlap)*
9. **A badge for every number:** `icon NAME` (launcher glyphs plus `tools/build_play_icons.py`) or, better, the game's own art (`art NAME`). *(static)*
10. **Short labels:** at most 18 characters, sentence case, the game's words; at most 8 tiles a page and 3 pages. *(static)*
11. **Translatable words.** Headings, labels, page and step names go through `assets/locales/*.tsv`. Proper nouns are listed in `proper = A; B` and left as written.

## Touch

12. **The bottom panel is a touch screen.** Under RG DS Core the bridge forwards it; standalone the player reads it (`src/platform/touch.hpp`); on a desktop the mouse stands in.
13. **Targets at least 48x48.** *(target)*
14. **Corners belong to the system:** dock button bottom right, switch top right. No text there. *(corner)*
15. **Nothing important on a careless tap.** Return home is held (1 s, a ring fills). Game menu and switcher open on a tap, as they only pause. A dimmed or turned-off screen's first touch only wakes it.

## Motion

16. **Follow the Animations setting.** Off: everything is instant. On: short (about 260 ms), easing out.
17. **Low-key when idle:** the dock button fades after 4 s; open controls close after 15 s.

## Usefulness

18. **Show what the game hides:** coin bank and treasures, Pokédex and badges, seashells and instruments. Don't repeat the status bar unless replacing it (`covers_hud`). Never a dimmed game copy behind a HUD: a GBA HUD becomes a board of `hud` tiles, only while really in play.
19. **The right screen for the moment:** use `on` for course, world map, battle or team, and `alternative = yes` for a board behind the switch.
20. **Facts with sources:** each profile's top comment says what it shows, where each address comes from and what was checked. *(static)*
21. **Verified, or said not to be:** `play-shot` or `tools/play_gobot.py` shots with a real save, plus the lint's `--shots` in all four looks, before shipping.

## Second screen modes

| Mode | What it shows |
| --- | --- |
| Companion | the profile's screen and the dock button |
| Info | game name, session time, clock, battery, Menu, Switch, Return home (held), brightness, Turn off screen; the game keeps its whole picture |
| Off | nothing; HUD bands and splits stay on the game |
| Swapped | companion on top (no touch), game below |

- Keyboard, keypad, VMU and 3D pages are described in [SYSTEMS.md](SYSTEMS.md).
- The dock also has **Rewind** ([REWIND.md](REWIND.md)). Menu, switcher and home use the runtime's triggers beside the control file (`emulator.control.game-menu`, `.menu`, `.home`), so Return home saves first.
- A port's second screen (`rgds-launcher --port-menu`, `src/launcher/port_menu.hpp`) has the same controls in the launcher's drawing. PortMaster keeps install progress there instead.

## DS games

The nine DS Pokémon games (Diamond to White 2) have a companion of their own in DSCore. It opens from **Companion** in the
game menu. After the first time there is also a small button in the top right corner of the touch screen.

- **Battle:** who is out against you, what it is weak to, and how hard each of your moves hits it. It comes up when a
  battle starts.
- **Team:** your party with levels and health. Tap one for its moves, ability and item.
- **Pokédex:** every species in the cartridge, with types, weaknesses and base stats.

While it is open, both DS screens are on the upper panel and you cannot touch the DS bottom screen. The three buttons at
the top right turn the corner button on or off, switch between both screens and one large upper screen, and close it.
The choices are kept for each player (`ds-companion.ini`).

**Only the US HeartGold has been checked.** The other games follow the published formats; if one keeps its files
elsewhere, names or pictures are missing, but nothing in the game changes. Type names in Black, White and their sequels
are in English. There is no map yet.

How it works:

- `play/src/ds/cartridge` reads files out of the player's own cartridge; names, types and icons come from there, so any
  language works and nothing of the games ships with RG DS. The type chart is our own table.
- `play/src/ds/pokemon_team` finds the teams in memory by their format and checksum, not by address. A battle is on
  while the other side has a second copy (and, in generation 4, an open record of who is fighting).
- `play/src/ds/pokemon_screen` draws. `src/platform/ds_companion.hpp` runs it on a low priority thread in the bridge,
  looks at memory twice a second and never writes to the game.

Tests: `tests/test_ds_companion.py`, on a made-up cartridge and battle.

## Running the lint

```bash
python3 tools/lint_companions.py            # static checks, then play-lint (builds it if needed)
build/play/host/play-lint --profiles play/profiles/gb --profiles play/profiles/gba \
  --fonts assets/fonts --shots /tmp/lint
```

`play-lint` draws every view, team, title card and dock against a fake core (reads answer zeros, then 0x99), with each `on` forced true and every board tab, in four looks: light, dark with accent, high contrast, and Pixel classic with simple icons and no grid. `tests/test_companion_lint.py` runs both.
