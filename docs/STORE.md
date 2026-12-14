# App store

The store installs apps from our own signed feed onto the [Apps shelf](APPS.md). On Home the tile and page are
called **Apps**.

[On the handheld](#on-the-handheld) · [What gets listed](#what-gets-listed) · [Feed](#feed) ·
[Keys and trust](#keys-and-trust) · [Downloading and installing](#downloading-and-installing) ·
[Publishing](#publishing) · [Device actions](#device-actions) · [Not built](#not-built) ·
[Candidates](#candidates-and-licences)

## On the handheld

- One list, grouped under Tools, Create, Play, Watch & listen, Connect and Look, with Updates first when any wait.
- The top screen shows the selected app: picture, author, licence, size and whether it uses the internet.

| Button | Action |
|---|---|
| A | Install, Update, Open or Update all |
| X | Remove: **Remove** keeps the saved data, **Remove data too** does not |
| L / R, Left / Right | Previous or next group |
| B | Back |

- The Home tile's badge counts updates. The handheld checks once, a minute after boot, when on Wi-Fi.
- Kid profiles need **Get apps** on (off by default) and only see entries rated within their age. Little kid
  profiles never see the store.

## What gets listed

| `kind` | What | Status |
|---|---|---|
| `app` | Our own apps, built and hosted by us | Installs |
| `listed` | Someone else's program from the author's own release | Installs; none in the feed |
| `pack` | Themes, bezels, sounds, shaders, free books | Shown but refused |
| `game` | Freely redistributable games | Shown but refused |

Media, the music player, PictoChat and the Sound toy are part of the system, not store entries.

### Rules

- Host only what we may redistribute: OSI or FSF licences for code; CC0, CC-BY, CC-BY-SA, OFL or a written grant
  for data. No non-commercial data, no "freeware" without terms, no brands we do not own.
- GPL, LGPL and AGPL programs publish the exact source built, patches included.
- Unofficial clients of commercial services (YouTube, Twitch, Spotify) are listed, never rehosted.
- No game data, BIOS or firmware files, or anything derived from them.
- Nothing from PortMaster: no catalogue, runtimes or compat layer, and no access to `/data/portmaster`. Build a
  separate aarch64 and GLES package from upstream source instead.

Before listing a version: `apps.py check` passes, it starts and quits cleanly on the RG DS and the Plus, Home
freezes or closes it cleanly, it writes only to `$RGDS_APP_DATA`, and it declares network use.

## Feed

`feed.json` on the `main` branch of the separate repository `kleinrein/rgds-core-apps` (`FEED_URL` in
`runtime/app_store.py`). It is separate so app releases never become `rgds-core`'s latest release, which system
updates read.

The file is an envelope, `{"key_id", "signed", "signature"}`: `signed` is base64 of the exact JSON bytes and
`signature` is Ed25519 over them. The signed JSON:

| Field | Meaning |
|---|---|
| `schema` | `1` |
| `target` | `rgds-os` |
| `sequence` | Publish time. A lower one, or the same with other bytes, is refused as a rollback |
| `issued`, `expires` | 30 days apart; more than 90 is refused |
| `entries` | The apps, below |
| `featured` | Optional list of ids |

| Entry field | Meaning |
|---|---|
| `id` | As an app id |
| `kind` | `app` (default), `listed`, `pack`, `game` |
| `name`, `version` | Required strings |
| `author`, `license` | Shown |
| `category` | `tools`, `create`, `play`, `watch-listen`, `connect`, `look` |
| `rating` | `all` or an age (`12`, `16`, `18`). Unknown counts as unrated and is hidden from Kid profiles |
| `boards` | `rgds`, `rgds-plus`; default both |
| `screens`, `network` | As in `app.ini`; `network` is a boolean |
| `min_core` | Hidden on older RG DS Core |
| `size`, `sha256`, `url` | Required; `size` at most 512 MiB |
| `cover`, `icon`, `shots` | Picture URLs, at most 4 MiB each |
| `about` | Description per language, `en` as fallback |
| `added` | Optional date, used to order newest first |

A feed is at most 4 MiB. Badly formed entries are dropped.

## Keys and trust

- The store has its own Ed25519 key, never the [OTA](OTA.md) key: it only vouches for apps and is used far more.
- Public keys are read from the first of `/data/rgds/state/store-trust.json` (for testing), the image's
  `app/os/store-trust.json`, then `packaging/store-trust.json`. The format is `{"schema": 1, "keys": {id: hex}}`.
- Without a matching key every feed is untrusted.
- The private key is `~/.config/rgds/store-key.pem`. Back it up; it never goes in the repository.

## Downloading and installing

- The list comes from a cache under 6 hours old, else the network, else the cache, else the copy in the release
  (`assets/store/feed.json`). `RGDS_STORE_DEV=1` accepts an unsigned bundled copy, for host testing.
- An expired cached or bundled feed can be browsed but installs nothing.
- Downloads are HTTPS from GitHub hosts only, redirects included.
- A download resumes after a dropped connection and must match the feed's `size` and `sha256`. The zip's folder
  must be the entry's id.
- Installing uses the [zip rules](APPS.md#installing): the old copy is replaced whole and data is kept.
- The cache is `userdata/cache/store`.

## Publishing

Our apps' source is in `apps/`. `tools/app_release.py` works on a clone of the feed repository (`--repo`, default
`~/dev/rgds-apps`):

```bash
python3 tools/app_release.py prepare   # build zips, write and sign feed.json and icons, copy it to assets/store/
# review, then commit and push the repository
python3 tools/app_release.py publish   # one GitHub release <id>-<version> per new version
python3 tools/app_release.py resign    # new dates, nothing rebuilt; commit and push
```

- **Re-sign at least monthly.** After 30 days the store installs nothing.
- **Bump `version=` in every app whose zip changes**, shared kit changes included. `prepare` rebuilds every app and
  `publish` leaves existing releases alone, so a changed zip with an old version fails its hash on handhelds.

`tools/app_feed.py` does the steps underneath: `init` (make the key and pin it, once), `build`, `sign`, `verify`.
`build --extras FILE` (JSON or YAML) adds per id what `app.ini` lacks: `license`, `cover`, `shots`, `about`,
`boards`, `min_core`, `kind`, `added`, `url`, and a top-level `featured`.

## Device actions

`runtime/app_store.py`, called through `device_services.py` with a JSON payload:

| Action | Payload |
|---|---|
| `store-browse` | `section`, `lang`, `max_age` |
| `store-get` | `id`, `max_age` |
| `store-remove` | `id`, `forget_data` |
| `store-check` | `{}` |

Results go to `device/status.ini`: `st_feed` (`ok`, `cached`, `bundled`, `untrusted`, `none`), `st_section`,
`st_count`, `st_updates`, per row `st_<n>_{id,name,author,license,size,version,installed,action,kind,category,
network,screens,about,cover,shot,icon}`, and during a download `st_get`, `st_received`, `st_size`.

The screens are `src/launcher/store_screen.hpp`. Tests: `tests/test_app_store.py`, `tests/test_store_ui.py`.

## Not built

- Packs and store games.
- Search (Y does nothing).
- An owner PIN before a Kid profile installs.
- Withdrawing an installed app, or blocking one with a security problem.
- A sandbox: apps run with full rights, so the signature and review are the protection.

## Candidates and licences

Open-source projects whose UI already splits into a view and a touch surface. None is packaged; read the licence at
the version you build.

| Licence read | Projects |
|---|---|
| Allows hosting | NitrousTracker (GPL-3), WordleDS (GPL-3, check its word list), uxnds (MIT, check each program), pt2-clone (BSD-3), Brogue CE (AGPL-3), Battle for Wesnoth (GPL-2, check art), Tux Paint (GPL-2+, check stamps), Tux Typing (GPL-2), TIC-80 (MIT), LibreSprite (GPL-2), Schism Tracker (GPL-2), DSOrganize (GPL-3), Really Bad Eggs (MIT), Super Haxagon (GPL-3), Verovio (LGPL-3), Zinnia (BSD-3, check models), FSRS (BSD-3) |
| Not yet read | LittleGPTracker, GrafX2, OpenTTD and its data sets, Anki's core |
| No licence, needs the author's yes | Colors!, the original NitroTracker repo, citratracker, Tetattds, Warhawk DS, Minicraft DS, Fireworlds, ccleste, 3DS Paint, Protein[DS] |

A site calling DS homebrew "Mixed" says nothing: only a LICENSE file in the source counts.
