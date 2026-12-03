# Beam

Beam sends games and music from one RG DS to another one nearby, with no router and no Wi-Fi network: two people
open the Control Center, one picks the other and a few games or albums, the other presses Accept, and the games arrive
with their covers in the library, the albums in the music player. RG DS and RG DS Plus both ways.

Status (2026-11-29): the helper is **tested on both handhelds** (RG DS and RG DS Plus, 0.9.2, from a dev folder, not
in an image yet): they find each other over Bluetooth, the knock and the accept work, the ad-hoc link comes up and
200 MB moves byte-identical both ways, and both go back to the home Wi-Fi by themselves. The launcher's sheet is tested
in the desktop preview only (the Plus carries a launcher with the tile, but nothing has been sent from the sheet on a
handheld yet). Numbers are in "Measured on the handhelds" below.

## How it works

| Step | Radio | What happens |
|---|---|---|
| Open Beam | Bluetooth LE | Each handheld advertises its DS name, colour, model and a state, and scans for the others (only while Beam is open, and for 10 minutes after). |
| Send | Bluetooth LE | The sender's advert becomes a knock: who it is for, a random nonce, how many games, the size, the first title and its system. |
| Accept | Bluetooth LE | The receiver's advert answers with the same nonce. A "No thanks" answers too. |
| Link | Wi-Fi radio, ad-hoc | Both leave whatever network they were on and form their own ad-hoc (IBSS) cell. Its name, channel (1, 6 or 11), cell address and IP addresses (10.79.x.1 sender, .2 receiver) all come from the nonce, so nothing else has to be said and nobody has to merge into anyone's cell. |
| Move | TCP 7071 | One stream. The receiver connects, proves the nonce, gets the list of files with sizes, says which it wants and from where, and the sender streams them back to back with `sendfile`. Covers and details first. |
| After | | Both put the Wi-Fi back as it was (`usr/libexec/rgds/net wifi`, or the chip powered down again if it was off). The receiver's library looks again. |

Why two radios: Bluetooth finds people cheaply (advertising costs next to nothing, scanning ~15-25 mA) and never
disturbs the Wi-Fi; the Wi-Fi radio is the fast one (46 Mbit/s measured between two handhelds in ad-hoc mode, about
5 MB/s, a 1 GB game in 3-4 minutes). Bluetooth 4.2 alone would be 0.1-0.2 MB/s.

