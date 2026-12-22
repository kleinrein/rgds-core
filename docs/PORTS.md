# PortMaster ports

RG DS OS runs the real, upstream [PortMaster](https://portmaster.app/): ports sit in the library beside your other
games, with the top screen for the game and the bottom one for information and the menu.

[Set up](#set-up) · [Add game files](#add-game-files) · [Playing](#playing) · [Limits](#limits) ·
[Tested](#tested) · [How it works](#how-it-works)

## Set up

1. Turn on **Settings → Library → Show all systems**.
2. In Games, open **Ports** and start **PortMaster**, its first entry. The first start needs Wi-Fi: it downloads the
   latest PortMaster and the libraries ports expect.
3. Get, update and remove ports in PortMaster's own interface. It updates itself.

- Offline, copy `PortMaster.zip` into `/data/portmaster/autoinstall/` and start the entry.
- Installed ports appear in Ports with their own pictures, and count in Favourites, Recents and playtime.
- A Kid profile needs **Ports** on.

## Add game files

Many ports need files you bought. Pressing A on one that is not ready opens **Add game files**.

- Scan the QR code with a phone, or open the address shown on a computer and type the four-digit code.
- Drop files or folders on the page. Uploads resume after a dropped connection, and zips can be unpacked on the
  handheld.
- **Play** starts the port without them; **How to get the files** shows its instructions.
- The page runs only while this screen is open, and stops after 30 idle minutes.

With file sharing on and PortMaster installed there is also a **PORTS** share for `/data/portmaster/ports`.

## Playing

| Control | Action |
|---|---|
| Home | Open or close the game menu (the port is frozen) |
| RG button | Game switcher |
| Home shortcut | Return home |
| Select + Start | Quit, in ports that support it |

- The menu has Resume, Sound, Brightness, Restart port, Return home and Game switcher.
- Ports have no save states: **save in the game** before Return home, Restart or switching.
- Closing the lid sleeps as usual.
- In PortMaster itself, Home offers to go back or close it.

The bottom screen's info page has **Menu**, **Switch**, **Home** (hold), brightness, **Touch screen** and
**Turn off screen**.

**Touch screen** turns the lower panel into a mouse over the top one, with a dimmed copy of the picture under it.
Tap is a left click, drag holds the button, and holding still right-clicks. Hold the corner pill to leave. The
choice is kept per port.

For [Pocket Native 0.7.x](3DS.md#where-builds-go), copy the kit output to `roms/3ds/` and use the 3DS shelf.
Older Ports launchers that call `pocket-native/run.sh` still work when the matching engine and build are beside
the launcher. They use their own menu and both screens without PortMaster.

## Limits

| Port type | Works |
|---|---|
| aarch64, with or without a PortMaster runtime | Yes |
| Desktop OpenGL | Through gl4es |
| armhf only | Through the 32-bit layer, except binaries inside a squashfs runtime |
| x86_64 only | No |

- `/data` is exFAT: a port whose zip contains symlinks does not unpack.
- A port that replaces `LD_PRELOAD` entirely gets no display.
- OpenMW does not run (it needs a debug OpenSceneGraph build).
- Nanosaur does not keep its settings (it writes to a ROCKNIX-only path).
- Apotris crops on 4:3 panels unless Integer Scale is turned off in its options.

## Tested

Run on the handheld: Wizznic (native SDL2), Bugdom (gl4es), Sokobrawn (armhf GameMaker), Magical Broom Extreme
(GLES 1), Chromium B.S.U., and YTC and PocketTube v1.1 (YouTube clients, RG DS Plus; PocketTube played 360p and
480p through the system's `/usr/bin/mpv`).

Not checked: pad presses inside ports and PortMaster's interface, Westonpack ports' pad input, touch-screen mode in
a port with its own udev-less SDL, and the Add game files page on the real network.

We do not ship, list as ours, or mirror third-party ports such as PocketTube.

## How it works

PortMaster's files are never edited in place. We add files it already knows how to use, and rewrite them after
every PortMaster install or update.

| Code | Does |
|---|---|
| `runtime/portmaster.py` | Install (MD5 and SHA-256 checked), overlay, covers, `port.ini` notes |
| `runtime/portmaster_compat.py` | The compat layer |
| `runtime/port_files.py`, `runtime/qr.py` | The upload page |
| `src/runtime/plan_ports.hpp`, `launch_ports.hpp` | Launch plan, runner, panel leases |
| `src/launcher/port_menu.hpp` | Info page, menu, touch mode |

### Folders

| Path | What |
|---|---|
| `/data/portmaster/PortMaster/` | The control folder (`XDG_DATA_HOME` is `/data/portmaster`) |
| `/data/portmaster/ports/` | Port scripts and game folders (`HM_PORTS_DIR` and `HM_SCRIPTS_DIR`) |
| `/data/portmaster/home/` | The ports' `$HOME` |
| `/data/portmaster/rgds/` | The compat layer |
| `/data/portmaster/rgds.ini` | Installed version and when the overlay was applied |
| `userdata/library/<key>/` | `port.ini` (`needs_files`, `target`, `instructions`), `port-files.ini`, `touch.ini` |

### Overlay

| File in the control folder | Why |
|---|---|
| `control.txt` | Our folders, `ESUDO=""`, the pad line, panel size, armhf capability. Upstream's is kept as `control.upstream.txt` |
| `mod_RG DS OS.txt` | `GODOT_OPTS` for the panel size, `pm_platform_helper` |
| `libgl_RG DS OS.txt` | No `LIBGL_FB`: PortMaster's default sets 4, and gl4es then draws nothing on Panfrost |
| `gamecontrollerdb.rgds.txt` | The `retrogame_joypad` mapping, A on the East button |

### Runner

- Each port runs in a private mount namespace and a cgroup2 leaf (mounted at `/run/rgds-cgroup`). Freeze stops the
  whole tree; on exit `cgroup.kill` ends what is left and its squashfs mounts vanish.
- Return home sends SIGTERM to the tree, waits 3 s, then kills it.
- The port's namespace binds our PortMaster onto `$HOME/.local/share/PortMaster` and `/roms/ports/PortMaster`.
- Ports are never preloaded with `librgdsbridge.so`: it would break their own `LD_PRELOAD` chains.

### Panels

There is no compositor, so the runner is DRM master and leases each panel: the top one to the port, the bottom one
to the menu helper. A preloaded `librgds-drm-lease.so` (`runtime/portmaster_files/kms/$LIB/`, built by
`tools/build_compat_stubs.py`) turns opening the card into receiving a lease.

- The helper inherits its lease (`RGDS_DRM_LEASE_FD`).
- Each port process asks for its own over `RGDS_DRM_LEASE_SOCKET`, revoking the previous one. Do not share one
  lease between processes: they read each other's page-flip events and crash.
- A lessee sees only its own panel, so any SDL finds the top one as display 0.

### Compat layer

Pinned Ubuntu and Debian packages, downloaded on the handheld by version and SHA-256; nothing is shipped in our
release. It adds only what the image lacks and is rebuilt when a manifest changes.

| Manifest | Contents |
|---|---|
| `compat-rgds-os.json` | 171 Ubuntu 20.04 arm64 packages: libraries (`rgds/lib`, last on the path), GNU tools (`rgds/bin`, first on `PATH`), gl4es |
| `compat-rgds-os-armhf.json` | 168 Debian 12 armhf packages: 32-bit glibc, SDL2 and Mesa (`rgds/armhf`) |

- armhf uses Debian 12 because Ubuntu 20.04's 32-bit SDL2 has no KMSDRM.
- For armhf ports the runner points each program's ELF interpreter at `/tmp/rgds-ld-armhf.so.3`.
- gl4es is added only for ports whose binaries need `libGL` and bring none, and for Ren'Py. Never for Westonpack
  ports: a system `libGL` breaks its probing.
- Make manifests with `tools/portmaster_compat_manifest.py`; find missing libraries with
  `tools/portmaster_audit.py`. Take the device's library list from the loader's own folders only
  (`find lib usr/lib -maxdepth 1`), or private copies hide missing ones.

The `compat.json` and `compat-armhf.json` manifests and `/mnt/mmc` paths in the code are for the dropped stock
firmware.

Tests: `tests/test_portmaster*.py`, `tests/test_port_files.py`, `tests/test_drm_lease.py`.
