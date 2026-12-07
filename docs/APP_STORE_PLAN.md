# App store: the plan

Status: 2026-11-30. Nothing is built. Code facts were read from `develop` that day.

The goal: a **Store** tile on Home where people get apps, small games, streaming clients and content packs, and an
**Apps** system in the library where what they installed lives. The device should be worth having before the owner
has a single game, and our own apps should prove that the app format (`docs/APPS.md`) is enough for anyone.

## 1. What it is

- **Store on Home.** The Store takes the Sound toy's tile. The Sound toy is not removed: it moves to the Apps shelf as
  a built-in app (section 4).
- **Apps as a system.** Installed apps get their own shelf, `apps`, beside the game systems. Today they are filed
  under Ports; Ports goes back to being games. Covers, Recents, playtime, Game info and the switcher come for free.
- **Three kinds of entries.**
  - **Ours**: written by us, built by our CI, hosted by us, signed with our key. Calculator, Clock, Notes and so on.
  - **Listed**: someone else's program, downloaded from the author's own release. We list a reviewed version; we
    do not rehost it. PocketTube, Moonlight, Syncthing. Never from PortMaster (section 9).
  - **Content packs**: themes, wallpapers, bezels, startup sounds, shader packs, free books and comics. Not programs.
- **Built in, not in the store.** Media (videos, books, music), the music player, PictoChat and the Sound toy ship in
  the image. The store never makes them optional.
- **Built in, not in the store.** PocketNative (3DS games recompiled ahead of time) ships in the OS image as a 3DS
  engine: a game whose own build sits in `roms/3ds/Pocket Native/` runs on it, Tanuki3DS stays selectable per game.
  Those builds are made by the owner from their own dumps and cannot be distributed, so the store has nothing to
  offer for it (`docs/POCKET_NATIVE_PLAN.md`).

Not in scope: paid apps, accounts, ratings or reviews by users, a web store front.

## 2. What the code forces

| Finding | Where | Consequence |
| --- | --- | --- |
| An `app.ini` is filed under the Ports system | `src/launcher/model.hpp:287` (`system_for_path`) | A new `apps` system in `systems()` (`model.hpp:103`), its own scan of `/data/apps` |
| Ports launch through the PortMaster core id | `src/launcher/game_launch.hpp:61` | `apps` launches the same way (`src/runtime/launch_ports.hpp`): one cgroup, Home freeze, Quit ends the tree |
| Kid rules know only `allow_ports` | `src/launcher/profile_visibility.hpp:27` | `allow_apps` beside it, plus a per-app `rating` so an approved calculator is not hidden with the ports |
| Manuals skip ports; playtime has a colour per system | `manual_mark.hpp:32`, `playtime_screen.hpp:27` | `apps` added to both lists |
| On RG DS OS an app gets **only the top panel**; the bottom shows our info page | `docs/APPS.md` | Most planned apps need touch on the lower screen: a two-screen mode comes first (section 5) |
| No app from `/data/apps` has been started on the handheld | `docs/APPS.md`, "Not done yet" | Phase 0 proves it before anything is built on top |
| No Remove entry for apps | `docs/APPS.md` | The store's Remove, and a Remove row in Game options for apps |
| Home tiles are positional: Settings, Games, Favourites, Recents, PictoChat, Music/Media, Album, Sound toy | `src/launcher/main.cpp:858-880` (`toy_tile`, `home_apps`) | The Store takes `toy_tile()`; `category_title`/`category_icon` (`ui_widgets.hpp:72-90`) get a Store face |
| The state file writes the Sound toy as Home tile `7` | `src/launcher/state_persistence.hpp:153` | `7` now means the Store; an old state lands on the Store, which is harmless |
| A curated download feed already exists: free DS, GBA and NES homebrew, size and hash checked, trusted hosts only, cached for offline | `runtime/homebrew_store.py`, `assets/homebrew/feed.json`, `homebrew_screen.hpp` | The app feed copies its shape and its download/glitter-bar path. The homebrew shelves become the store's Games section later (phase 4) |
| The homebrew feed is hash-checked but not signed | `homebrew_store.py:51-60` | Apps are programs that run as the device's user: the app feed is **signed** (Ed25519 via `runtime/update_crypto.py`, with the store's own key, not the OS update key) |
| PortMaster's own store (Stage B) was planned, not built | `docs/PORTMASTER_PLAN.md` section 10, phase 3 | Dropped (owner, 2026-11-30): PortMaster keeps its own GUI and the store carries no PortMaster content |
| OTA image cap 512 MiB | `project` notes, `docs/OTA.md` | Optional things (puzzle pack, packs, engines) live in the store, not the image |
| Every visible string is translated into 24 locales | `docs/I18N.md`, `assets/locales/*.tsv` | Store and Apps strings go through the catalogs; app descriptions in the feed carry an `en` text and optional others |

