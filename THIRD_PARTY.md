# Third-party components and provenance

RG DS Core is released under the GNU General Public License, version 3 or later (see [LICENSE](LICENSE)). Community shader presets are provisioned into the ignored `vendor/engines/` bundle; no DraStic, BIOS or other proprietary file is shipped.

| Component | Source | Treatment |
| --- | --- | --- |
| Network file sharing | [Samba](https://github.com/samba-team/samba/tree/samba-4.25.0), pinned version 4.25.0 and source SHA-256 in `tools/build_samba.py`. | GPL-3.0-or-later ARM64 source build. The private package includes the full corresponding source, a small relocation patch, build recipe, license, build/ABI records and copyright notices for private runtime libraries under `services/samba/`. SMB1, printing, directory services and firmware installation are disabled. |
| PortMaster compat layer (downloaded on the handheld, not bundled) | Ubuntu 20.04 (focal) arm64 and armhf packages from ports.ubuntu.com (a few from Ubuntu 18.04 and from Debian 10 on archive.debian.org where focal lacks a library), Rockchip's 32-bit `libmali-bifrost-g52-g24p0-wayland-gbm.so` from the JeffyCN/mirrors libmali branch (stock card); on RG DS OS, Debian 12 (bookworm) armhf packages from deb.debian.org with snapshot.debian.org as the pinned fallback, Mesa and SDL among them, and PortMaster's gl4es build from a PortMaster port zip; each pinned by SHA-256 in `runtime/portmaster_files/compat*.json`. | Fetched by `runtime/portmaster_compat.py` into `/mnt/mmc/portmaster/rgds/` (RG DS OS: `/data/portmaster/rgds/`) when the owner uses PortMaster, the way PortMaster fetches its own runtimes; nothing from them is in the RG DS Core package. The packages keep their Debian copyright and licence files in Ubuntu's archive. Ours: the stubs in `runtime/portmaster_files/armhf/` and `gl4es/` (`tools/build_compat_stubs.py`: empty libraries that name `libmali.so.1` or `libGL.so.1`) `gl4es/librgds-gl-attrs.so`, a small SDL preload for gl4es on Mali, and `kms/*/librgds-drm-lease.so`, the preload that hands RG DS OS's DRM panel leases to ports. |
| Android for the Android shelf (downloaded on the handheld, not bundled) | [redroid](https://github.com/remote-android/redroid-doc) 12, arm64: one layer of `redroid/redroid` on Docker Hub, pinned by SHA-256 in `runtime/android.py`. | Fetched into `/data/android` when the owner asks for it; nothing from it is in the image. Android is Apache-2.0 with parts under other licences. Ours, in `runtime/android_files/`: empty disk heads, the sound driver (`src/android/hal.c`) and `overlay.apk`, which only changes one setting. |
| PortMaster's app icon (`runtime/portmaster_files/icon.png`, and `assets/systems/ports.bmp` made from it by `tools/prepare_ports_icon.py`) | PortMaster-GUI's `trimui/icon.png`, from PortsMaster/PortMaster-GUI on GitHub | MIT (PortMaster-GUI, notice below); shown as the PortMaster entry's cover before PortMaster is installed and as the Ports system's icon. |
| Realtek RTL8821CS Bluetooth firmware (RG DS OS image only) | linux-firmware 20251011 through Buildroot (`rtl_bt/rtl8821cs_fw.bin`, `rtl_bt/rtl8761b_config.bin`), the same files Debian's firmware-realtek ships; upstream links `rtl8821cs_config.bin` to `rtl8761b_config.bin` and `os/buildroot/board/rgds/post-build.sh` makes that link | Realtek's redistributable firmware licence (`LICENCE.rtlwifi_firmware.txt` in linux-firmware); loaded by the kernel's `btrtl` only when Bluetooth is switched on. |
| DSperate | Upstream [beebono/DSperate](https://github.com/beebono/DSperate), forked at commit `1b76c355109c9f7576363ccc023927b3137d3c6f` and merged through `5ad9c21b` (v4.0.1, 2026-11-22; dscore/FORK.md). | The GPL-3.0-or-later base DSCore is forked from (see RG DS Experimental fork). DSperate itself is no longer packaged. |
| mGBA (RG DS Play) | Upstream [mgba-emu/mgba](https://github.com/mgba-emu/mgba), pinned commit `143adf5aa2a60c6036810b0cd72445e13d74b0e6` in `tools/build_play.py`. | MPL-2.0. Unmodified libmgba (GBA, GB and GBC cores, with its bundled zlib on the handheld) linked statically into `play/`. Packaged at `emulators/rgds-play/` with `COPYING.mgba` (MPL-2.0), `COPYING` (GPL-3.0) and `source.tar.gz` (RG DS Play's sources and the pinned mGBA tree); `build.json` records the commit, file hashes and ELF ABI (`tools/build_play.py`). |
| rcheevos (RetroAchievements in RG DS Play) | Upstream [RetroAchievements/rcheevos](https://github.com/RetroAchievements/rcheevos) v12.5.0, pinned commit `1433173220a7eaede6a9ed7a18e94117be1821e0` in `tools/build_play.py`. | MIT. Unmodified rc_client, runtime, API, hashing and rc_libretro sources compiled into `rgds-play` (3DS decryption left out). Packaged with `COPYING.rcheevos`; the pinned tree is in `source.tar.gz`. DSCore carries its own vendored copy (`dscore/src/cheevos/rcheevos`). |
| stb_image (scanned manuals in RG DS Play) | Sean Barrett's [stb](https://github.com/nothings/stb) `stb_image.h` v2.30. | Public domain (Unlicense) or MIT, the user's choice, as its own header says. Copied unmodified to `play/src/third_party/stb_image.h`; `stb_image.cpp` (ours) builds its JPEG, PNG, BMP and GIF decoders from memory. Manuals themselves are the player's own files and are never bundled. |
| libretro API header (RG DS Play's libretro core adapter) | `libretro.h` from the libretro project, MIT, as bundled in the pinned mGBA tree (`src/platform/libretro/libretro.h`). | Copied unmodified to `play/src/core/libretro/libretro.h`, with its licence text at the top. `play/src/core/libretro_core.cpp` (ours) loads a core through it. |
| Play! (experimental PS2) | [jpd002/Play-](https://github.com/jpd002/Play-/tree/fcca0c4ad8dc6cbc4f182194a067247a9c564f7c) | BSD-2-Clause. Native GLES, sparse IOP block lookup and idle-frame patches in `os/buildroot/package/libretro-play`. The image carries the notice in `/usr/share/licenses/libretro-play/License.txt`. |
| libretro cores on RG DS OS (FCEUmm, Snes9x, PicoDrive, Mupen64Plus-Next, PCSX ReARMed, Fuse, VICE, PPSSPP, Flycast, YabaSanshiro, gw-libretro, ScummVM, Beetle VB, Caprice32, ProSystem, a5200, Handy, Beetle WonderSwan, Beetle NeoPop, mame2003-plus) | Built by Buildroot from the pinned upstream commits in `os/buildroot/package/libretro-*` (recipes after BananaLinux's). FCEUmm, Mupen64Plus-Next, PCSX ReARMed, VICE, Beetle VB, Beetle WonderSwan and Beetle NeoPop (beetle-ngp) GPL-2.0; PPSSPP GPL-2.0-or-later, with FFmpeg linked in from its own prebuilt libraries; Flycast GPL-2.0-or-later, with its bundled libraries (libchdr, libzip, zstd and others) linked in; YabaSanshiro GPL-2.0-or-later, with its bundled libchdr, FLAC, LZMA and zlib linked in; Fuse GPL-3.0; the cxd4 RSP interpreter inside Mupen64Plus-Next CC0; Snes9x and PicoDrive non-commercial licences; Caprice32 (libretro-cap32) GPL-2.0 for the emulator with a non-commercial licence on its libretro port; ProSystem and a5200 GPL-2.0 (a5200 with the Altirra 5200 OS it carries); Handy zlib; mame2003-plus the MAME non-commercial licence, built with only Nintendo's two-monitor cabinets (`two_monitors.py`). | Installed as `/usr/lib/libretro/*_libretro.so` on RG DS OS only, never in a release package; RG DS Play loads one per game. Their licence files are kept by Buildroot's legal-info. |
| EasyRPG Player (RPG Maker 2000/2003 games in RG DS Play, RG DS OS only) | Upstream [EasyRPG/Player](https://github.com/EasyRPG/Player) 0.8.1.1 (commit `78328fa29f465315291e161130e6682f69410370`) with its libretro-common submodule, and [EasyRPG/liblcf](https://github.com/EasyRPG/liblcf) 0.8.1 (commit `92c4450a1bc1acb58bd02bbb99b57e5036919cdf`). EasyRPG's bundled fonts (Shinonome, ttyp0, Baekmuk, WenQuanYi) come with the core. | GPL-3.0-or-later (Player), MIT (liblcf). Built by `os/buildroot/package/libretro-easyrpg` with `0001-rgds-libretro-frontend.patch` (frame-driven clock and sound, mouse and keyboard input, Start/Select mapping, save folder) and `package/liblcf` (static, into the core), installed as `/usr/lib/libretro/easyrpg_libretro.so`. No RTP or game files are bundled: the RTP is the owner's own copy. |
| Ruffle (Flash games in RG DS Play, RG DS OS only) | Upstream [ruffle-rs/ruffle](https://github.com/ruffle-rs/ruffle) v0.8.0 (commit `cd4cb8f45f144d5a9209f496ee09b60ad136b5b3`), with its crates from crates.io as `play/ruffle/Cargo.lock` pins them (wgpu, naga, symphonia, gc-arena and others; MIT, Apache-2.0, BSD, Zlib and Unicode licences). Ruffle's built-in fallback font is Noto Sans (SIL OFL-1.1). | MIT OR Apache-2.0. Ruffle crates linked into our libretro core `play/ruffle`, unmodified except `ruffle_render_wgpu`, vendored in `play/ruffle/vendor/ruffle_render_wgpu` with its chunk buffers made a ring (marked in its `Cargo.toml` and `src/surface/buffers.rs`) (MIT OR Apache-2.0), built by `os/buildroot/package/libretro-ruffle` and installed as `/usr/lib/libretro/ruffle_libretro.so`. Flashpoint Archive's database and game packs are the owner's own copies: nothing from Flashpoint is bundled or downloaded. |
| FFmpeg 6.1 and libopenmpt, for the music player on RG DS OS | Built by Buildroot from its own packages (`BR2_PACKAGE_FFMPEG`, without its GPL or non-free options: LGPL-2.1-or-later; `BR2_PACKAGE_LIBOPENMPT`: BSD-3-Clause). | Installed as shared libraries in the RG DS OS image only; the music engine (`os/buildroot/package/rgds-music`, this repository's `src/music`) links to them. Their licence files are kept by Buildroot's legal-info. |
| Bluetooth audio codecs on RG DS OS (bluez-alsa 4.3.1, libopenaptx 0.2.1, libldac 2.0.2.3) | Built by Buildroot: bluez-alsa (MIT) and libopenaptx (GPL-3.0-or-later, aptX and aptX HD) from its own packages, libldac from `os/buildroot/package/libldac` (AOSP's LDAC encoder as EHfive/ldacBT releases it, Apache-2.0). bluealsa links libbluetooth (GPL-2.0-or-later), libopenaptx and libldac together, which the GPL-3.0 and Apache-2.0 terms allow. No AAC: Fraunhofer's FDK AAC licence is not GPL-compatible and grants no patent rights. | Installed in the RG DS OS image only (`bluealsa`, `libopenaptx.so.0`, `libldacBT_enc.so.2`, `libldacBT_abr.so.2`). Their licence files are kept by Buildroot's legal-info. |
| Tanuki3DS (Nintendo 3DS engine, in the OS image) | Upstream [burhanr13/Tanuki3DS](https://github.com/burhanr13/Tanuki3DS), commit `879a1e7`, GPL-3.0, with [SDL](https://github.com/libsdl-org/SDL) 3.2.24 and [Mesa](https://mesa3d.org) 25.2.8. | Forked: our changes are the `rgds` branch of [kleinrein/Tanuki3DS-rgds](https://github.com/kleinrein/Tanuki3DS-rgds); `tools/tanuki3ds` holds the build scripts and the `rgds-*.patch` files the build applies on top. |
| 3DS cheat list (`cheats.db` beside the 3DS engine, in the OS image) | [FlagBrew/Sharkive](https://github.com/FlagBrew/Sharkive), commit `aeab5fd3b001ed22c013efd1a02b092575d825ed`, its `3ds` folder. Maintained by JourneyOver, with codes from [its contributors](https://github.com/FlagBrew/Sharkive/graphs/contributors). | GPL-3.0. Only repacked: `tools/tanuki3ds/build_cheats.py` puts the text files, one per title, into one compressed file. Its licence is beside it as `cheats.LICENSE`. The codes are not ours and most have not been checked. No game code or data is included beyond the values in the codes. |
| ARMSX2 (PlayStation 2 engine, in the OS image) | Upstream [ARMSX2/ARMSX2](https://github.com/ARMSX2/ARMSX2), commit `30f990c113`, GPL-3.0, with [OpenPS2BIOS](https://github.com/TamaribaEmu/OpenPS2BIOS) 0.8 (MIT) and Ubuntu's libcurl, lz4, WebP and zstd. No Sony firmware is included. | Patched: `os/device-bench/ps2_arm_*`. The source, patches and recipe are `engines/armsx2/source.tar.gz` in the release's sources; licences are in the engine's `licenses` folder. |
| Eden (Nintendo Switch engine, in development, not in the OS image) | Upstream [eden-emu/eden](https://git.eden-emu.dev/eden-emu/eden), commit `8bc56280e7`, GPL-3.0-or-later, with SDL 3.4.8, FFmpeg, OpenSSL 4.1.1, Boost 1.92, Opus and the other libraries its `NOTICE` lists, and Debian's Vulkan loader and zstd. No Nintendo keys, firmware or games are included. | Changed by us (`tools/eden/rgds-headless.patch`); not an official Eden build. This repository holds only our patch and the recipe (`tools/eden`). |
| Pocket Native (optional 3DS engine) | [whovian64/pocket-native v0.7.1](https://github.com/whovian64/pocket-native/releases/tag/v0.7.1), commit `97533799075a574d0f211679e84a9bc06c582ed2`. | MIT. [Local frontend changes](tools/pocket_native/README.md) connect the RG DS menu. The staged engine includes `LICENSE`, `CREDITS.md` and the font licence `OFL.txt`. |
| GBA DS (idea and profile facts) | [kyannon/gba-ds](https://github.com/kyannon/gba-ds), GPL-3.0. | No code copied. RG DS Play's companion screen is our own implementation of GBA DS's shadow-copy map idea; the memory addresses and pixel probes in `play/profiles/gba/AMTE.ini` and `A2CE.ini`, and the racing register checks in `AMKE.ini`, were first found by GBA DS and are credited in those files. |
| Game Boy disassemblies (profile facts) | [pret/pokered](https://github.com/pret/pokered), [pret/pokeyellow](https://github.com/pret/pokeyellow), [pret/pokecrystal](https://github.com/pret/pokecrystal), [pret/pokegold](https://github.com/pret/pokegold) symbols, [zladx/LADX-Disassembly](https://github.com/zladx/LADX-Disassembly), [Stewmath/oracles-disasm](https://github.com/Stewmath/oracles-disasm), [metroidret/M2RoS](https://github.com/metroidret/M2RoS), [ElectroDeoxys/warioland3](https://github.com/ElectroDeoxys/warioland3). | No code or data copied. RAM addresses, record layouts, character sets and the locations of the games' own tables in `play/profiles/gb/*.ini` and `play/src/companion/party_gb.cpp` / `automap.cpp` come from these projects and are credited in those files; graphics are read from the player's own cartridge at run time. |
| Game RAM maps and facts (profile facts) | [Data Crystal](https://datacrystal.tcrf.net/) (Wario Land: Super Mario Land 3 and Wario Land 3 RAM maps; The Legend of Zelda, Metroid, Castlevania II, Duck Hunt, Super Mario Kart, F-Zero and Super Metroid RAM maps), [Super Mario Wiki](https://www.mariowiki.com/) (Wario Land: Super Mario Land 3's courses per world and ending money), [P.JBoy's Super Metroid bank logs](https://patrickjohnston.org/bank/), [maxim-zhao/psrp](https://github.com/maxim-zhao/psrp) (SMS Power!'s Phantasy Star disassembly), [n64decomp/mk64](https://github.com/n64decomp/mk64) (Mario Kart 64's Player struct and gPlayers) and [Skelux's MK64 memory map](https://wiki.skelux.root.sx/wiki/mario_kart_64/memory_map) (the course), the zelda3 reverse engineering of A Link to the Past and scawful's Hyrule Navigator RAM notes. | No code or data copied. The addresses and numbers are facts, credited in `play/profiles/gb/SUPERMARIOLAND3.ini`, `AW8A.ini` and the `play/profiles/nes`, `snes`, `sms` and `n64` profiles. |
| GBA colour model (GBA Color, GBA screen presets) | Pokefan531's GBA LCD colour model, public domain, as published in libretro's `handheld/shaders/color/gba-color`. | Its gamma, luminance and colour-mixing constants are used in our own presets `assets/shaders/gba_color.dsd` and `gba_screen.dsd`; no shader file copied. |
| Game Boy screen colours (Screen colours: Game Boy, Pocket, Light) | SameBoy's measured DMG, MGB and GBL palettes, MIT licence (Lior Halphon). | Four colour values per handheld in `play/src/ui/gb_palettes.hpp`; no code copied. The Game Boy Color's per-game colours come from mGBA's own table (`GBOverrideColorFind`), linked as part of mGBA. |
| Community shader presets (LCD1x, Sharp bilinear, zFast LCD, NDS Color, Natural Vision and their combinations) | jdgleaver's [drastic_ds_shaders](https://github.com/jdgleaver/drastic_ds_shaders), provisioned into the ignored `vendor/engines/shaders/`. | GPL-2.0-or-later (used here under GPL-3.0), built on public-domain code by Gigaherz, rsn8887 & TheMaister, Hyllian & Sp00kyFox and on Greg Hogan's (SoltanGris42) zfast_lcd; notices audited per file. Packaged unmodified by `tools/package.py`, keeping each file's licence comment and the pack's README. Each `.dsd` is its own GLSL source. |
| SDL2 | Installed host library and headers. DSCore and RG DS Play link against a source-built SDK pinned to official SDL2 2.32.10 (`tools/engine_toolchain.py --fetch`). | zlib licence. The SDK is link-time only; the handheld's own SDL is used at run time. |
| Nunito (DS rounded option) | [Google Fonts Nunito](https://github.com/google/fonts/tree/main/ofl/nunito); exact commit in `assets/fonts/source/PROVENANCE.txt`. | SIL Open Font License 1.1. Unmodified variable source font, full license and baked weight-600 atlases are bundled. This is a DS-inspired alternative, not Nintendo's original font. |
| New UI and native integration | Source in this workspace. | Original launcher, vector shapes, shared bridge/menu/audio/GL filters, input routing and startup warning. No Nintendo or ROCKNIXDS theme artwork/sounds copied. |
| ScreenScraper artwork and metadata | Downloaded on user request through [ScreenScraper API v2](https://www.screenscraper.fr/webapi2.php). | Cached per user and credited on the top screen. No downloaded artwork or account credentials are bundled in releases. |
| Shader studio reference scenes and UI icons | Original repository code in `tools/build_shader_previews.py` and `src/launcher/settings_visual.hpp`. | Three original scenes, rendered through the attributed supplied presets on host SwiftShader GLES2 and stored losslessly. No game screenshots or third-party character artwork included. Source/pixel hashes and renderer provenance accompany the previews. |
| DS banner icons/titles | Read from a user's local ROM files. | Displayed locally, with ZIP icon caching. No game icons or ROMs are included in releases. |

The DSperate v3.0.0 source is pinned at [commit `1b76c355109c9f7576363ccc023927b3137d3c6f`](https://github.com/beebono/DSperate/tree/1b76c355109c9f7576363ccc023927b3137d3c6f), including `src/frontend/sdl/main.cpp`, `input.cpp` and `configs/default.ini` for hotkeys and state filenames. DSCore (`dscore/`) is forked from this commit; DSperate itself is no longer built or packaged. Wi-Fi commands follow the [NetworkManager nmcli manual](https://networkmanager.dev/docs/api/latest/nmcli.html).

## Optional public artwork services

GameTDB DS covers (https://www.gametdb.com/DS/Downloads) and Libretro thumbnails
(https://github.com/libretro-thumbnails/libretro-thumbnails) are fetched only on
request into the player's writable cache. They require no RGDS app identity or
player login. Provider attribution is retained per cover and shown in the UI.
Cover scans remain the property of their respective rights holders; public
availability is not a grant to relicense them as RGDS assets. Downloaded test
covers are not included in the release package. Renamed-title matching downloads
Libretro's public No-Intro DS serial/name catalog on demand from
https://github.com/libretro/libretro-database/blob/master/metadat/no-intro/Nintendo%20-%20Nintendo%20DS.dat
into the player's optional cache; it is not bundled or relicensed by RGDS.

`assets/shaders/soft_scanlines.dsd`, `warm_paper.dsd`, `cool_crisp.dsd`,
`pocket_green.dsd`, `amber.dsd`, `soft_lcd_grid.dsd`, `ds_classic.dsd`,
`ds_lite.dsd`, `natural_glow.dsd`, `vivid_lcd.dsd`, `natural_smooth.dsd`,
`vivid_smooth.dsd`, `pixel_beads.dsd` and `glossy_tiles.dsd` are
original RGDS single-sample effects, separate from the supplied shader presets.

## RG DS Experimental fork

The `rgds-experimental` engine (DSCore), the only DS engine, is built from `dscore/`, a fork of
the same pinned GPL-3.0-or-later DSperate source (see [dscore/FORK.md](dscore/FORK.md)).
Original RGDS changes are GPL-3.0-or-later.
Packages include its LICENSE, NOTICE, the complete fork source and
build recipe. See [fork documentation](src/experimental/rgds/README.md).

Since the 2026-11-24 upstream merge the fork carries what upstream DSperate took from other projects, each kept
as its authors wrote it (`dscore/src/core/dsp/README.md`): melonDS's high-level DSi DSP programs (`dsp/DSP_HLE`,
`FIFO.h`, GPL-3.0, melonDS team), teakra, the DSi DSP core (`dsp/teakra`, MIT, Weiyi Wang, melonDS's copy with
three marked changes), FAAD2 2.11.2 cut to the AAC-LC decoder (`dsp/faad2`, GPL-2.0-or-later, Nero AG and its
contributors), and stb_image v2.30 for the DSi camera's still (`src/frontend/stb`, public domain or MIT). Slot 2's
GBA cartridge, Rumble Pak and Guitar Grip are adapted from melonDS's GBACart.cpp (GPL-3.0), its Flash handling in
turn from DeSmuME. The rest of the core is DSperate's own work, measured against melonDS but not copied from it.

The optional enhanced binary also includes the modified upstream Vulkan
rasterizer under GPL-3.0-or-later, its full source and build recipes in
`vulkan-source.tar.gz`. The process-local PanVK/kbase driver is built from
[FristOneRR-Admin/FristOneRR-Panvk-Source](https://github.com/FristOneRR-Admin/FristOneRR-Panvk-Source)
at `efd07bab401b263a9ac114560ecdb9a2934f5d43`; complete modified driver source
is in `panvk-source.tar.gz`, with Mesa's per-file license headers and notices.
The Ubuntu arm64 Vulkan loader (`libvulkan1` 1.3.275.0-1build1) is Apache-2.0/MIT;
its copyright notice, full license texts and the private zstd notice are in the
engine's `lib` directory. No system driver or loader is replaced.

On RG DS OS the source archives named here (`source.tar.gz`, `vulkan-source.tar.gz`, `panvk-source.tar.gz`,
and Samba's and RG DS Play's `source.tar.gz`) are not in the image, to keep it inside the root slot. Each
release publishes them as `RG-DS-OS-<version>-sources.tar` beside the image and the update, and the release
folder's `SOURCES.md` lists every archive with its SHA-256.

## Menu sound assets

`assets/sounds/*.wav` contains edited versions of four original source families generated with Suno v6-mini in the user’s account on 2026-10-12. Source URLs, the observed Free account plan and reproduction details are recorded in [docs/MENU_SOUNDS.md](docs/MENU_SOUNDS.md). No Nintendo audio recordings were used.

## RG DS OS hardware layer (BananaLinux, ROCKNIX)

`os/buildroot/` (RG DS OS, [docs/OS.md#build-and-push](docs/OS.md#build-and-push)) reuses BananaLinux's RG DS board layer from
[JorreFog/BananaLinux](https://github.com/JorreFog/BananaLinux) at `58380c28ae149db7d648da3565712d80bcdefef1`, under
its MIT licence (`os/buildroot/LICENSE.BananaLinux`). That covers `board/rgds/{dts,dts-patches,kernel,linux-patches,
uboot-patches,rkbin}` and the kernel configuration (`board/rgds/linux-rgds_defconfig` is a `savedefconfig` of
its ROCKNIX-derived config with our fragments folded in), the `mesa3d-panfrost` and `libudev-zero` package recipes, and
`patches/sdl2/0001-banana-panels.patch`. The kernel patches, device trees and the generic DSI panel and joypad drivers
come from ROCKNIX (GPL-2.0) at the commits in `os/buildroot/board/rgds/ROCKNIX`, and keep their own headers.
The RG DS's device tree is now Linux v7.2.7's own `rk3568-anbernic-rg-ds.dts` (GPL-2.0+ OR MIT), kept unchanged as
`board/rgds/dts/rk3568-anbernic-rg-ds-mainline.dtsi`, with RG DS OS's differences on top; the joypad node and the
panels' timings and init sequences in it still come from BananaLinux's tree and ROCKNIX.
`rk3568_bl31_v1.45.elf` and `rk3568_ddr_1056MHz_v1.23.bin` (rockchip-linux/rkbin at `f43a462e`) are Rockchip's, under the licence beside them in `board/rgds/rkbin/LICENSE`. The init scripts,
the RG DS Core package and the image layout files are RG DS OS's own.

## PortMaster's app icon

`runtime/portmaster_files/icon.png` is PortMaster-GUI's `trimui/icon.png` (github.com/PortsMaster/PortMaster-GUI),
unchanged; `assets/systems/ports.bmp` is the same picture cropped and scaled by `tools/prepare_ports_icon.py`.

```
MIT License

Copyright (c) 2023-2025 Jacob

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
