# CORE OS

CORE OS (`rgds-os` in file names) is our Buildroot Linux for the RG DS and RG DS Plus: it boots from its own microSD card, has a read-only A/B system and no compositor. The kernel, device trees and U-Boot are in [BOARD.md](BOARD.md); releases and updates are in [OTA.md](OTA.md).

**Contents:** [Build and push](#build-and-push) · [Card layout](#card-layout) · [Boot](#boot) · [CPU and GPU](#cpu-and-gpu-layout) · [Display](#display) · [Power and sleep](#power-and-sleep) · [Audio](#audio) · [Bluetooth](#bluetooth) · [Wi-Fi and SSH](#wi-fi-and-ssh) · [Debugging](#debugging)

## Build and push

`os/buildroot/` is the Buildroot external tree (`BR2_EXTERNAL_RGDS`). `tools/own_os_build.py` stages RG DS Core and builds the image in the ARM64 Lima VM, under `~/own-os`.

```bash
make image        # package and engine builds, then the full card images
make push         # write the inactive slot over SSH, on trial, and reboot
make quick-push   # launcher + root filesystem only, then push
make release      # signed release folder, see OTA.md
```

The build needs these first. It stops if one is missing or stale.

| Input | Made by |
| --- | --- |
| Release package in `dist/` | `make package` |
| `build/device/` launcher (must match the tree) | `tools/build.py device` |
| `build/play/device/` | `tools/build_play.py device` |
| `build/panvk-rgds-os/` | `tools/build_panvk_rgds_os.py` |
| `build/engines/tanuki3ds` (3DS; `--no-3ds` to skip on purpose, `--plain-3ds` to take an engine without updates, mods and cheats) | `tools/tanuki3ds/stage_engine.py` |
| `build/engines/armsx2` (PS2; `--no-ps2` to skip on purpose) | `tools/armsx2/stage_engine.py` |
| `build/engines/pocket-native` (optional) | [Build and stage Pocket Native](../tools/pocket_native/README.md#build-and-stage) before `make image` |

Output goes to `.cache/own-os/build/`: `rgds-os.img.gz`, `rgds-os-plus.img.gz`, `rootfs.squashfs`, `Image.lz4`, both device trees, `extlinux.conf`, `u-boot-rockchip.bin` and `build-id`.

| `own_os_build.py` option | Effect |
| --- | --- |
| `--slot-only` | Only what a push writes; deletes the cached card images, so run `make image` before a release |
| `--reconfigure` | Re-read the defconfig (needed after changing it or its kernel fragment list) |
| `--release ZIP` | Use this release package |
| `--stage-only` | Stage without building |
| `--jobs N`, `-- TARGET…` | Parallel jobs; run specific make targets |

The build ID hashes RG DS Core's files only, so two images that differ in the kernel can share it (`uname -a` tells them apart). The image's release is verified against its `manifest.json`, so Buildroot must not strip `usr/share/rgds`. Source archives of the copyleft parts are moved out to `build/os-stage/sources` and published with each release.

Buildroot traps:

- A local package is copied once. The build script dircleans ours; do the same for any new one.
- Changing a package's options does not rebuild it: run `make <package>-dirclean`.
- New defconfig packages are silently absent without `--reconfigure`.
- Post-patch hooks run once, at kernel extraction. `external.mk` copies drivers and device trees again before every kernel build.

### Pushing and flashing

`tools/own_os_push.py HOST` writes the slot that is not running, verifies it and arms the same boot trial as an [update](OTA.md#what-an-update-does). Games and saves are not touched.

| Option | Effect |
| --- | --- |
| `--reboot` | Restart into the new slot |
| `--slot a\|b` | Choose the slot |
| `--switch-only` | Only change which slot boots next |
| `--uboot` | Also write U-Boot at 32K; the old one is saved to `/data/rgds/logs/` |
| `--fdtdir` | Let U-Boot pick the device tree, to test board detection |

`tools/own_os_card.py disks` and `flash IMAGE DISK` write a spare card on macOS. It refuses internal or over-256 GB disks and anything that looks like a stock card (`--erase-stock-looking` lifts only that last check). For the handheld development loop (USB cable, screenshots), see [DEVELOPMENT.md](DEVELOPMENT.md).

## Card layout

| Offset or partition | Contents |
| --- | --- |
| 32 KiB (raw) | U-Boot with SPL and DDR init |
| 1 `RGDS-BOOT` (FAT, 128 MiB at 16 MiB) | `a/`, `b/` (kernel and device trees), `extlinux/extlinux.conf`, `bootcount`, `rgds-board.txt` |
| 2 `rgds-root-a` (768 MiB squashfs) | System slot A |
| 3 `rgds-root-b` (768 MiB squashfs) | System slot B, empty until the first update |
| 4 `rgds-data` (exFAT `RGDS`, rest of the card) | Games, saves, settings, logs |

The first boot creates partition 4; it is named `rgds-new` until formatted, so an interrupted first boot finishes later and a card with data is never reformatted. The handheld's eMMC holds the factory system and is never written.

On the data partition: `rgds/userdata`, `rgds/logs`, `rgds/bios`, `rgds/ssh`, `rgds/state`, `roms/<system>`, `apps/`, `portmaster/`.

To preconfigure a fresh card from a computer, put `wifi.conf` and `authorized_keys` in `rgds-setup/` on the boot partition. They are copied in once.

## Boot

U-Boot picks the device tree and boots the `DEFAULT` slot from `extlinux.conf`. BusyBox init runs `/etc/init.d/rcS`, then keeps `/usr/libexec/rgds/session` running.

1. `rcS` starts `rgds-pad`, sets up audio, finds the boot card from the root filesystem, and mounts `/data` and `/boot` (read-only).
2. It starts the background watchers: games card, logs, zram, sleep check, board check, charger LED, headphones, battery, network.
3. `session` starts the launcher on KMSDRM with `--boot-startup`, so the boot scene is drawn while the hardware probe and library scan run.

If `/data` cannot be mounted, a RAM folder takes its place and the start screen says so. The release is at `/usr/share/rgds/releases/<build>`; the launcher gets `RGDS_OS=1` and `RGDS_SESSION_PLATFORM=independent`, which hide stock-only features.

The kernel goes on the card as a modern LZ4 frame with independent blocks, packed by `post-image.sh`. Don't use the kernel's own `Image.lz4`: it is a legacy frame U-Boot cannot read, and the slot will not boot.

The kernel paints `board/rgds/boot-logo.ppm` until the launcher's boot scene replaces it. The kernel starts about 3 s after power and the launcher about 2 s after that. To measure:

- `/run/rgds/boot-times`: Linux milestones (copied to `rgds/logs/boot.txt`).
- `/proc/device-tree/bootstage`: U-Boot's stage times.
- `os/device-bench/since_reset.c`: time from SoC reset to the kernel.

## CPU and GPU layout

| What | Where |
| --- | --- |
| Device interrupts | CPU 0 |
| Launcher and its helpers | CPUs 0-2 (`taskset`) |
| Games | All CPUs (`all_cpus` in `runtime/linux_platform.py`) |
| DSCore emulation thread | CPU 3, `SCHED_RR` |
| RG DS Play main loop | CPU 3 (`RGDS_PLAY_CPU=3`) |
| `rgds-pad` | CPUs 0-2, `SCHED_FIFO` 10 |

A game must be allowed all four CPUs, or DSCore pins nothing and leaves CPU 3 idle. `rcS` sets the GPU governor to `performance`. Power modes and clocks are in [PERFORMANCE.md](PERFORMANCE.md).

## Display

Everything draws straight to KMS: SDL's KMSDRM driver with GLES2 on Panfrost (Mesa 25.0). The session sets `SDL_RENDER_BATCHING=1`; without it, naming a render driver turns batching off and a panel takes 35-170 ms to draw.

- Both panels refresh at 60 Hz and the kernel starts them [in step](BOARD.md#panels-and-clocks).
- DSCore runs with `DS_PACE=display`, locking to that grid to cut input latency.
- DSCore's 2x-5x renderer uses upstream PanVK (Mesa 26.2.5) in `/usr/lib/rgds-panvk`, with `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`.
- Port processes get DRM leases for a panel, see [PORTS.md](PORTS.md).

The bottom touchscreen is passed as `RGDS_TOUCH_DEV` (i2c at `fe5e0000`). The top one (`fe5c0000`) is used by library zoom (`RGDS_TOP_TOUCH_DEV`).

Other systems run as libretro cores from `/usr/lib/libretro`, built as `os/buildroot/package/libretro-*`; see [PLAY.md](PLAY.md).

## Power and sleep

[Pocket encounters](NETWORK.md#pocket-encounters) is a one-time, opt-in 15-minute activity. It shares the
music player's dark-screen lid handling while active. Power cancels the walk before suspend. No wake alarm,
background scan during suspend or automatic restart is added.

The launcher runs `reboot` and `poweroff` itself; `rcK` stops the launcher, network and cards. A short power press sleeps, a 2 s hold saves the game and powers off, and the press that wakes is ignored. Closing the lid sleeps.

### What a sleep does

`/usr/libexec/rgds/power suspend` does this in order:

1. Writes `phase=pre` with the launcher's token to `/run/rgds/suspend-state`.
2. Lights the red status LED dimly, powers Wi-Fi and Bluetooth down and unbinds the USB gadget.
3. Writes `mem` to `/sys/power/state` (`deep`).
4. On a real wake, restores USB and panels, writes `phase=post`, then brings the radios back in the background (Wi-Fi takes about 7 s).

A wake with the lid still closed, not caused by the power key (charger, RTC, USB), goes back to sleep. A sleeping RG DS draws roughly 15-25 mA.

The USB gadget must be unbound for sleep. Left bound on a wall charger, the suspend fails with `-11` and the handheld stays awake under the lid.

### Safety nets

- **Shallow fallback.** If a deep sleep ends in a cold boot (soon after, or with plenty of charge), `rgds/sleep-shallow` is created and that handheld uses `s2idle` from then on. Delete the file to try deep sleep again.
- **RTC checks (opt-in).** A number of seconds in `rgds/sleep-check` (e.g. `21600`) wakes dark to check the battery, and powers off at 5 % or after 3 days unplugged. Off by default because the first test froze the handheld.
- **Low battery.** `battery-watch` asks the launcher to save and power off after three 30 s readings at or under 3 % with no charger, and forces `poweroff` after 45 s. It also records the history behind Settings > Power > Battery health.

Sleep history and failures (with the device that blocked them) are in `rgds/logs/sleep.log`; PMIC registers are saved as `pmic-before-sleep.txt` and `pmic-boot.txt`. For drain measurements, use the raw coulomb counter `rk817-charger` logs in `dmesg` at suspend and resume, not sysfs `charge_now`.

### Idle and LEDs

Settings > Power has **Menu idle sleep** (default 10 min), **Dim when idle** (25 % brightness, default 1 min) and **Sleep timer in games** (default off). There is no ambient light sensor, so no auto brightness. `runtime/idle_watch.py` applies the last two during games.

The amber LED blinks while charging and is solid when full (`charge-led`). The dim red LED means asleep.

Asleep, a blink cannot run, so `power suspend` holds the amber LED steady: lit on a charger, dark on battery. For that it is a GPIO LED on both boards; the kernel turns PWM LEDs off at suspend. It is set again when the charger goes in or out with the lid closed, which already wakes the handheld for a moment. Nothing wakes it when the charge completes, so asleep the steady amber means "on the charger", not "full". Sleep depth and wake sources are unchanged.

## Audio

`/etc/asound.conf` plays through files in `/run/rgds` that ALSA re-reads at every open, so the output can change while programs run. `/usr/libexec/rgds/audio setup|route|cards` writes them.

| File | Contents |
| --- | --- |
| `audio-local.conf` | This handheld's own output (`pcm.rgds_speaker`) |
| `audio-out.conf` | Current output: local, or a Bluetooth headset |
| `audio-capture.conf` | Microphone (`pcm.rgds_mic`) |
| `audio-mixer` | Card and kind (`rk817`, `aw88166`) the volume follows |
| `audio-route`, `bt-sink` | `speaker`/`headphones`, and headset address; the launcher reopens its sounds when either changes |

Playback is a shared `dmix` at 48 kHz S16 stereo. Mainline's RK817 volume control is `Master` (stock calls it `DAC`), so code must try both.

`headphones` follows the jack. On the RG DS it switches the `Internal Speakers` pin; on the Plus it moves playback between the two cards (see [BOARD.md](BOARD.md#rg-ds-plus-differences)). A running game keeps the card it opened.

## Bluetooth

The RTL8821CS Bluetooth half is on UART1 and nothing starts at boot. Use Settings > Connectivity > Bluetooth and Bluetooth devices (Y scans, A connects, X forgets), or `/usr/libexec/rgds/bt on|off|status|save`.

- Pairings live on a tmpfs, saved to `rgds/bluetooth.tar`, because BlueZ's folder names contain colons that exFAT cannot hold.
- A paired controller is an ordinary joystick. A paired headset plays through bluez-alsa (A2DP source only).
- The menu switches to a headset at once; a game uses it from its next launch. `bt-audio volume N` sets its volume.
- Codecs, in the order preferred: LDAC (adaptive bit rate), aptX HD, aptX, SBC. The device list shows the one in use.
- LDAC comes from our `libldac` package; `libldac.mk` adds `--enable-ldac` to bluez-alsa.
- Don't enable AAC (`BR2_PACKAGE_FDK_AAC`): its licence is GPL-incompatible and grants no patent licence.
- The Bluetooth config `rtl8821cs_config.bin` is a link made by `post-build.sh`.

## Wi-Fi and SSH

`/usr/libexec/rgds/net up|down|wifi|wifi-off|wifi-sleep` controls them.

- `wpa_supplicant` uses `rgds/wifi.conf`; the Settings page drives its control socket (`runtime/wpa_wifi.py`), so passwords never appear in argv.
- `rgds/wifi-off` keeps Wi-Fi off across boots.
- [Beam hotspot](BEAM.md#without-a-router) uses `hostapd` and a separate `udhcpd` on wlan0. Reconfigure older
  Buildroot output directories with `python3 tools/own_os_build.py --reconfigure` to include hostapd.
- `wpa-event` gets an address on each join, keeps it across mesh access point hops and sets the clock by NTP once per boot.
- If `wlan0` does not appear (`sdio read32 failed: -110` after a warm restart), the chip is power-cycled by unbinding `fe000000.mmc`. The same message during probe is harmless if Wi-Fi then comes up.
- The regulatory database is [built into the kernel](BOARD.md#kernel-config).
- SSH (Dropbear, key only, user `root`) starts when `rgds/ssh/authorized_keys` exists. The handheld answers as `rgds.local`.

## Debugging

| File | Contents |
| --- | --- |
| `rgds/logs/launcher.log` (`.1`-`.5`) | Launcher output, exit status, and `dmesg` after a crash |
| `rgds/logs/messages.txt`, `dmesg.txt` (`.prev.txt`) | System and kernel log, copied every minute |
| `rgds/logs/hardware.txt` | Model, command line, sound cards, panel modes, messages (written at 20 s and 2 min) |
| `rgds/logs/pstore/N/` | Kernel panic records from the previous boot |
| `rgds/userdata/logs/crashes.log`, `sleep-journal.jsonl` | Launcher crashes; sleep history |
| `/run/rgds/messages` | Live system log |

- Serial console: `ttyS2` at 1500000 baud. For display faults add `drm.debug=0x1e loglevel=8` in `extlinux.conf`.
- A kernel panic restarts after a few seconds. Settings > Updates > Save device report collects the logs.
- Before holding the launcher for a hand run, let a pushed slot commit (60 s after start). Otherwise `rcS` reboots after four minutes.
- Init respawns the launcher; `killall rgds-launcher` restarts the menu.
- Input latency and boot tools are in `os/device-bench/` (`latency.py`, `game_latency.py`, `press_to_flip.py`, `vblank_phase.c`).

Memory: 512 MiB lz4 zram swap with `vm.swappiness=0` guards against the OOM killer; `rgds/zram-off` disables it. A games card in the Plus's second slot mounts at `/media/tf2` (see [DEVELOPMENT.md](DEVELOPMENT.md)).