## 3. The feed

One JSON file, `feed.json`, signed with the **store key** (decision 7) in the OTA feed's envelope: `key_id`, `signed`
(the exact JSON bytes), `signature`, and inside it `sequence` (never lower than the cached one: no rollback),
`issued` and `expires` (30 days; an expired list can still be browsed from the cache but installs nothing). The image
carries `store-trust.json` beside `update-trust.json`; `tools/app_feed.py init` makes the key. Published from a
separate repository named `apps` (decision 1) so app builds and screenshots do not grow the firmware repository. Read
at most every 6 hours, cached in `cache/store`, with the copy inside the release as the offline fallback, like the
homebrew feed.

```json
{
  "schema": 1,
  "entries": [{
    "id": "calculator",
    "kind": "app",                    // app | listed | pack | game
    "name": "Calculator",
    "version": "1.0.0",
    "author": "RG DS Core",
    "license": "GPL-3.0-or-later",
    "category": "tools",              // tools | create | play | watch-listen | connect | look
    "rating": "all",                  // all | 12 | 16 | 18: the Kid rule reads this
    "boards": ["rgds", "rgds-plus"],
    "screens": "both",
    "min_core": "1.0.0",
    "size": 412337,
    "sha256": "…",
    "url": "https://github.com/…/releases/download/calculator-1.0.0/calculator.zip",
    "cover": "https://…/calculator/cover.png",
    "shots": ["https://…/calculator/1.png"],
    "about": {"en": "Keys on the lower screen, the tape on the upper one.", "nb": "…"},
    "network": false                  // shown before install: this app uses the internet
  }]
}
```

- **Listed entries** point at the author's release asset with the hash of the version we reviewed. A new upstream
  version shows up after we bump the entry (decision 2).
- **Packs** unpack into their own place (`themes/`, `bezels/`, the startup sounds folder, the shader folder, the
  books folder) and are listed under Settings where they apply, not on the Apps shelf.
- **Downloads** use `fetch` from `homebrew_store.py` (trusted hosts, size limit, hash), with the OTA downloader's
  resume for anything over a few MB. An install is the existing zip install of `runtime/apps.py` (old copy replaced
  whole, data folder kept, power-loss safe).

## 4. Home and the library

- **Store tile** in the Sound toy's place. A badge counts available updates, like the update banner. Hidden in Kid
  and Little kid profiles unless the owner allows it; an install from a Kid profile asks for the owner's PIN.
- **Apps shelf**: installed apps, the built-in Sound toy first, and a last card "Get more apps" that opens the Store.
  Apps appear in Recents and the game switcher like games.
- **Game options for an app**: Update, Remove (keeps the data folder unless "Remove data too" is ticked), Info.
- The DSi column layout keeps its last-played tile; the carousel simply has Store where the Sound toy was.

## 5. The app format grows

New `app.ini` keys, all optional, so every app written for schema 1 still runs:

