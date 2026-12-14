# Writing companion profiles

A companion profile is a text file that tells [RG DS Play](PLAY.md) what to put on the second screen for one game. Profiles are data: adding or fixing one needs no rebuild.

[Files and matching](#files-and-matching) · [Syntax](#syntax) · [Addresses](#conditions-addresses-and-expressions) · [game and companion](#game-and-companion) · [map](#map) · [hud](#hud) · [party](#party) · [view](#view) · [board](#board) · [screens](#screens) · [Checking](#checking-a-profile)

## Files and matching

Profiles are `play/profiles/<system>/<NAME>.ini`, loaded from `gba`, `gb`, `nes`, `snes`, `md`, `sms`, `n64`, `zx`, `c64`, `gw`, `scummvm` and `arcade`. `gbc` games also match `gb` profiles.

| System | A game is named by (`codes =`) |
| --- | --- |
| GBA | 4-letter game code |
| GB, GBC | maker code, or the header title, upper case with `_` (`POKEMON_BLUE`) |
| libretro systems | cartridge CRC-32 without a dumper's header (`CRC_3FE272FB`) |
| SNES | also the cartridge's own name (`SUPER_METROID`) |
| Mega Drive, Pico | also the overseas name, 48 bytes at 0x150 (`SONIC_THE_HEDGEHOG`) |
| Files without a header name | the file name as a code (`Legend of Zelda, The (USA)` is `LEGEND_OF_ZELDA`) |
| Arcade | the set name (`PUNCHOUT`) |

The launcher's two-screens mark matches the same way (`src/launcher/dual_screen.hpp`). It knows N64 games by file name only, because summing a large cartridge would slow the library scan.

The second screen shows, in order of preference, a `[view]` whose `on` holds, a HUD or map, the `[party]` team, else the info screen. Add new games to [GAMES.md](GAMES.md).

## Syntax

```ini
[game]
title = Metroid Fusion
codes = AMTE                    # one or more codes

[companion]
live = mem8[03000BDE] == 01     # in gameplay: captures make sense
menu = mem8[02000000] == 0      # title/file screens: forget the map
room = mem16[02000002]          # values that change in a new room
interval = 90
```

- Lines are `key = value` in `[section]`s. `#` starts a comment at line start, or when standing alone after a value (so `#RRGGBB` works).
- `title` and `codes` are required. Unknown sections or keys and bad values are errors that name the file and line; the profile is skipped and the game still plays.
- Start every profile with a comment saying what the screen shows, where each address comes from and what was checked (the [lint](COMPANION.md) requires it).

## Conditions, addresses and expressions

A condition is one or more terms joined with `and`. All numbers are hex.

```ini
mem8[03000BDE] == 01
mem16[06003808] & 0FFF == 044 | 045
mem8[1:DCD7] != 00
mem8[FFF7] in 00..08
```

- Values are `mem8`, `mem16` or `mem32`, with an optional `& mask`, compared with `== a | b`, `!= a` or `in lo..hi`.
- Game Boy addresses can name a bank: `1:DCD7` is work RAM bank 1, `1C:590D` is ROM bank 1C. Use banks on Game Boy Color, which switches them mid-frame.
- Expressions (used by some views and `cursor_x/y`, `play/src/companion/expr.hpp`) add `f32[ADDRESS]` (a float's whole part), `+ - * / << >> & |` and parentheses with C precedence: `x = (mem8[EB] & F) * 100`.

### What addresses mean per system

The core's memory map is used where it has one, else:

| System | Addresses | Byte order |
| --- | --- | --- |
| NES | 0000-07FF, cartridge RAM at 6000 | |
| SNES | work RAM 7E0000-7FFFFF | |
| Mega Drive | 68000 work RAM FF0000-FFFFFF | big-endian |
| Master System | C000-DFFF | |
| N64 | RDRAM physical address, without the CPU's 80 (`0F69A4` for 800F69A4) | big-endian |
| ZX Spectrum | the Z80's 64 KiB as paged now | |
| C64 | 64 KiB RAM | |

On N64 a profile address's top bit marks a banked one, hence physical addresses. PicoDrive and mupen64plus store words in host order; the player corrects for it. FCEUmm crops eight rows of overscan top and bottom (256x224).

## game and companion

| Key | Meaning |
| --- | --- |
| `title`, `codes` | required |
| `system` | override the folder's system |
| `lightgun = yes` | port 2 is the light gun (NES Zapper); the game moves to the touch screen, and a tap aims and holds the trigger four frames |
| `mouse = yes` | port 1 is the SNES Mouse; the game moves to the touch screen |
| `cursor_x`, `cursor_y` | where the game keeps its pointer, so the mouse homes in on the finger |
| `live`, `menu`, `room` | conditions (`room`: a list of addresses) |
| `interval` | frames between map captures (at least 10, default 90) |
| `dim_when_unavailable` | `yes` / `no` |
| `note` | text saying what the second screen will show |

With `cursor_x`, the mouse moves half the way to the finger each frame and clicks only once there; A and B are the buttons and the D-pad nudges. Mouse games save the mouse position after the core's state (`RGMO`).

## map

A capture taken by the shadow copy ([how it works](PLAY.md#how-the-companion-finds-the-map)). `open` and `ready` or `pixels` are required.

```ini
[map]
release = 2                     # frames with nothing held before `open` (0-60)
open = START:4                  # buttons:frames, "-" for nothing, B+UP for both
timeout = 180                   # frames to wait for the map
stable = 3                      # frames in a row that barely change
max_diff = 640                  # pixels that may differ between them
ready = mem8[03000BDE] == 03    # memory says the map is up
pixels = 0,0=#9C9C9C 239,0=#9C9C9C
pixels_min = 0                  # probes that must match (0: all)
tolerance = 8
background = #9C9C9C            # empty colour (default: most common edge colour)
min_foreground = 12             # pixels that must differ from it
crop = 0 0 240 160              # x y w h kept
anim_frames = 8                 # frames recorded for blinking markers (1-32)
anim_step = 4
layers = 1F                     # BG0-3 and sprites drawn in the capture
```

`[map.<name>]` sections take the same keys plus a required `when`; the first that holds replaces `[map]`, which must also exist.

## hud

Moves the game's HUD to the second screen ([how it works](PLAY.md#how-the-hud-moves)). `on` is required.

```ini
[hud]
on = mem16[04000000] == 1F41    # the HUD moves
keep = mem16[04000000] == 1F41  # the last HUD stays up (paused)
bg = 1                          # BG layers that are HUD (bit 0 = BG0)
sprites = 0                     # sprites of this priority are HUD (`none`)
backdrop = game                 # game, theme, or #RRGGBB
panel = 140 64 100 96 > 136 84 488 380 trim   # HUD box > slot on a 640x480 panel
to_game = 104 0 33 29 > 4 4     # a HUD box put back on the game screen at X Y
```

| Key | Meaning |
| --- | --- |
| `moves_when` | the panel layout applies (racing, not results) |
| `bg_priority_below` | HUD = BG layers below this priority (1-4) |
| `map_cnt` | on only while some BGxCNT holds this value |
| `sprite_tiles = lo-hi [priority]` | sprites by first tile are HUD too |
| `window_effects_off` | no shading inside WIN0 (1) or WIN1 (2) on the game screen |
| `backdrop_layers` | layers the silent copy draws behind the HUD |
| `backdrop_rows` | only the rows above the horizon |

### Game Boy bands and two-picture games

```ini
[hud]
on = mem8[DB95] == 0B and mem8[FF4A] == 80
strip = 0 128 160 16            # x y w h: full width, at the top or bottom
```

| Key | Meaning |
| --- | --- |
| `strip_fill = yes` | the band fills the second screen's width (Super Mario Kart's course map) |
| `game_rows = N` | rows kept on the game screen while the band is off, to hide a gap between pictures |
| `extend = N` | draw N (1-200) more Mode 7 rows under the race view |
| `extend_sprites = ADDRESS` | the map's sprite table in RAM (OAM layout), stood on the extended road |
| `extend_places = X Y STEP COUNT` | exact racer positions (16.8, fraction byte first) |
| `extend_tiles = TILE ...` | first sprite tile of each racer, in the places' order |

`extend*` needs a core that exports its per-line Mode 7 record and PPU (`LineMatrixData`, `PPU`): our snes9x and the libretro buildbot's macOS build.

## party

With no map or HUD showing, a `[party]` section draws the team live: one card per member with icon, name, level, HP bar and status.

```ini
[party]
format = pokemon3               # pokemon1, pokemon2, pokemon3, goldensun, saga1, dwm1
count = 03004350                # member count (pokemon3) or party flags (goldensun)
slots = 03004360                # first member
icons = 083BBD3C                # ROM icon table (pokemon3, optional)
icon_palette_index = 083BC41C
icon_palettes = 083BC5D4
names = 1:DE41                  # pokemon1/2 nicknames
on = ...                        # optional condition
```

`format`, `slots` and (except `saga1`, `dwm1`) `count` are required. pokemon1/2 also take `dex_order` and `icon_kinds` (ROM tables). Icon tables are checked against the palette table's tags, so another revision shows no icons rather than noise.

## view

A screen the player draws itself, shown while `on` holds. Several `[view.<name>]` sections may sit beside `[view]`: the first whose `on` holds wins, and a view beats the team panel.

`alternative = yes` puts a view behind the **switch** (top right), which flips between it and the map or team; with nothing else to show it shows by itself. Only the first alternative shows.

| `format` | What | Keys |
| --- | --- | --- |
| [`board`](#board) | status cards of numbers from memory | `tile1`..., `art.NAME`, `heading`, `covers_hud` |
| `pokemon_battle` | opponent and your four moves | `generation`, `player`, `enemy`, `player_name`, `enemy_name`, `move_names`, `moves`, `type_names`, plus `[party]` icon keys |
| `mosaic` | map pasted from the game's own picture | [below](#mosaic) |
| `grid` | automap of a grid dungeon | [below](#grid) |
| `trace` | course map from where you drive | [below](#trace) |
| `course` | Mode 7 course from above | [below](#course) |
| `route` | forking stages (Out Run) | `stage`, `levels`, `clock`, `last`, `total` |
| `events` | multi-event competition | [below](#events) |
| `metroid2` | Metroid II automap from ROM level data | `level_bank`, `screens`, `metatiles`, `edges`, `camera`, `samus`, `solid_below` |

Views that remember things keep them beside the save: mosaic `RGMS`, grid `RGGR`, trace `RGTR`, events `RGEV`, route `RGRT`. The exact key forms are in the comment at the top of each `play/src/companion/<format>.cpp`.

The computer-system keyboard and the console keypads need no profile ([SYSTEMS.md](SYSTEMS.md)). Because they count as the alternative, profiles for those systems keep their boards as plain views.

### mosaic

The playfield is pasted at the world position the game reports, one map per `area`, with the player blinking on it.

| Key | Meaning |
| --- | --- |
| `x`, `y` | where the frame's top left is in the world (expressions) |
| `area`, `when` | one map per value; paste only while true (not mid-scroll) |
| `native`, `crop` | the frame the numbers are for; the playfield in it |
| `player_x`, `player_y` | marker, in world pixels |
| `scale`, `zoom`, `every` | world pixels per map pixel; minimum panel zoom; frames between pastes |
| `lag` | frames (up to 3) the picture trails `x`/`y`, for games that scroll in vertical blank |
| `source = plane a\|b` | Mega Drive: draw from the tile plane and sprites, not the picture (with `plane_crop`, `plane_offset`, `skip`..`skip4`, `player_box`) |
| `name`, `name.N` | the corner chip |

A one-colour playfield (a fade) is never pasted. Without `lag`, games like Sonic show seams.

### grid

Squares are drawn once seen: the corridor ahead (`sight` squares, stopped by anything not open) and those beside each step.

Keys: `cells`, `size`, `position` (y high nibble, x low), `facing` (0 up, 1 right, 2 down, 3 left), `level`, `type_mask`, the hex kinds `open`, `wall`, `up`, `down`, `door`, `sight`, `name`/`name.N`.

### trace

The first lap paints the road, later laps run on it; one map per `course`.

| Key | Meaning |
| --- | --- |
| `x`, `y`, `course`, `when` | place, map per value, when to trace |
| `wrap_x`, `wrap_y` | hex periods where coordinates count round |
| `width` | road width in game units (hex, default 40) |
| `path`, `path_count` | the game's own computer-driver path: draws the whole road at once, with a start line |
| `path_left`, `path_right` | edges, point for point |
| `path_stride` (decimal, 8), `path_x`, `path_y` | layout of signed 16-bit points |
| `racers`, `racer_exists`, `racer_x`, `racer_y`, `racer_rank`, `racer_lap`, `racer_kind`, `laps` | every racer on the map with standings |
| `faces`, `face.N` | racer faces from the ROM |

With `path`, driving paints nothing. See the top of `trace.cpp` for the value formats.

### course

```ini
[view]
format = course
on = mem8[7E10C1] in 7F..84
sprites = 7E0420                 # map sprite table in RAM (OAM layout)
places = 7E1017 7E101B 100 8     # X, Y (16.8, fraction first), step, count
tiles = 180 184 ...              # each racer's first kart tile
ranks = 7E10E6 2                 # place from 0, times this divisor, same step
lap = mem8[7E10C1] - 7F
laps = 5
```

The first place is the player's. A tap cycles whole course, close-up turning with the player, then the game's own lower picture (the `[hud]` band).

### events

Keys: `players`, `event`, `names` (`;` separated), `records` (address, size), `record_name`, `record_score`, `record_medals` (gold, silver, bronze counts: 5, 3, 1 points), `best` (address, size), `best_name`, `best_score`.

## board

```ini
[view]
format = board
on = ...
heading = Wario
tile1 = Coins | bcd A97A 2 art coin
art.coin = gb 11:73F0 1x1
```

Tiles are `tileN = Label | kind ADDRESS SIZE [options]`, drawn in number order.

| Kind | Value |
| --- | --- |
| `bcd ADDRESS BYTES` | two digits a byte, first byte highest (`low`: little-endian word) |
| `num ADDRESS SIZE` | little-endian (`big`, `mask HEX`) |
| `bits ADDRESS BYTES` | count of set bits, up to 32 bytes |
| `count ADDRESS BYTES is HEX` | bytes holding one value (inventory slots) |
| `hud X Y W H` | a piece of the GBA HUD split, trimmed and enlarged |

| Option | Effect |
| --- | --- |
| `div N`, `times N`, `plus N` | adjust the value |
| `of N`, `max ADDRESS` | add a meter (up to 16 bits with an icon: a row of them) |
| `wide`, `tall` | a whole row; twice as high |
| `icon NAME`, `art NAME` | badge from `play/src/ui/icons.hpp` or the game's tiles |
| `page NAME` | put tiles on touch tabs |
| `tiers`, `names` | named steps from `tiersN = 300 Birdhouse; 10072 Tree trunk` |
| `clock` | show a two-byte `num` as 18:05 |
| `or X Y W H` | another place for a `hud` piece; the first drawn box is shown |

- `heading`, `heading_art` or `heading_icon` title the board. `proper = A; B` lists the game's own names, which stay untranslated.
- `art.NAME = gb BANK:ADDRESS COLSxROWS` (up to 16 tiles, `clear N`) or `art.NAME = hud X Y W H`.
- `covers_hud = yes` shows the board in place of the HUD rather than above it. A GBA HUD board claims only its boxes; dialogue, boss bars and messages go back onto the game screen, and it waits until something is drawn in them.

## screens

Splits one picture over both panels, for Game & Watch scans and arcade cabinets.

```ini
[screens]
top = 0 -82 606 454             # x y w h of the picture; past its edges is black
bottom = 0 372 606 454          # optional "from to": the columns it keeps
same = A+B                      # one-button machine: either of the pad's
touch = 496 416 48 40 L         # that area is that button, under a finger
```

| Key | Meaning |
| --- | --- |
| `match = W H` | apply only to frames of this size |
| `pad = plain\|machine` | `plain` passes the pad through |
| `tall = yes` | one tall screen over both panels; `top`/`bottom` not needed |
| `pointer`, `stretch` | `yes`/`no`; a scale factor of at least 1 |

`play/profiles/gw/` is generated by `tools/gw_layouts.py`, which measures each machine with the core; six dark LCDs are hand-read (`LCD_BY_HAND`). Profiles match by CRC, so another build of a simulator gets the whole machine on the top screen.

## Checking a profile

1. `python3 tools/lint_companions.py` checks the [screen rules](COMPANION.md).
2. Take shots with [`play-shot`](PLAY.md#play-shot) and a real save. A parse error is printed with file and line.
3. Add the game to [GAMES.md](GAMES.md), marked 🧪 until checked with the game.

### Tools

`tools/play_gobot.py` drives a GB, GBC or GBA game, tells menus from play, presses the right buttons, reads memory and saves a picture per step (needs Pillow).

```bash
python3 tools/play_gobot.py --rom GAME.gbc --profile gb --script steps.txt --out shots/
```

`poke ADDRESS BYTE...` (in scripts and `play-shot --drive`) writes memory to set up a scene. The player itself never writes.

`tools/play_drive.py` races Mario Kart: Super Circuit from a checkpoint, printing HUD changes with shots. Its `inputs.txt` replays the race through the real player, which logs each HUD change with the probe values.

Opening quirks: the Oracle games start with an attract demo (title, language, file, new game, name, message speed). Link's Awakening DX confirms the name with START, then picks the file on PLAYER SELECT.
