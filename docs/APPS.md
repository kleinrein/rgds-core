# Apps

An app is a folder with an `app.ini` beside a program: anyone can package one for RG DS Core without a change on
our side. The launcher lists apps on their own **Apps** shelf (the built-in Sound toy first) and starts them the way
it starts [ports](PORTS.md).

[Folder](#folder) · [app.ini](#appini) · [Screens and controls](#screens-and-controls) ·
[Environment](#environment) · [Saved data](#saved-data) · [Installing](#installing) ·
[Included apps](#included-apps) · [Checking](#checking) · [Design and app kit](#design-and-app-kit) ·
[Limits](#limits)

## Folder

```
/data/apps/hello/            the folder name is the app's id
    app.ini                  required
    hello.sh                 the program: a .sh runs with bash, anything else must be executable
    icon.png                 optional cover: an RGBA PNG is cropped to what it draws
    lib/                     optional: put first on LD_LIBRARY_PATH
    bin/                     optional: put first on PATH
```

- An id is letters, digits, `.` `_` `-`, starts with a letter or digit, and is at most 64 characters.
- Only folders with an `app.ini` are listed. Loose files (a stray `.sh` too) and dot folders are not.
- `/data` is exFAT: no Unix permissions or symlinks.

## app.ini

```ini
schema=1
name=Hello
exec=hello.sh
```

| Key | Needed | Meaning |
|---|---|---|
| `schema` | no | `1`, the only format. Another number is refused |
| `name` | no | Title in the library. Defaults to the folder name |
| `exec` | yes | The program, relative to the folder. Absolute paths and `..` are refused |
| `args` | no | Extra arguments, split as a shell does (`--fullscreen "two words"`) |
| `icon`, `cover` | no | Cover picture. Without them: `cover.png`, `cover.jpg`, `icon.png`, `screenshot.png`, `screenshot.jpg` |
| `author`, `version`, `description`, `url` | no | Shown to people, not used to run the app. `version` decides updates |
| `arch` | no | `aarch64` (default) or `armhf` |
| `gl` | no | `gles` (default) or `gl4es` (desktop GL through gl4es) |
| `min_core` | no | Oldest RG DS Core version it works with, such as `0.9.1` |
| `rating` | no | Age rating as board and value: `PEGI 12`, `ESRB E`, or CERO, GRB, CSRR, USK |
| `category` | no | `tools`, `create`, `play`, `watch-listen`, `connect` or `look` |
| `screens` | no | `top` (default) or `both` |
| `network` | no | `1` when the app uses the network, `0` when it does not |
| `included` | no | `1` for our own [included apps](#included-apps). Others leave it out |

- A UTF-8 BOM and spaces around `=` are ignored.
- Unknown keys are reported by `check` but never stop an app, so a newer key does not break older versions.
- Versions compare on their first three numbers.
- `arch=armhf` and `gl=gl4es` need PortMaster's [compat layer](PORTS.md#compat-layer). Without it the app does not
  start and asks for PortMaster to be opened in Ports once.
- A cover is made once, from a source up to 8 MiB. An update does not replace an existing cover.
- Kid profiles see an app only when **Apps** is on for that profile and the rating passes its age limit.

## Screens and controls

Every app gets:

- its whole process tree in one cgroup, so Home can freeze it and Quit ends every process it started;
- the pad as an SDL game controller;
- the game switcher, playtime and Recents.

| `screens` | Display | Home button |
|---|---|---|
| `top` | The top panel only (a DRM lease, so plain SDL `kmsdrm` works). The bottom screen shows the info page | Opens the game menu |
| `both` | One DRM lease of both panels, touch on the lower one. No info page or game menu | Closes the app: SIGTERM, then 3 s to save |

With `both`, `RGDS_APP_TOP_DISPLAY` and `RGDS_APP_BOTTOM_DISPLAY` say which SDL display is which. Both panels are
leased only on RG DS OS; elsewhere the app gets the top screen.

## Environment

The working directory is the app's folder.

| Variable | Value |
|---|---|
| `RGDS_APP_ID` | The folder name |
| `RGDS_APP_DIR` | The app's folder |
| `RGDS_APP_DATA`, `HOME` | The active profile's data folder for this app |
| `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `XDG_CACHE_HOME` | `config`, `share` and `cache` inside it |
| `RGDS_APP` | RG DS Core's program folder |
| `RGDS_DATA` | RG DS Core's userdata (device settings such as `system.ini`) |
| `RGDS_PLAYER_DATA` | The active profile's folder (its `preferences.ini`: look and language). `RGDS_DATA` for the owner |
| `RGDS_PANEL_WIDTH`, `RGDS_PANEL_HEIGHT` | The top panel: 640x480 (RG DS), 1024x768 (Plus) |
| `RGDS_SCREENS` | `both` or `top`: what the app was given |
| `RGDS_CORE_VERSION` | RG DS Core's version |
| `SDL_VIDEODRIVER` | `kmsdrm` on RG DS OS |
| `SDL_AUDIODRIVER` | `alsa` |
| `SDL_GAMECONTROLLERCONFIG` | This handheld's pad mapping |
| `SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS` | `1` |
| `PYTHONDONTWRITEBYTECODE` | `1` |

## Saved data

Write everything into `$RGDS_APP_DATA`, never into the app's own folder: an update replaces that folder.

| Profile | `$RGDS_APP_DATA` |
|---|---|
| Owner | `/data/rgds/userdata/apps/<id>` |
| Others | `/data/rgds/userdata/profiles/<profile>/apps/<id>` |

- It is kept across updates and reinstalls. Removing an app "with its data" removes every profile's copy.
- When it is unclear which profile is playing, the app does not start.
- On an install that still shares the owner's folder, the first app start copies it (without caches) to each
  existing profile that is not a Kid profile, then writes `userdata/apps/.per-profile` so it happens once.

## Installing

Get apps from the [Store](STORE.md), or:

1. Copy the folder into `/data/apps` over file sharing (the **APPS** share), USB or the card.
2. Or copy a zip into `/data/apps`. At the next start it is checked, unpacked and moved into
   `/data/apps/.installed/`. A zip that fails stays, with `NAME.zip.txt` saying why.

Zip rules:

- Either one folder holding `app.ini`, or `app.ini` at the top (then the zip's name is the folder name).
- Absolute paths, `..` and symbolic links are refused. `__MACOSX` and `._*` entries are skipped.
- At most 2 GiB unpacked, and the card needs that much free plus 64 MiB.
- An older copy is replaced whole and its data is kept. After a power cut, the next start restores the older copy.

To remove an app, use **Game options → Remove app** (keeps its data) or the Store.

## Included apps

Our own apps with `included=1` (such as [Snake](SNAKE.md)) ship inside RG DS OS.

- `tools/own_os_build.py` puts their device zips in the release as `apps-included/<id>.zip`, listed in the manifest.
- At each start, `install_included` (in `runtime/apps.py`) installs any that is missing or has a newer `version`
  than the installed copy.
- One the owner removed is listed in `/data/apps/.removed-included` and stays removed. Installing it again from the
  Store or a zip clears that.
- In the Store it is an ordinary entry and updates like any other.

## Checking

```bash
python3 runtime/apps.py check path/to/hello    # prints everything to fix; exit 1 if anything is listed
python3 runtime/apps.py install app.zip
python3 runtime/apps.py list                   # installed apps as JSON
python3 runtime/apps.py artwork --data USERDATA   # install waiting zips and make missing covers
python3 runtime/apps.py remove ID              # --data USERDATA --forget-data also removes its data
```

`install`, `list`, `artwork` and `remove` take `--root DIR` for another apps folder.

Only these stop an app from starting: no `exec`, a program outside the folder, missing or not executable, an
unclosed quote in `args`, an unknown `arch`, `gl` or `schema`, or a newer `min_core`. Everything else is advice.

Code: `runtime/apps.py` (manifest, install), `src/runtime/plan_ports.hpp` (launch). Tests: `tests/test_apps.py`.

## Design and app kit

Design for both screens together: the top screen shows, the bottom screen is what you touch, and things travel
between them across the hinge. Do not cut a phone app in half.

`rgds-appkit` ([sdk/appkit](../sdk/appkit/README.md)) is a C++17 kit for `screens=both` apps: the launcher's look,
input, sound, haptics, keyboard and a desktop simulator. Our apps in `apps/` use it; build them with
`tools/build_apps.py`.

## Limits

- A zip unpacked at boot shows on the shelf after the next library scan.
- `category` and `network` appear in the Store's listing; the Apps shelf ignores them.
- Apps run with the system's full rights. There is no sandbox.