What travels: the game's files (a disc sheet with its tracks, a multi-disc `.m3u` with its sheets, a folder game's
whole folder), and from its library folder `box.bmp`, `title.bmp`, `snap.bmp`, `icon.bmp`, `info.ini`, `manual.pdf`
and the synopses. **Never saves** (`.sav`, `.srm`, `.dsv`, states...) and never `stats.ini` (the sender's playtime).

Music: an album is a folder with songs in it (its artist the folder above), and travels as that folder's own files:
the songs, the cover image, lyrics. A song lying loose in the music folder goes alone. It lands in the receiver's
music folder (`--music`, the music player's; `/data/music` on RG DS OS) under the same artist and album folders, song
by song: songs already there at the same size are skipped, so half an album gets only what it lacks. The music
player reads its folder again (`rescan`) when the songs are in.

Videos and books: the media app's folders (`/data/videos`, `/data/books`; `--videos`/`--books`, from the launcher's
`media_roots()`), the same way as music.

Where it lands: the receiver's games folder for the system (`/data/roms/<system>`, Game Gear and SG-1000 in `sms`),
under the same folders it had on the sender. A game already there at the same size is skipped. A name taken by a
different file gets a number (`Zelda (2).gba`): nothing is ever overwritten. The pictures go to
`library/<game_key of the new path>/`, so the cover shows at once.

Speed: one TCP stream with 4 MiB socket buffers and `sendfile` (no copies through Python on the sender), 1 MiB
`recv_into` writes on the receiver, no compression (ROMs rarely shrink, and the radio is the limit), no scanning while
the bytes move, `fsync` once per game file. On the Mac's loopback 256 MiB moves in about 0.5 s, so the helper is not
the bottleneck. A dropped link keeps the part copy in `beam/incoming/`; sending again goes on from where it stopped.

## Files

- `runtime/beam.py`: the helper. `Advert` (the 23-byte service data, byte 0 the kind 0x01 shared with Nearby), `Mgmt`
  (Bluetooth through `AF_BLUETOOTH`/`HCI_CHANNEL_CONTROL` via ctypes, since this Python has no `AF_BLUETOOTH`; extended
  advertising at 100-150 ms, service discovery filtered on UUID 0x12ED, restarted every 2.5 s so a changed advert is
  seen again), `WifiLink` (wpa_supplicant `mode=1`, `fixed_freq=1`, `bssid=`; honours `/run/rgds/wlan0.owner`),
  `FakeAir`/`FakeLink` for tests, `Beam` (the state machine and the stream).
  - Commands: JSON datagrams on `<run>/beam.sock` (`visible`, `hide`, `send`, `accept`, `decline`, `cancel`, `clear`,
    `quit`). State: `session/beam.ini`, rewritten at most every 150 ms. Log: `logs/beam.log`.
  - One at a time (`<run>/beam.lock`): a new helper waits for the last one to put its radio away. It says `starting=1`
    while its own radio comes up, and takes its socket away before the radio on the way out, so a command sent then
    starts the next helper instead of being lost. The launcher keeps a command until a helper has it, starts another
    helper when the last one left, and calls it a failure only after 25 s or three helpers that gave up.
  - It leaves by itself once it is neither visible nor moving anything, and powers Bluetooth down again if it was the
    one that brought it up.
- `src/launcher/beam.hpp`: the model (status parsing, words for sizes, speeds and time left, which view shows).
- `src/launcher/beam_screen.hpp`: the tile's words, the sheet (People, Games, Incoming, Waiting, Moving, Done,
  Failed), keys and touches, the poll.
- Control Center: the top row is three tiles, Wi-Fi | Bluetooth | Beam (`cc_wide[3]`, a 12-column D-pad grid);
  `cc::Sheet::Beam` is a list sheet whose drawing, keys and hits go to `beam_*`.
- Idle sleep waits while a request or a transfer is on (`system_settings.hpp`). Closing the lid still sleeps; the part
  copy survives it.

## The sheet

- **Tile**: tap turns Beam on (and opens the sheet) or off; the chevron or X opens the sheet. Its line says "Off",
  "Starting…", "Looking…", a name, "3 nearby", "Waiting…", "From Kari" or a percentage; a dot pulses on its corner while a request
  waits or games move.
- **People**: everyone nearby with their DS colour, model and "Right here" when the signal says they are next to you.
  Nobody yet: a slow ripple around your own badge and "Ask your friend to open Beam in their Control Center."
