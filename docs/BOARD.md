# Board layer

The kernel, device trees, U-Boot and input pad under [CORE OS](OS.md), for the RG DS and RG DS Plus. One card image serves both.

**Contents:** [Hardware](#hardware) · [Sources](#sources) · [Kernel config](#kernel-config) · [Kernel patches](#kernel-patches) · [Device trees](#device-trees) · [Input pad](#input-pad) · [Panels](#panels-and-clocks) · [U-Boot](#u-boot) · [Board detection](#board-detection) · [Hardware checklist](#hardware-checklist) · [Dead ends](#dead-ends)

## Hardware

| Part | RG DS |
| --- | --- |
| SoC | Rockchip RK3568 (4x Cortex-A55, Mali-G52) |
| RAM | 3 GB LPDDR3 at 920 MHz, its ceiling |
| Panels | Two 640x480 DSI |
| Touch | Two Goodix GT911: top i2c-3 (`fe5c0000`), bottom i2c-5 (`fe5e0000`) |
| PMIC | RK817 (i2c 0-0020), also codec and charger |
| CPU regulator | SYR827 (0-0040) |
| Speaker amplifiers | Two AW87391 (2-0058, 2-005b) |
| Other | ICM-42607P IMU (2-0068), SW2001 crypto chip (5-003c), no ambient light sensor |
| Wi-Fi/Bluetooth | RTL8821CS: SDIO host `fe000000.mmc`, UART1 |
| Storage | SD card `fe2b0000.mmc` (`sdmmc0`); factory eMMC, never written |
| LEDs | PWM: green power, red status. GPIO: amber charging (GPIO0_C5, keeps its level in deep sleep) |
| Console | `ttyS2`, 1500000 baud |

### RG DS Plus differences

| Area | RG DS | RG DS Plus |
| --- | --- | --- |
| Panels | 640x480, 60.0013 Hz | 1024x768, 59.9986 Hz |
| Input | Mainline drivers + `rgds-pad` | ROCKNIX single-ADC joypad driver |
| Sound | RK817 card, jack and speaker amps | AW88166 amps on I2S3; RK817 for jack and microphone |
| Home key | adc-keys `KEY_HOME` | The BACK key, mapped to `KEY_HOME` |
| Red LED | PWM, dim in sleep | GPIO, full brightness |
| I/O domains `vccio4`, `vccio7` | 3.3 V, 3.3 V | 1.8 V, 1.8 V |
| Second card slot | No | Yes (games card) |

On the Plus the amplifiers need `aw88166_acf.bin` (`package/rocknix-extra-firmware`). Their controls are attenuation (0 loudest, 1023 mute), handled by `Amplifier` in `runtime/audio.py`.

## Sources

Everything is built from source except Rockchip's two blobs. Paths are under `os/buildroot/`.

| Part | Source | Location |
| --- | --- | --- |
| Kernel | Upstream stable 7.2.7 | defconfig |
| Toolchain | Buildroot 2026.02.3, GCC 14, glibc, 6.18 headers | `configs/rgds_os_defconfig` |
| Device trees | RG DS: mainline + our overrides; Plus: BananaLinux/ROCKNIX | `board/rgds/dts`, `dts-patches` |
| Extra drivers | ROCKNIX panel and joypad, our PM config | `board/rgds/kernel` |
| U-Boot | Upstream v2026.01 + fragment + patches | `board/rgds/uboot-*` |
| BL31, DDR init | Rockchip `rk3568_bl31_v1.45.elf`, `rk3568_ddr_1056MHz_v1.23.bin` | `board/rgds/rkbin` |

The hardware layer began as BananaLinux's (MIT), which takes it from ROCKNIX (GPL-2.0); pins are in `board/rgds/ROCKNIX` and credits in [THIRD_PARTY.md](../THIRD_PARTY.md). There is no open RK3568 DDR init.

## Kernel config

`board/rgds/linux-rgds_defconfig` is a `savedefconfig` base. Change settings only in the two fragments, one line with its reason:

- `linux-rgds.fragment`: built-in panels, touch, GPU, squashfs, pstore, logo, no debugfs.
- `linux-board.fragment`: trims drivers the board does not have, and turns off ROCKNIX's debug options and page zeroing.

`own_os_build.py` stops if the built kernel lacks a fragment setting, and reconfigures the kernel when fragments change. `tests/test_kernel_fragments.py` covers this.

- **Page zeroing is off** (`INIT_ON_ALLOC`, `INIT_ON_FREE`): about 3 % less DS emulation work, at the cost of that hardening.
- **Kept built in:** HID pads and keyboards, USB-C audio, USB storage, `SQUASHFS_ZLIB`/`LZO` (PortMaster runtimes).
- **No udev:** a module loads only when a script runs `modprobe`.
- **Regulatory database:** `regulatory.db` is compiled in from `board/rgds/firmware`, because cfg80211 asks for it before the card is mounted. `post-build.sh` fails if the copy differs from the package's.
- `NO_HZ_FULL` and `RCU_NOCB_CPU` are compiled in but inert, see [dead ends](#dead-ends).

`os/device-bench/kbench.c` compares kernel costs between two kernels or command lines.

## Kernel patches

In `board/rgds/linux-patches`; the numeric prefix sets the order. They are applied with fuzz by `external.mk`, not by Buildroot's patch step.

| Patch | Purpose | Needed by |
| --- | --- | --- |
| `1-mainline-0003`, `-0004`, `6-rk3326-003` | `pwm_set_period`, F key into the joypad, input-polldev for the ROCKNIX driver | Plus |
| `2-linux-0002` | RK817 battery and charger names | Both |
| `2-linux-0008` | SD card resume retry | Both |
| `2-linux-0021` | UART1 DMA names (Bluetooth) | Both |
| `2-linux-0026` | AW87391 amplifier driver | RG DS |
| `2-linux-0027` | AW88166 firmware load without stalling boot | Plus |
| `2-linux-0028` | fan53555 accepts the STI8070A | Plus |
| `2-linux-0666` | CMA region 64 MiB | Both |
| `2-linux-1001` | rk356x CPU idle states | Both |
| `2-linux-1011` | Goodix: skip a 60 s config wait | Both |
| `3-default-9901` | Synchronous suspend/resume | Both |
| `5-mainline-rockchip-*` | RK817 charger and fuel gauge fixes | Both |
| `7-rgds-0001` | DSI can probe asynchronously | Both |
| `7-rgds-0002` | VOP2 starts both video ports in step | Both |
| `7-rgds-0003` | 2 A USB input from a wall charger, 1.5 A otherwise; opt-in through `dts-patches/0010`. **On trial, not measured** | Plus |

The RK817 boot check uses the board’s own capacity table. Patch 010 skips the voltage comparison after a failed read or outside the 3.00–4.35 V design range. It uses the saved estimate if the counter read also fails. The cap has a ten-percentage-point tolerance and allows 100 mV of sag while the battery carries the load. Patch 011 applies it with a charger connected too, without the sag allowance while the battery takes charge: a battery too flat to start the handheld only boots on a charger. Patch 012 is the opposite check, for a charge the gauge missed while the handheld was off: it raises a percentage more than 20 points below what the voltage proves, after taking off 50 mV under load or 200 mV per amp while charging. A smaller gap waits for the next rested reading. This is a heuristic. Cold and aged packs can sag more. After changing kernel patches, apply them to the cached kernel tree and run `linux-rebuild`, or start with a clean kernel tree. An incremental image build alone can reuse an old kernel.

## Device trees

`rk3568-anbernic-rg-ds-mainline.dtsi` is mainline's RG DS tree, unchanged. `rk3568-anbernic-rg-ds.dts` includes it and holds only our differences, one commented section per reason:

- Input: key codes, raw stick channels polled every 5 ms, motor PWM at 25 kHz (lower sings audibly).
- Panels: ROCKNIX's `rocknix,generic-dsi` with timings and init sequences; VOP clocks.
- Amplifiers, deep sleep, LEDs kept in sleep, lid pull-up, USB 1.1 off, ramoops.

`rk3568-anbernic-rg-ds-plus.dts` is still a full tree; `dts-patches/0006`-`0009` add 60 Hz panels, 25 kHz motor, `KEY_HOME` and LEDs in sleep.

To prove a tree change is behaviour-neutral, compare the compiled blobs by meaning with `tools/dtb_compare.py OLD.dtb NEW.dtb`.

### Deep sleep

`rockchip_pm_config.c` sends BL31 the sleep mode and wake sources from the `rockchip-suspend` node, and `&pmic_pins` lets the PMIC sleep with the SoC, so the suspend rail settings take effect. Never ship `&pmic_pins` without the node: resume hangs. Wake sources are the PMIC GPIO bank: lid, power key and RTC.

## Input pad

`rgds-pad` (`src/pad`, started by `rcS`) merges `gpio-keys-control`, `adc-joystick` and `pwm-vibrator` into one uinput pad, and hides the sources from `/dev/input`. Everything above the kernel expects this identity:

| Property | Value |
| --- | --- |
| Name, phys | `retrogame_joypad`, `rocknix-singleadc-joypad/input0` |
| Bus, vendor, product, version | `0x19`, `0x484B`, `0x1101`, `0x0100` |
| Buttons | 17; F = `BTN_MODE` (316), Home = `KEY_HOME` (102) |
| Sticks | ±1800, fuzz and flat 32 |
| Rumble | Passed through |

| Mux state (raw ADC channel) | 0 | 1 | 2 | 3 |
| --- | --- | --- | --- | --- |
| Pad axis | X inverted | RY inverted | Y inverted | RX |

The stick maths is ROCKNIX's (`rgds_pad_axes.h`, checked by `tests/test_rgds_pad.py`), with the launcher's calibration from `/run/rgds/stick-calibration` applied. It exits 3 when a kernel joypad exists (the Plus). It writes `/run/rgds/pad-ready` once the pad exists.

- When testing an input table, hold each direction and check which single axis moves (`os/device-bench/pad_log.py`). Checking ranges alone misses swapped axes.
- Hand builds must use Buildroot's flags (`-D_FORTIFY_SOURCE=1 -O2`), or `realpath` buffer bugs only appear in the image.
- The ROCKNIX driver sets motor duty as magnitude/0xFFFF, half of stock's scale; `platform/haptics.hpp` compensates by the pad's name.

## Panels and clocks

- Each video port has its own PLL at 126.4 MHz (VOP0 on HPLL, VOP1 on VPLL); the porches give 60.0013 Hz. Mainline's shared PLL and 59.6 Hz timings are the likely cause of screens blanking on touch.
- `panel-generic-dsi.c` powers panels from probe (`early_power`), so their delays overlap.
- In a panel table, `wait=` is decimal milliseconds, like `delays=`; `seq=`, `dcs=`, `data=` and `read=` are hex. Every wait adds to each wake, once per panel.
- `7-rgds-0002` holds the second port until the first one's frame start, so both screens show a frame at the same vblank (`vop2.in_step`, `vop2.in_step_delay_us`).
- `os/device-bench/vblank_phase.c` measures the offset between the panels.

## U-Boot

U-Boot uses the `quartz64-a-rk3566` defconfig, `uboot-rgds.fragment` and these patches:

| Patch | Purpose |
| --- | --- |
| `001`, `002` | Don't power RK8xx boot-on regulators; SPL tries the SD card first |
| `003` | `altbootcmd` takes the extlinux `FALLBACK` label |
| `004` | SARADC on, to read the board ID |
| `005` | I/O domains set per board in `preboot`, not from Quartz64's tree |
| `006` | SD card at the real 50 MHz (the controller halves its input clock) |
| `007` | LZ4 built with `-O2` and alignment, so unpack time does not depend on code layout |
| `008` | A charger plugged in while off: amber LED for 3 s, charging set as Linux sets it, then off again; the power key wins |

The fragment drops EFI, network, USB, PCI, NVMe, SCSI and SPI flash, scans only for extlinux, keeps no environment, and adds the FAT [boot counter](OTA.md#what-an-update-does) (limit 3).

**Charging while off** works with no LED, because the LEDs are Linux's. `001` turns the handheld off again when a charger started it. Without that option it starts on every charger and cannot stay off on one (tried on the Plus, 2026-12-25). `008` was tried on the Plus on 2026-12-25: amber for 3 s, stays off, and the power key starts it with the charger in. It is not yet tried on the RG DS. Only the charging port does this, not OTG.

**Updates never write U-Boot.** It reaches a handheld through a flashed card or `own_os_push.py --uboot`, and serves both slots, so a broken one means rewriting the card. To restore a saved copy with the card in a computer:

```bash
sudo dd if=u-boot-before-TIME.bin of=/dev/rDISKN bs=512 seek=64 conv=sync
```

Building U-Boot by hand needs `ARCH=arm`, and `PKG_CONFIG_SYSROOT_DIR=/` with `PKG_CONFIG_LIBDIR` on Buildroot's host directory.

## Board detection

SARADC channel 5 is the board ID: about 1.06 V (raw ~607) on the RG DS and 1.8 V (raw 1023) on the Plus. U-Boot cannot trust it, because the Plus's divider is unpowered before Linux, so Linux decides:

1. U-Boot loads `rgds-board.txt` (`rgds_known=rgds` or `rgds-plus`) from the boot partition.
2. Without the file, it guesses from the voltage: 0.8-1.4 V or a failed read is the RG DS, anything else the Plus.
3. It sets `fdtfile` and the I/O domains, and passes `rgds.detected=`, `rgds.adc=` (µV) and `rgds.from=` (`file` or `adc`) to Linux.
4. `board-check` (from `rcS`) calls it a Plus on any reading of 900 or more, and an RG DS only if every reading from 12 to 20 s is within 450-750. It writes the file.
5. If the running device tree is wrong, it restarts once, marked by `rgds-board.reboot`.

So a first boot, or a card moved between handhelds, may boot twice. Tests: `tests/test_board_check.py`.

`post-image.sh` makes two images: `rgds-os.img` (both trees, `FDTDIR`) and `rgds-os-plus.img` (names the Plus tree). Updates and pushes keep `FDTDIR` only when the running U-Boot picked correctly, otherwise they name this handheld's tree (`fit_label` in `runtime/os_update.py`).

## Hardware checklist

Use this after board changes, on each handheld. Flash `RG-DS-OS-<version>.img.gz` ([how](../README.md#install)). If a Plus shows nothing, try `RG-DS-OS-Plus-<version>.img.gz`; it boots from the first card slot.

| Check | Expected |
| --- | --- |
| Screens | Both show the menu, sharp and steady |
| Touch | Tap and drag on both panels land under the finger |
| Buttons | D-pad, face, shoulders, Start/Select, sticks, volume; Home under the screens |
| Sound | Speakers and volume down to silent; headphones take over and give back |
| Game | 5 minutes of a DS game, clean audio, Home opens the menu |
| Microphone | Settings > Microphone level moves |
| Sleep | Lid closed for a minute, then resumes; red LED while asleep |
| Vibration, Wi-Fi, Bluetooth | Menu taps buzz; joins a network; pairs a device |
| Battery | Level plausible; amber LED blinks while charging |

For a report, leave the handheld on for 2 minutes (plug headphones in and out), power off, and send `rgds/logs/hardware.txt`, `dmesg.txt`, `boot.txt` and `launcher.log`. With black screens start at `hardware.txt`: its `cmdline:` line ends with `rgds.detected`, `rgds.adc` and `rgds.from`.

| Symptom | Look at |
| --- | --- |
| Black with the universal image, fine with the Plus image | Detection: `rgds.from`, `board-check` lines, the `preboot` in `uboot-rgds.fragment` |
| Black with both images | Panel timing: try without `dts-patches/0006` |
| No Plus speaker sound | `aw88166` card and `aw88166_acf.bin` in `dmesg`; `usr/libexec/rgds/audio` |
| Volume keys dead on Plus speakers | Amplifier control names (`Left PCM`/`Right PCM` or `PCM`) |
| Sound pitched up or crackling | The 48 kHz `dmix` in `usr/libexec/rgds/audio` |
| Home does nothing | Key code: `dts-patches/0008` |

## Dead ends

- **Faster DDR:** the RAM is LPDDR3, already at its 920 MHz ceiling; Rockchip's 1560 MHz settings are for DDR4/LPDDR4.
- **`nohz_full=3 rcu_nocbs=3`:** about 3 % better for DS, but PSP about 8 % slower because its main loop makes many syscalls.
- **UHS SDR104 in U-Boot:** its `dw_mmc` has no tuning and never reads `sd-uhs-*`.
- **U-Boot boot splash:** it worked but cost 0.45 s for 2 s of logo, since the kernel resets the panels. Kept in `board/rgds/shelved/uboot-splash`.
- **Cutting `vcc_wifi` in sleep:** the handheld did not wake.
- **Upstream PanVK from Mesa 25.0 for DSCore:** it lacks the cached memory the readback needs.