| Key | Meaning |
| --- | --- |
| `screens` | `top` (default today) or `both`: lease both panels and give the app both touch devices. The info page is then not shown; Home and the switcher are reached with the Home button as in games |
| `rating` | as in the feed; a sideloaded app without one counts as unrated for Kid rules |
| `category` | as in the feed; the shelf can sort by it |
| `network` | `1` when the app talks to the internet |

**Two-screen mode** needs: the second DRM lease in `port_runner.py` (ports' Touch screen mode already hands the lower
panel's touch to a port, `docs/PORTMASTER_PLAN.md` section 8), `RGDS_LOWER_WIDTH/HEIGHT` and the touch device paths
in the environment, and the Plus's 1024x768 on both.

**App kit.** A small static library and headers, `rgds-appkit`, cut from what the companion already shares with the
launcher (theme colours, baked fonts, key hint badges, the on-screen keyboard, toasts, list motion), so our apps look
native without copying the launcher. Shipped in the SDK zip for other authors with one sample app.

## 6. The store screens

On Home the store's tile and page are called **Apps** (owner, 2026-12-01: "Apps or something instead of Store"); the Kid profile row that allows it is **Get apps**, beside the existing **Apps** row.

- **Upper screen**: the focused entry's screenshot (or cover), name, author, licence, size, "Uses the internet",
  "From the author's GitHub" for listed entries.
- **Lower screen**: one list of everything, grouped by category under small captions (Tools, Create, Play,
  Watch & listen, Connect, Look; only the groups that have entries), with Install / Update / Open on each row and the
  glitter bar while downloading. L and R jump between the groups. Search with the keyboard comes when the list is long
  enough to need it.
- **Update all** at the top, under an Updates caption, when updates wait.
- 2026-12-01: the first build had a tab per category (seven tabs for five apps); the owner found it sloppy, so the
  tabs went. Categories stay in the feed, and tabs or a Featured row can come back once there are dozens of apps.

## 7. Two screens first

The owner's rule (2026-11-30): every app of ours is designed for the two screens working together, never a phone app
cut in half. The top screen shows, the bottom screen is the instrument you touch, and things travel between them
across the hinge as one motion (the kit has helpers for that). What each launch app does with them:

| App | Top screen | Bottom screen | Across the hinge |
| --- | --- | --- | --- |
| Calculator | the tape as a receipt, the expression typeset large, a live graph when the entry has x | keypad with press feedback, swipe to delete | a result flies up onto the tape; A on a tape line brings it back down |
| Clock | a big face; world map with day and night for the world clock; laps as a list | the dial you turn with a finger to set timers and alarms | a finished lap drops onto the list above |
| Notes | the page as a whole, the notebook's other pages as a strip | a magnified writing area that follows where you write | pages flip from one screen to the other |
| Hardware test | what the device reports: live input state, touch traces, mic waveform, sensor readouts | where you press, touch, blow and speak | a touch on the bottom draws its point on a mirrored map above, to spot dead zones |
| Flipbook | playback, onion skin of the frames around | the canvas | a finished frame slides up into the film strip |
| Paintbox | the whole picture at full size, where the zoomed easel is, live previews of effects, drawings and paper | the easel, the tool rail, the options and the paints | Save to Album throws confetti across both screens |
| Puzzle pack | the board as a whole, hints, timer | the area you play in, zoomed | solved lines rise into the overview |
| ↳ Solitaire (Klondike) | foundations, stock and waste: where cards go | the tableau you drag cards in | a card sent home flies up to its foundation; the win cascade falls down through the hinge |
| ↳ Sudoku | the whole grid, the chosen digit lit everywhere, timer | the box you are in, big, with pencil marks, and the digit pad | a finished row, column or box lifts and shines on the grid above |
| ↳ Picture logic | the picture as it appears, in colour once solved | a zoomed part of the grid with its clues; fill, cross, drag lines | a solved line rises into the picture above |
| ↳ Mines | the whole field, with where the window is | a zoomed window you tap and flag in; drag to move it | an opened area spreads on both; a hit shakes across the hinge |
| Snake (included) | the board, the snake gliding between cells | score, speed, Walls, Classic screen; swipe on either screen to steer | the apple eaten drops into the score below |
| Chess | the board seen whole, the move list, the engine's evaluation | your side, pieces you drag | a captured piece flies to the tray above |
| Internet radio | the station's name, what plays, a visualiser | a tuning dial over the station list | the dial's station slides up as it starts |

## 8. The first catalogue

| Entry | Kind | Notes |
| --- | --- | --- |
| Calculator | ours | keypad below, tape above; scientific and unit pages. Needs `screens=both` |
| Clock | ours | alarm, timer, stopwatch (laps above), world clock from the 419 zones. Wake-from-sleep alarms wait on the RTC wake freeze |
| Notes | ours | handwriting or typing; send a note through PictoChat |
| Hardware test | ours | buttons, sticks, both touch screens, rumble, mic level, speakers, dead pixels, battery. For testers and support |
| Flipbook | ours | draw below, play above, onion skin, save a GIF to the Album |
| Paintbox | ours | brush, spray, a bucket that pours rainbows and patterns, shapes, stamps, mirror drawing, magic effects, colouring pages, painting on Album photos. Not in the signed feed yet |
| Puzzle pack | ours | solitaire, sudoku, picture logic, mines |
| Snake | ours, included | the launcher's easter egg moved into an app (2026-12-01): in the image, installed on first start, removable; the five taps on the battery open it |
| Chess | ours | Stockfish (GPL) with our board; two handhelds over Nearby later |
| Terminal | ours | `apps/terminal` (2026-12-07): the system's OpenSSH `ssh` or bash on a pseudo-terminal, our own xterm screen (`vt.hpp`) in JetBrains Mono (OFL, baked by `make_font.py`), hosts list, Add my key, a shell keyboard below. PEGI 18 (a root shell). Self-tests and ssh run on the Plus; the panels not tried yet |
| Internet radio | ours | radio-browser.info, played by the music engine |
| Free books | pack | Project Gutenberg / Standard Ebooks picks and Pepper&Carrot for the Media books reader |
| Themes, bezels, startup sounds, shaders | pack | our own art |
| ScummVM freeware | game | Beneath a Steel Sky, Flight of the Amazon Queen, Lure of the Temptress, Drascula, Dreamweb: free to redistribute |
| Moonlight | listed | PC/Steam streaming |
| PocketTube | listed | YouTube; mpv is in the image. Never rehosted (decision 8). YTC is only in PortMaster's catalogue, so not listed |
| Spotify Connect (librespot) | listed | needs Premium; plays through our output and Bluetooth |
| Syncthing | listed | save sync with a PC or another handheld |

Later: Weather (Open-Meteo, needs TLS for apps), Podcasts, a Jellyfin/Navidrome source for Media, OPDS catalogues,
PICO-8 Splore for owners of PICO-8 (the "needs your files" flow), Kiwix.

**Controller mode** (the handheld as a USB gamepad and touchpad for a PC) needs a HID function in the USB gadget, an
OS change: it belongs in Settings > USB, not the store.

### Open-source two-screen picks (research 2026-11-30)

From `reports/Open source app store library.md` (notes in `research_notes/Open source app store library/`). Chosen
because their own design already splits what you look at from what you touch. "Verified" means the licence was read
from the project's own LICENSE file; nothing here has run on the handheld yet. S/M/L is the effort.

| Project | Licence | How it runs | Effort | Top | Bottom |
| --- | --- | --- | --- | --- | --- |
| NitrousTracker | GPL-3, verified | `.nds` under DSCore now; its SDL build natively later | S, then M | patterns | stylus keyboard, mic sampler |
| WordleDS | GPL-3, verified (word list to check) | `.nds` under DSCore | S | the board | keyboard |
| uxnds + Varvara tools | MIT, verified (each Varvara program to check) | `.nds`, or uxn natively | S | the Varvara screen | keyboard and pointer |
| pt2-clone | BSD-3, verified | native port | S-M | the pattern | draw or record a sample |
| Brogue CE | AGPL-3, verified | our own build from upstream (PortMaster has one), second window added | S-M | the dungeon | bag, log, look |
| Tux Typing | GPL-2, verified | native port | S-M | falling words | keyboard |
| Tux Paint | GPL-2+, verified (stamp packs to check) | native port | M | tools and stamps | the whole canvas |
| Battle for Wesnoth | GPL-2, verified (art to check) | our own build from upstream, second window added | M | the battlefield | unit card, recruit |
| LittleGPTracker | to check | our own build from upstream | S-M | song and chains | the phrase you edit |
| GrafX2 | to check | our own build from upstream | S-M | the whole picture | its magnifier, zoomed, to draw in |
| Kanji trainer on Zinnia | engine BSD-3, verified; models to check | native, our own app | M | the character, its readings | write it with a finger |
| Flashcards on FSRS | BSD-3, verified (Anki core to check) | native, our own app | M | the card | answer by touch or writing |
| Sheet music on Verovio | LGPL-3, verified | native, our own app | M | the page | page turn, tempo, a keyboard |
| TIC-80 for two screens | MIT, verified | patch the runtime | S-M | the game | controls, the cart's manual, its code |
| Groovebox / MIDI surface | ours, on FluidSynth, sfizz, Orca | native, our own app | M-L | patterns and mixer | pads and faders |

Cannot be hosted without the author's word (no licence file): Colors!, the original NitroTracker repo, citratracker,
Tetattds, Warhawk DS, Minicraft DS, Fireworlds, ccleste, 3DS Paint, Protein[DS]. Single-screen games (Super Haxagon,
Abbaye des Morts, C-Dogs, EasyRPG) only with a companion layout designed for them. Reuse for planned apps: PuzzleScript
for the puzzle pack, Collab Doodle (MIT) for the flipbook and PictoChat, Zinnia for Notes' handwriting.

## 9. Rules for what gets in

- Hosted by us only when the licence allows redistribution. Unofficial clients of commercial services (YouTube,
  Twitch, Spotify) are listed, never rehosted.
- No game data, BIOS or firmware files, and nothing derived from them (the rule that kept Tanuki shader lists out).
- **No PortMaster** (owner, 2026-11-26, confirmed 2026-11-30): no PortMaster catalogue, runtimes, harbourmaster,
  gptokeyb or compat layer, and nothing read from or written to `/data/portmaster`. When we want a game PortMaster
  also has, we build our own package from upstream source. Store packages are aarch64 and GLES only.
- Review before listing a version: starts and quits cleanly on the RG DS and the Plus, Home freezes it, writes only to
  `$RGDS_APP_DATA`, says whether it uses the network, under a size limit, and `apps.py check` passes.

## 10. Making apps should be easy

Today an app is a folder with `app.ini` and any aarch64 Linux program: open, but you bring your own cross-compiler and
test on the handheld. The goal is "your first two-screen app in 10 minutes", in layers:

1. **Lua apps, no compiling.** The OS ships an app runtime: the kit with Lua built in (`rgds-app-runtime`). An app is
   `app.ini` (`exec=main.lua`, the runtime is picked by the extension), `main.lua` and `icon.png`. The same folder runs
   on the RG DS, the Plus and a computer. The Lua API is the kit's own: both screens, touch on the lower one, the pad,
   theme colours and fonts, key hints, the keyboard, toasts, save/load, haptics, and the across-the-hinge motions.
   C++ against the kit stays for heavy apps. Lua because it is small, fast, embeds in a few hundred KB, and anyone
   who knows LÖVE or PICO-8 already knows it.
2. **A simulator.** `rgds app run ./myapp` opens both screens as two windows on macOS, Linux or Windows: the mouse is
   the touch screen on the lower window, the keyboard is the pad, the panel size can be the RG DS's or the Plus's.
   Saving a file reloads the app.
3. **One command to the handheld.** `rgds app push ./myapp [--watch]` copies the app over USB-C (10.55.0.1) or
   Wi-Fi, starts it, and streams its log back; `--watch` pushes again on save. `rgds app shot` saves both screens
   of the running app.
4. **Templates and examples.** `rgds app new NAME --template two-screen` gives a working app that already uses both
   screens. Our own Calculator, Clock and Hardware test are published as readable examples.
5. **From folder to store.** `rgds app check` runs the review rules of section 9 locally (starts and quits, writes
   only to its folder, size, declares network), `rgds app pack` makes the zip, and publishing is a pull request to
   the feed repository: CI builds and checks it, we review, sign the feed, and it is live.
6. **Docs on the website.** A developer section on the Astro site: the 10-minute first app, the API reference
   generated from the kit, and section 7 of this plan as the design guide.

Gaps the first two apps found in the kit (2026-11-30), **closed the same day** (additions only; see the "What's new"
list in `sdk/appkit/README.md`; none of it tried on the handheld yet): all buttons (L2/R2/L3,
Guide) and raw stick axes, multi-touch with timestamps, an audio API (play, tones, capture with a level), every
haptic pattern with its own strength and held rumble, linear flights and one stage drawn across both panels, drags/
holds/chords in the test scripting, present timestamps, and the on-screen keyboard and list motion from the launcher.
Hardware test works around them with its own SDL calls (`apps/hwtest/src/sdl_extra.hpp`).

The kit's API is written so it can be bound to Lua one to one (plain values, no templates in the public surface).
`rgds` is one Python tool (it already runs everywhere our tools do), wrapping `runtime/apps.py` for check and pack.

## 11. Phases

**Phase 0 — Apps stand on their own (2–3 days).** `apps` system split from Ports, Kid `allow_apps` + `rating`, Remove
in Game options, the Sound toy on the Apps shelf. Done when a real app from `/data/apps` starts, freezes, quits and is
removed on the handheld.

**Phase 1 — Two screens and the kit (1 week).** `screens=both`, `rgds-appkit`, Calculator and Hardware test as the
first two apps. Done when both run on the RG DS and the Plus with touch on the lower screen.

**Phase 1b — Easy apps (1–2 weeks).** Section 10: the Lua runtime on top of the kit, `rgds app new/run/push/check/
pack`, the two-screen template, the developer docs. Done when a new Lua app made from the template runs in the
simulator and, with one `push`, on both handhelds, and passes `check`.

**Phase 2 — The store (1–2 weeks).** Signed feed in the `rgds-core-apps` repository, `runtime/app_store.py` (browse, get, update,
remove, status fields like `hb_`), the Store tile in the Sound toy's place, the two store screens, update badge.
Done when install, update and remove of our apps work online and the list still shows offline.
Built 2026-11-30, host-tested only (`tests/test_app_store.py`, `tests/test_store_ui.py`): `runtime/app_store.py` and
the `store-*` device actions, `tools/app_feed.py`, `packaging/store-trust.json` (empty until the key exists), the
Store tile and `Page::Store` (`src/launcher/store_screen.hpp`), the Kid Store row. Left for the owner, once:

```
python3 tools/app_feed.py init        # ~/.config/rgds/store-key.pem, pins its public key in packaging/store-trust.json
python3 tools/build_apps.py all
python3 tools/app_feed.py build --zips build/apps --out feed.json
python3 tools/app_feed.py sign feed.json --key ~/.config/rgds/store-key.pem --key-id store-2026
```

then create the `kleinrein/rgds-core-apps` repository with `feed.json` on `main` and a release per app version
(`calculator-1.0.0` carrying `calculator.zip`). The feed is signed again at least every 30 days. Not built yet: packs,
store games, a PIN for Kid installs, search.

**Phase 3 — The catalogue (ongoing).** The rest of the own apps, packs, listed entries with reviewed hashes.
Started 2026-11-30, host-tested only: **Clock** (`apps/clock`: face, world map with day and night from Natural Earth
110m (public domain), timer dial, stopwatch laps flying up, alarms that ring while it is open), **Notes**
(`apps/notes`: plain notes and checklists, the note on the top panel, the list or the keyboard below; redone 2026-12-03),
**Flipbook** (`apps/flipbook`: canvas with onion skin below, playback and film strip above, own GIF and PNG
encoders), **Paintbox** (`apps/paintbox`, 2026-12-03: paint below with the whole picture above, the photo desk's
stamps and lenses, a scanline bucket that recolours a line's soft edge, drawings autosaved, Save to Album), and the
kit's gaps closed (sound, capture, all buttons, multi-touch, every haptic, the cross-panel stage,
the launcher's keyboard and list motion, `tr()`). Next: Puzzle pack, Chess, Internet radio, packs.

**Phase 4 — Homebrew and games.** The homebrew shelves as the store's Games section (their feed then gains the
store's signature), ScummVM freeware there too. No PortMaster section: PortMaster keeps its own GUI.

## 12. Risks

| Risk | Effect | Mitigation |
| --- | --- | --- |
| Apps run with the device's full rights | A bad app could read saves or brick settings | Signed feed, review, pinned hashes; a sandbox (bubblewrap, read-only `/data` except its own folder) is a later step |
| A listed author's release disappears | Install fails | The entry shows "Not available right now"; we can hide it with a feed update |
| Takedown of a listed client | Entry has to go | We never host it, so only the entry is removed |
| Two-screen mode clashes with the info page and the switcher | Home does nothing in an app | Phase 1 tests Home, the switcher and lid sleep in every app |
| Store tile replaces a toy people know | Confusion | The Sound toy is the first card on the Apps shelf; a one-time toast says where it went |

## 13. Decisions

Decided by the owner on 2026-11-30:

1. **Where the feed and our app builds live**: a separate public repository, `kleinrein/rgds-core-apps` (named
   `apps` at first; renamed 2026-12-01 so it reads as RG DS Core's). Separate from `rgds-core` because the system
   updates read `rgds-core`'s `releases/latest`, which an app release must never become. The feed address is one
   constant, `FEED_URL` in `runtime/app_store.py`; `tools/app_feed.py` `REPOSITORY` builds the zip links.
2. **Kid profiles**: a **Store** On/Off row on each Kid profile (off by default), beside the Apps row. Little kid
   profiles never see the Store. With it on, entries above the profile's age limit are hidden.
3. **Phase 1b** (the Lua runtime and the `rgds app` tool) waits: it needs more thinking. Phase 2 goes first.

Still open, with the defaults phase 2 uses until the owner says otherwise:

4. **Listed entries**: pin each reviewed version (default), or follow the author's latest.
5. **Homebrew shelves**: stay where they are until phase 4 (default), then maybe fold into the store.

Decided by the owner on 2026-11-30, settling where this plan and the older `docs/STORE_PLAN.md` (2026-11-26)
differed:

6. **No PortMaster in the store**: PortMaster keeps its own GUI (pugwash); `docs/PORTMASTER_PLAN.md` Stage B is
   dropped.
7. **A separate store signing key**, not the OS update key (`docs/STORE_PLAN.md` section 3.2 explains why).
8. **Unofficial YouTube clients are listed** (never hosted), like other listed entries.

`docs/STORE_PLAN.md` stays for its detail (the package format and recipes, withdrawn and revoked entries, the store
checker's rules); where the two disagree, this file and the decisions above win.