- **Games / Music / Videos / Books**: one category pill in the header opens a small drop-down with how many of each
  there are (Y opens it; L/R on the header steps through). Games: the library by system then title, each with its own
  icon (the library's `game_icon`), its system and size; L/R jump a system. Music: albums by artist with their song
  count. Videos: a folder of films is a series, a film alone is itself (its subtitles and cover named after it go
  along). Books: one row each, the folder above as the author. Picks from all four go together ("2 games · 1 album ·
  3 books · 1.4 GB"). The launcher's own scrollbar when the rows do not fit. X sends.
- **Incoming**: the shade comes down by itself (from Home, the library, anywhere the Control Center can open) with
  the sender's badge breathing, "Kari wants to send you Mario Kart DS and 2 more", the system and the size; A accepts,
  "No thanks" declines. B only closes the sheet: it never answers for the player.
- **Moving**: the cover of the game on its way, "Game 2 of 3", a bar with a glint, "4.9 MB/s · About 3 min left".
- **Done**: a check drawn in, "3 games from Kari are in your library", how much in how long and at what speed, how
  many were there already.

## Translations

Every sentence Beam shows is in all 23 catalogs (`assets/locales`, 76 keys plus 6 it shares). The rule that keeps them
translatable: one value at most per sentence, built in English first and then looked up whole (`beam_t` in
beam_screen.hpp, the `{0}` patterns of i18n.hpp), so "Sent to Kari" finds "Sent to {0}". Sentences that had two values
were reshaped: "2/3 · title" for which game, "26 MB / 1.0 GB" for how far, the counts on the line under "Sent to Kari".
The helper's messages follow the same rule (`_said`, `_room` in beam.py) and are translated where they are shown.

Pattern order matters: the first pattern whose fixed text fits wins. Beam's rows sit at the top of each catalog, the
most specific first, and the same pass fixed seven older patterns that were never reached ("{0} GB free",
"{0} matching games", "{0} resume points" and four more were taken by shorter ones). Every translation uses only
glyphs the shipped fonts have (the refinement test checks it; no rebake was needed).

## Tests

- `tests/test_beam.py`: adverts fit and round-trip, the cell is the same on both sides, unsafe names are refused,
  disc sheets and folders, then two helpers: games with their pictures (and stats.ini left behind), a second send
  skipping everything, a decline, a name clash, resuming a part copy, stopping mid-way, a 256 MiB speed run, and the
  launcher model under sanitizers (`tests/beam_test.cpp`).
- `tests/test_beam_ui.py`: the preview launcher against a helper named Kari: the tile finds her and sends a game; her
  request brings the shade down and A accepts; an album picked on the Music tab lands in her music folder.
- Music in `tests/test_beam.py`: an album with its cover and a loose song, the track Kari already had skipped, a
  different song of the same name kept; the album list (`beam::albums`) in `tests/beam_test.cpp`.
- `tests/test_control_center.py` and `tests/control_center_test.cpp`: updated for the three-tile row.
- `RGDS_BEAM_AIR=<folder>` swaps the radios for files (the preview sets `<data>/beam-air` itself);
  `RGDS_BEAM_TEST_RATE=<bytes/s>` slows the loopback (screenshots of the Moving view).

## Measured on the handhelds (2026-11-29)

RG DS (Bluetooth off, so Beam loaded it) and RG DS Plus (Bluetooth on, bluetoothd running), side by side, both joined
to the home Wi-Fi. The helper ran from `/data/rgds/dev-beam` with its own data folder; a small script accepted for the
receiver.

| | RG DS -> Plus | Plus -> RG DS |
|---|---|---|
| Seen each other | a few seconds after both were visible, -30 dBm ("Right here"), the Plus as "RG DS Plus" | same |
| Knock to the receiver | under a second | under a second |
| Accept to the stream open | 2.2 s (rescan every 2.5 s) | 1.2 s (rescan every 0.8 s while an answer is awaited) |
| Ad-hoc link up (fixed cell address) | 1.1 s | 1.0 s |
| 200 MB moved | 42.6 s, 4.7 MB/s | 47.6 s, 4.2 MB/s (tried with `ht40=1`: no gain, left out) |
| Same bytes (MD5) | yes | yes |
| Back on the home Wi-Fi | ~6 s after the end, lock file gone | same |

- Extended advertising (mgmt 0x0054/0x0055) is accepted by the RTL8821CS; service discovery filtered on 0x12ED reports
  the other unit's advert with the name in the scan response.
- Found and fixed on the hardware: `hci0` appears in sysfs about a second before the controller joins the management
  index list (firmware still loading), so the first start said "Bluetooth did not start"; the helper now waits up to
  10 s for it. And Bluetooth is put back as it was: powered down and the modules unloaded when Beam brought it up
  and no bluetoothd uses it (checked on the RG DS).
- At about 4.5 MB/s: a DS game (64-256 MB) in 15 s to a minute, a 1 GB game in under 4 minutes, an album in 10-20 s.

### Where the speed limit is (2026-11-29, later)

200 MB, RG DS -> Plus, dev helpers, launchers idle unless noted:

| Link | Time | MB/s |
|---|---|---|
| 2.4 GHz ch 6-ish, HT20 (first run) | 42.6 s | 4.7 |
| 2.4 GHz, HT40 asked (Plus -> RG DS) | 47.6 s | 4.2 |
| 2.4 GHz, transfer thread on core 3 + adverts slowed to 1 s while moving | 79.8 s | 2.5 (one-off; interference?) |
| 5 GHz ch 36, HT20, country NO | 47.9 s | 4.4 |
| 5 GHz ch 36, HT40 asked | 45.8 s | 4.6 |
| From the sheet, both launchers drawing, 20 games | 172 MB in 53 s | 3.2 |
| **Same Plus in station mode on the home 5 GHz network**, raw TCP from the Mac, no disk | 150 MB in 15 s | **10.0** |

Band and channel width change nothing: the **ad-hoc (IBSS) mode caps at about 4.5 MB/s** on rtw88 (the phase 0 probe
measured 46 Mbit/s = 5.75 MB/s raw in IBSS). The same chip does at least twice that as a station. So the way to
"insanely fast" is a **soft access point**: the receiver hosts a 5 GHz WPA2 network for one transfer (hostapd), the
sender joins as a station; expected 10+ MB/s (a DS game in a few seconds, 1 GB in under 2 minutes), and the link is
encrypted for free. Needs hostapd in the OS image (`BR2_PACKAGE_HOSTAPD` with AP + 802.11n/ac, ~1.2 MB), and the
regulatory country set from the handheld's time zone so 5 GHz channels 36-48 may be used. Nearby's Rooms want the same
helper (a lasting AP with DHCP for guests): one shared AP helper, Beam first.

**Then measured (same night): the soft AP does not lift it.** hostapd 2.11 cross-built with zig against the handhelds'
libnl (`CONFIG_TLS=internal`, 794 KB) runs on both. The Plus hosted a WPA2 network on 5 GHz channel 36 and came up as
802.11ac at 80 MHz; the RG DS joined in 2 s with a 433 Mbit/s link, yet sent raw TCP at only **5.9 MB/s**. The same RG
DS sending to the Mac over the home network on an identical 433 Mbit/s link: **5.3 MB/s**. So the ceiling is the
rtw88 SDIO **send** path (receiving runs at 10 MB/s or more), the same whatever the link mode; ad-hoc's raw 5.75 MB/s is
already at it. Beam keeps the ad-hoc link: no extra program in the image, nothing that can leave the Wi-Fi hosting a
network. What is left to win:
- Beam's own overhead: 4.5 MB/s against the raw ~5.5-5.75 (disk reads, the receiver's writes and fsync, 1 MiB chunks).
- The driver itself: rtw88's SDIO transmit (aggregation, how many frames go per SDIO transfer). Kernel work, measured by
  `RG DS -> Mac` raw TCP over the home network (5.3 MB/s today), outside Beam.
- A hand-run hostapd test without a time limit left the Plus hosting until the owner restarted it: any AP test needs
  a watchdog that restores the Wi-Fi.

Kept from this round: the transfer thread pinned to the last core (the launcher and games run on 0-2) and the advert
slowed to once a second while bytes move (shared antenna). Neither changed the IBSS numbers measurably.
Test switches (dev only): `RGDS_BEAM_FREQ`, `RGDS_BEAM_COUNTRY`, `RGDS_BEAM_HT40`.

## Not verified yet

1. Sending from the Control Center sheet on a handheld (the launcher on both, Beam's helper in the release).
2. Starting with the Wi-Fi switched off (the chip powered down): the link powers it up and `net wifi-sleep` should put
   it back.
3. A real game with its cover and a real album, into the real library and music folders.
4. The lid closing during a transfer (the part copy should survive; sending again goes on).

## Later

- Send from the library's game menu ("Beam to…"), and a "Recently played" group on top of the games list.
- Videos, books and Album screenshots the same way as music (a kind and a destination folder each).
- Album covers in the Music tab and the Moving view (the launcher's decoder reads BMP/PNG, most covers are JPEG).
- Saves as an opt-in, through `save_guard`, never over an existing one.
- One owner for Bluetooth scanning shared with Nearby (`NEARBY_PLAN.md`).
