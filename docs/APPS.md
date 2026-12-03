# Apps

An app is a program anyone can package for RG DS Core without a change on our side: a game port, a tool, a
homebrew engine. It is one folder with an `app.ini` beside the program. The launcher lists apps on their own
**Apps** shelf, with the built-in Sound toy pinned first. It starts them the way it starts PortMaster's ports (`src/runtime/launch_ports.hpp`), so every app gets the same
handling with no work from its author:

- the whole process tree in one cgroup: Home freezes all of it, and Quit ends every process it started;
- on RG DS OS, the top panel as its only display (a DRM lease, so plain SDL `kmsdrm` works);
- the bottom screen's info page, the Home menu, the game switcher, playtime and Recents;
- the pad as an SDL game controller (`SDL_GAMECONTROLLERCONFIG` is set for this handheld).

The code is in `runtime/apps.py` and the tests in `tests/test_apps.py`.

## The folder

```
/data/apps/hello/            the folder name is the app's id; a zip's needs letters, digits, . _ - (at most 64)
    app.ini                  required
    hello.sh                 the program: a .sh runs with bash, anything else must be executable
    icon.png                 optional cover: an RGBA PNG is cropped to what it draws
    lib/                     optional: put on LD_LIBRARY_PATH first
    bin/                     optional: put on PATH first
```

```ini
schema=1
name=Hello
exec=hello.sh
```

| Key | Needed | Meaning |
|---|---|---|
| `schema` | no | `1`, the only format so far. Another number is refused. |
| `name` | no | The title in the library. Defaults to the folder name. |
| `exec` | yes | The program, relative to the folder. Paths that climb out (`..`, `/`) are refused. |
| `args` | no | Extra arguments, split like a shell does (`--fullscreen "two words"`). |
| `icon`, `cover` | no | The cover picture. Without them: `cover.png`, `cover.jpg`, `icon.png`, `screenshot.png`, `screenshot.jpg`. |
| `author`, `version`, `description`, `url` | no | Shown to people, not used to run the app. |
| `arch` | no | `aarch64` (default) or `armhf`. armhf uses PortMaster's 32-bit layer (below). |
| `gl` | no | `gles` (default) or `gl4es` for desktop GL through PortMaster's gl4es (below). |
| `min_core` | no | The oldest RG DS Core version it works with, such as `0.9.1`. |
| `rating` | no | An age rating such as `PEGI 12` or `ESRB E`. Kid profiles see the app only when they are allowed apps and old enough. |
| `category` | no | `tools`, `create`, `play`, `watch-listen`, `connect` or `look`. |
| `screens` | no | `top` (default) or `both`. With `both`, on RG DS OS the app gets one DRM lease of both panels and touch on the lower one; `RGDS_APP_TOP_DISPLAY` and `RGDS_APP_BOTTOM_DISPLAY` say which SDL display is which. There is no info page or in-game menu then: Home closes the app (SIGTERM, then 3 s to save). Elsewhere it gets the top screen. |
| `network` | no | `1` when the app uses the network, `0` when it does not. |
| `included` | no | `1` for our own apps that come with the system (below). Others leave it out. |

`check` reports any other key so a typo does not go unnoticed, but the app still starts: a key added by a later
RG DS Core never stops an app from running on an older one. A UTF-8 BOM and spaces around `=` are ignored.

## What the app gets

| Variable | Value |
|---|---|
| `RGDS_APP_DIR` | the app's folder (also the working directory) |
| `RGDS_APP_DATA`, `HOME` | the active profile's `apps/<id>`: `/data/rgds/userdata/apps/<id>` for the owner, `userdata/profiles/<profile>/apps/<id>` for anyone else; kept when the app is updated or reinstalled |
| `RGDS_DATA` | RG DS Core's userdata (device settings such as `system.ini`) |
| `RGDS_PLAYER_DATA` | the active profile's folder (its `preferences.ini`: look and language); `RGDS_DATA` itself for the owner |
| `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_CACHE_HOME` | `config`, `share` and `cache` inside it |
| `RGDS_APP_ID` | the folder name |
| `RGDS_PANEL_WIDTH`, `RGDS_PANEL_HEIGHT` | the top panel: 640x480 on the RG DS, 1024x768 on the Plus |
| `RGDS_CORE_VERSION` | RG DS Core's version |
| `SDL_VIDEODRIVER` | `kmsdrm` on RG DS OS |
| `SDL_AUDIODRIVER` | `alsa` |

