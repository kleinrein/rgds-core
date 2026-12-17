# Artwork and game information

Fetch covers, descriptions, screenshots and manuals for your games. **Settings → Library → Artwork sources**, pick a
source, then **Fetch missing artwork**. It runs in the background, can be stopped, and keeps what it downloaded.

[Custom covers](#custom-covers) · [Sources](#sources) · [Fixing misses](#unmatched-games-and-corrections) · [Game info](#game-information-and-extra-pictures) ·
[Filtering](#filtering-by-game-information) · [ScreenScraper](#screenscraper-optional-with-your-own-account) ·
[Manuals](#manuals) · [How it works](#how-it-works)

## Custom covers

**CORE OS 0.9.4 and later** supports custom box art on every system. No account or internet connection is needed.

1. Open the folder containing the ROM and create a folder named `Imgs` (capital I).
2. Save your PNG inside `Imgs`. A 300×300 image works.
3. Match the ROM filename exactly, including capitalization, spaces and region tags. Replace only the last extension
   with `.png`. Use the filename on the card even if the library shows a different title.

| Game | Cover |
| --- | --- |
| `roms/nds/Game.nds` | `roms/nds/Imgs/Game.png` |
| `roms/gba/Favorites/Game (USA).zip` | `roms/gba/Favorites/Imgs/Game (USA).png` |
| `roms/pico8/Cart.p8.png` | `roms/pico8/Imgs/Cart.p8.png` |

For folder-based games such as ScummVM and unpacked EasyRPG games, use the game folder's name and put `Imgs`
beside that folder. For example, `roms/scummvm/Game/` uses `roms/scummvm/Imgs/Game.png`.

The library shows your PNG first and keeps the existing cover. **Fetch missing artwork** skips games with a matching
PNG. If you fetch a new cover, download one from RomM or choose a screenshot, remove or rename the PNG to see the
new cover. If the PNG won’t open, the library falls back to the existing cover or game icon.

## Sources

| Source | Account | How it matches |
| --- | --- | --- |
| **Automatic** (default) | None | GameTDB, then Libretro |
| **GameTDB** | None | The DS header's game code, also inside a ZIP with one game. Prefers the game's region |
| **Libretro** | None | File name, then a normalized title, then the header code via the No-Intro catalog. Refuses ambiguous matches |
| **ScreenScraper** | Yours | CRC32, size and file name, all systems ([below](#screenscraper-optional-with-your-own-account)) |

Only game codes, titles or checksums are sent; ROMs are never uploaded. Existing covers and titles are kept. Homebrew
may have no published cover.

## Unmatched games and corrections

The job shows how many games have covers, have no match or need retrying. **Review unmatched** lists the latter two.

For one game, use **Game options → Artwork**:

- **Matching title** supplies the title to search for.
- **Fetch artwork** retries that game. A failed replacement keeps the old cover.
- **Use ROM identity** clears your correction.

None of these rename files or move saves.

## Game information and extra pictures

For DS, GBA, GBC and GB, fetching can also collect:

| Setting | Default | Gives |
| --- | --- | --- |
| **Game info** | On | Developer, publisher, genre, release date, rating, players, online play, series, description |
| **Extra pictures** | Off (one more request per game) | Screenshots, title screens or both |

**Game options → Game info** shows pictures, facts and chips on the top screen and the description (your language, else
English) on the bottom. L/R, Left/Right or A change picture; Up/Down or a tap scrolls.

The title screen is fetched by default and is also a GBA/GBC/GB game's icon (else screenshot, cover, drawn cartridge).

## Filtering by game information

**Y** in the library opens the Filter sheet:

- Tiles for collection, browser layout, Jump to letter (L2), Search (R2) and Clear filters.
- Chips for played state, genre, rating, online play, has game info, publisher and developer, with counts.
- **Players** and **Released** range sliders: Left/Right moves a handle, A switches ends.
- X resets the filters, L/R jump between sections, **Show games** closes.

Filters combine, and search also matches developer and publisher. Games without a player count or year never match a
narrowed range.

## ScreenScraper (optional, with your own account)

Choose **ScreenScraper** as the source and enter your [screenscraper.fr](https://www.screenscraper.fr) username and
password. **ScreenScraper account**, at the bottom of Artwork sources, changes account or signs out.

One request per game fetches cover, details and pictures, paced to your account's limit.

- Cover: `box-2D` in the ROM's region, then world, Europe, USA, Japan.
- Games over 64 MB are matched by name and size. **Matching title** uses ScreenScraper's search.
- A game it does not know falls back to Automatic. A refused login or used-up daily quota does the same for the rest
  of the run, and the summary says so.

## Manuals

Every ScreenScraper run also saves each game's manual as `library/<game key>/manual.pdf`. See [MANUALS.md](MANUALS.md)
for reading it.

- Your own manual (beside the ROM, or `manual.pdf`, `manual.cbz` or a `manual` folder in the library) is never
  replaced. `manual.ini` records a download's size and CRC32; **Fetch artwork** renews it only while both match.
- A game with no manual is not asked again until **Fetch artwork** on it.
- Up to 64 MB each, skipped when less than 1 GB would stay free. Each counts against your quota.
- 3DS and Game & Watch games get none.

## How it works

- Requests to public providers are serial, at least 0.5 s apart, over verified HTTPS with host-restricted redirects
  and bounded size. Transient failures retry once; an unavailable host rests for a minute. Catalogs are cached 7 days.
- Covers are stored at up to 384 px on the longest side. Attribution goes in `info.ini` and shows on the top screen.
- `scraper.py index` reads DS banner icons and titles offline. Job results are in `artwork-status.ini` per game and
  `scraper/report.json`.
- DS game info comes from the GameTDB database (header code); GBA/GBC/GB from Libretro metadata (CRC32). Screenshots
  and titles come from Libretro's `Named_Snaps` and `Named_Titles`, as `snap.bmp` and `title.bmp`.
  `runtime/game_info.py` takes `--extras info,snap,title`.
- `info.ini` gains `info_title publisher genre release rating players online features franchise languages region
  info_provider synopsis_languages`; `developer` and `year` are filled only when empty, `title` never. Descriptions are
  `synopsis.<LANG>.txt`; `info-status.ini` records what was tried.

### ScreenScraper credentials

- `scraper.py login` takes the user's login on stdin and keeps it in `private/screenscraper-account.json` (0600).
  Only the username goes to `scraper/account.ini`.
- The build also needs developer credentials, from `SCREENSCRAPER_DEVID`/`SCREENSCRAPER_DEVPASSWORD`,
  `private/screenscraper-app.json`, or `runtime/screenscraper-app.json` (git-ignored, shipped by the release). Without
  them sign-in says it is not configured.
- The setting is saved as `artwork_provider=screenscraper`; an old `artwork_provider=3` becomes Automatic.
- `runtime/screenscraper.py` maps systems to ScreenScraper ids in `SYSTEMS`.