Write everything into `$RGDS_APP_DATA`, never into the app's own folder: an update replaces that folder.
Each profile has its own `$RGDS_APP_DATA`, so a child's notes or scores never mix with the owner's. When it is
unclear which profile is playing the app does not start. Uninstalling with its data removes every profile's copy.
Before 2026-12-03 every profile used the owner's folder: the first app start after that update gives each profile
that existed then a copy of it (caches left out) and writes `userdata/apps/.per-profile`, so it happens once.
`/data` is exFAT, so Unix permissions and symlinks are not available.

`arch=armhf` and `gl=gl4es` use the libraries PortMaster's compat layer installs (`runtime/portmaster_compat.py`).
If they are not there yet, the app does not start. It asks the owner to open PortMaster in Ports once.

## Installing

- Copy the folder into `/data/apps` over file sharing (the **APPS** share), USB or the card. Only folders with an
  `app.ini` are listed; loose files there (a stray `.sh` too) are not.
- Or copy a zip into `/data/apps`. At the next start the zip is checked and unpacked, then moved into
  `/data/apps/.installed/`. A zip that fails stays where it is, with `NAME.zip.txt` beside it saying why. The zip
  holds either one folder with `app.ini` in it, or `app.ini` at its top (then the zip's name becomes the folder name).
  Absolute paths, `..` and symbolic links are refused. An older copy is replaced whole and its data folder is
  kept. If the power goes in the middle of that, the next start puts the older copy back.

## Apps that come with the system

Some of our own apps (`apps/<id>/` with `included=1` in `app.ini`, such as Snake) ship inside RG DS OS:

- `tools/own_os_build.py` builds their device zips (`tools/build_apps.py`'s `stage_included`) and puts them in the
  release as `apps-included/<id>.zip`, listed in its manifest like every other file.
- At each start (the boot's artwork step, `runtime/portmaster.py artwork`, before waiting zips are unpacked)
  `install_included` in `runtime/apps.py` installs each one whose app is not installed, or whose zip has a newer
  `version` than the installed copy. A copy the Store installed that is as new or newer is left alone.
- An included app the owner removes is written to `/data/apps/.removed-included` and never comes back by itself.
  Installing it again (from the Store, or a zip in the apps folder) clears that.
- In the Store an included app is an ordinary entry, so it can be updated from there like any other.

## For app authors

```bash
python3 runtime/apps.py check path/to/hello
```

`check` prints everything worth fixing and exits 1 when anything is listed. Only some of it stops the app from
starting: no `exec`, a program outside the folder or not executable, an unclosed quote in `args`, an unknown `arch`,
`gl` or `schema`, or a newer `min_core`. The rest (unknown keys, a missing picture, a folder name a zip could not
carry) is advice. `install ZIP`, `list` and
`artwork --data USERDATA` (unpack waiting zips, make missing covers) do what the boot does.

## Not done yet

The store, two-screen apps and an app kit are planned in [APP_STORE_PLAN.md](APP_STORE_PLAN.md).

- Not tried on the handheld. The Mac tests cover the manifest, installs, covers, ratings, removal, the launch plan,
  and the Apps shelf listing an app. A real app has not been started on the device yet.
- A newly unpacked zip shows up on the shelf only after the next library scan, because installs run beside the boot.
- `category` and `network` are read but not used yet.
- There is no Remove entry in the launcher yet. `python3 runtime/apps.py remove ID` removes an app and keeps its
  data; `--data USERDATA --forget-data` removes its data and library entry too.
