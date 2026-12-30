<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/brand/lockup-dark.svg">
    <img alt="RG DS Core" src="assets/brand/lockup-light.svg" width="380">
  </picture>
</p>

**Our own operating system for the Anbernic RG DS and RG DS Plus.** A lightweight Linux that boots straight into a DSi-style library, plays DS, GBA, Game Boy, PSP and more, and sleeps when you close the lid.

![Home on an RG DS, the Control Center on an RG DS Plus, and Mario Kart 64 on an RG DS with the course, racers and standings on the bottom screen](docs/images/screens.png)

> **Early release:** CORE OS 0.9.4.3. One card image for both handhelds. [What's new](https://github.com/kleinrein/rgds-core/releases/tag/v0.9.4.3)

[Install](#install) · [Features](#features) · [Systems](#systems) · [BIOS files](#bios-files) · [Guides](docs/README.md) · [Developing](#developing)

## Install

1. Download **RG DS Flasher**: [Windows](https://github.com/kleinrein/rgds-core/releases/latest/download/RG-DS-Flasher-Windows.exe) · [macOS](https://github.com/kleinrein/rgds-core/releases/latest/download/RG-DS-Flasher-macOS.zip) · [Linux](https://github.com/kleinrein/rgds-core/releases/latest/download/RG-DS-Flasher-Linux-x64)
2. Insert a spare microSD card (8 GB or more), pick it and press **Flash**. [More about the flasher](flasher/README.md)
3. Put the card in the handheld (first slot on the Plus) and power on. A short setup follows; every step can be skipped.
4. Open [Control Center → Beam → Phone or computer](docs/BEAM.md#phone-tablet-or-computer). Use the same Wi-Fi or choose **Create hotspot**, then follow the QR codes to send games. You can also copy games into `roms/nds`, `roms/gba` and so on with file sharing or USB.

**Custom box art (0.9.4+)** works on every system. For `roms/nds/Game.nds`, put your PNG at `roms/nds/Imgs/Game.png`. [More examples](docs/SCREENSCRAPER.md#custom-covers)

<details>
<summary>Flash by hand, or upgrade from v0.7.0</summary>

**By hand:** download `RG-DS-OS-<version>.img.gz` from [releases](https://github.com/kleinrein/rgds-core/releases), check it against its `.sha256` and write it with [balenaEtcher](https://etcher.balena.io) or Raspberry Pi Imager. Do not use Rufus: its cards stay black.

**From v0.7.0:** that was an add-on for the stock firmware and cannot update itself into the OS. Use a second card, run Settings → Library → Back up all saves, and copy your games over.

</details>

**Controls:** A plays, B goes back, Y filters, X opens options, L2/R2 jump by letter. In a game, Home opens the menu and R2 fast-forwards.

## Good to know

- No games, BIOS files or cover art are included, and no Nintendo or Anbernic files.
- Only DS is on at first. Turn on the rest in Settings → Library → Systems → All systems.
- Each engine keeps its own saves.

## Features

| Area | Highlights |
| --- | --- |
| **DS games** | 2x-5x 3D (heavy games can glitch or slow down), fast-forward, low input latency, microphone, Rumble Pak, DSiWare (experimental). [Engine](dscore/README.md) |
| **Two screens** | Maps, HUDs and teams on the bottom screen, touch keyboards and keypads, game manuals while you play. [Games](docs/GAMES.md) · [Manuals](docs/MANUALS.md) |
| **While you play** | One menu, checkpoints, rewind, auto-save and resume, [cheats](docs/CHEATS.md), [RetroAchievements](https://retroachievements.org/), 30+ shaders, bezels, [screenshots](docs/SCREENSHOTS.md). [Saves](docs/SAVES.md) |
| **Library** | Covers, list or cartridges, pinch to zoom out, search and filters, [artwork](docs/SCREENSCRAPER.md), [RomM games, covers and save sync](docs/NETWORK.md#romm), free homebrew shelves |
| **Players** | [Profiles](docs/PROFILES.md) with their own saves and look, kid profiles with a PIN, [CORE Passport](docs/PROFILES.md#core-passport), playtime and a year recap |
| **Together** | [Play DS games online](docs/NETWORK.md#online-play), collect [friendship stamps](docs/NETWORK.md#nearby), invite a friend to a DS rematch, [Beam](docs/BEAM.md) games across without a router, [chat](docs/PICTOCHAT.md) by drawing |
| **Apps** | Calculator, Clock, Notes, Paintbox and more, [your own apps](docs/APPS.md), [PortMaster ports](docs/PORTS.md), [music](docs/MUSIC.md), [video and books](docs/MEDIA.md), file manager, [Sound toy](docs/SOUND_TOY.md), [Snake](docs/SNAKE.md) |
| **System** | True sleep, power modes, Wi-Fi and Bluetooth audio (aptX, LDAC), USB drive, SSH, signed [updates](docs/OTA.md) with rollback |
| **Look** | Light and dark, 16 DS colours, high contrast, rounded or pixel style, 23 [languages](docs/I18N.md) |

![Super Mario Kart with its course map, Sonic the Hedgehog with the act drawn as you explore, and Mario Kart 64 with the whole course, all on the bottom screen](docs/images/games.png)

<details>
<summary>More screenshots</summary>

![An invite on an RG DS Plus from a handheld nearby to play Mario Kart DS](docs/images/play-together.png)

![The Home Apps tile, the Apps page and Playtime on an RG DS Plus](docs/images/plus.png)

![A search for Mario across every system, shown as cartridges, covers and a list](docs/images/library.png)

![The systems page on an RG DS and Home on an RG DS Plus](docs/images/systems.png)

![The music player's visualiser and the profile list](docs/images/music-profiles.png)

</details>

## Systems

[Folders, file types and tips per system](docs/SYSTEMS.md)

| | |
| --- | --- |
| **Nintendo** | DS, DSiWare, 3DS, N64, SNES, NES and Famicom Disk System, GBA, Game Boy and Color, Virtual Boy, Game & Watch |
| **Sega** | Dreamcast, Saturn (experimental), Mega Drive, 32X, Mega-CD, Pico, Master System, Game Gear, SG-1000 |
| **Sony** | PlayStation, PlayStation 2, PSP |
| **Atari** | 2600, 5200, 7800, Lynx |
| **Computers** | DOS, Amiga, Commodore 64, ZX Spectrum, Amstrad CPC, MSX |
| **More** | PC Engine and CD, WonderSwan and Color, Neo Geo Pocket and Color, ColecoVision, Intellivision, arcade, PICO-8, ScummVM, EasyRPG (RPG Maker 2000/2003), Flash (with Flashpoint packs), [Android](docs/SYSTEMS.md#android) (experimental) |

For [Pocket Native games](docs/3DS.md#where-builds-go), copy the kit’s whole `Pocket Native` folder into `roms/3ds/` and launch from the 3DS shelf.

Heavy 3DS, PS2, PSP, Dreamcast, Saturn and Android games may not run well.

## BIOS files

Most systems need none. For the rest, copy your own files into `rgds/bios` (shown as `bios` when file sharing is on), using these exact names, then restart the game.

<details>
<summary>BIOS files by system</summary>

| System (core)                              | BIOS                                 | File name(s)                                | Notes                                                                                           |
| ------------------------------------------ | ------------------------------------ | ------------------------------------------- | ----------------------------------------------------------------------------------------------- |
| PlayStation (PCSX ReARMed)                 | Recommended                          | `scph5501.bin` (US), `scph5500.bin` (JP), `scph5502.bin` (EU) | Without one a built-in replacement runs, but some games fail or glitch.                |
| PC Engine CD-ROM (Beetle PCE Fast)         | **Required for discs**               | `syscard3.pce`                              | Cards (`.pce`) need nothing.                                                                    |
| Mega-CD / Sega CD (PicoDrive)              | **Required for discs**               | `bios_CD_U.bin` (US), `bios_CD_E.bin` (EU), `bios_CD_J.bin` (JP) | Cartridge games need nothing.                                              |
| ColecoVision (Gearcoleco)                  | **Required**                         | `colecovision.rom`                          |                                                                                                 |
| Intellivision (FreeIntv)                   | **Required**                         | `exec.bin`, `grom.bin`                      |                                                                                                 |
| Saturn (YabaSanshiro)                      | **Required**                         | `saturn_bios.bin`, `sega_101.bin` or `mpr-17933.bin` | One of the three is enough.                                                            |
| Dreamcast (Flycast)                        | Recommended                          | `dc/dc_boot.bin`, `dc/dc_flash.bin`         | Goes in a `dc` subfolder. Without it Flycast's built-in BIOS boots most games.                  |
| Amiga (PUAE)                               | Recommended                          | A Kickstart ROM whose name starts with `kick` or `amiga-os-` (or contains `kickstart`) | Without one it starts on the free AROS. WHDLoad sets and many games need a real Kickstart. |
| EasyRPG                                    | Some games                           | `rtp/2000`, `rtp/2003` (folders)                                                       | RPG Maker's Run-Time Package. Games that ship their own files need nothing.                |
| MSX (blueMSX)                              | Disks and tapes: **required**        | The machine folders from RetroArch's blueMSX pack, copied into the folder | Cartridges run on the free C-BIOS the image supplies.                       |
| Atari 7800 (ProSystem)                     | Optional                             | `7800 BIOS (U).rom`                         | Shows the Atari logo first.                                                                     |
| Atari 5200 (a5200)                         | Optional                             | `5200.rom`                                  | Without it the free Altirra OS runs. A few games need the real one.                             |
| Atari Lynx (Handy)                         | Optional                             | `lynxboot.img`                              | Without it the core starts the cartridge itself.                                                |
| DSiWare (DSCore)                           | **Required**                         | `bios9.bin`, `bios7.bin`, `dsi_bios9.bin`, `dsi_bios7.bin` | All four: the DS pair and the DSi pair (melonDS's and DraStic's names work too, also in an `nds` subfolder). DS games need none. DSiWare goes in the DS folder as `.nds`, `.dsi`, `.srl` or a decrypted `.cia`; its saves are kept per player as `GAMECODE.pub`/`.prv`, and each player gets a DSi SD card folder. No camera yet. |

</details>

## Thanks

RG DS Core stands on a lot of other people's work. Thank you all.

**[DSperate](https://github.com/beebono/DSperate)** by beebono is the heart of it. DSCore, the DS engine here, is a fork of DSperate ([what we changed](dscore/FORK.md)), and every DS game you play on this handheld runs on its recompiler, renderer and timing. Thanks also to everyone who sends it fixes; several of theirs are in DSCore too.

<details>
<summary>Everyone else</summary>

DSperate itself builds on two emulators it learned from:

- **DraStic** by Exophase, whose JIT and NEON rendering techniques DSperate reimplements from scratch. Exophase approved sharing the debug build those techniques were studied from.
- **[melonDS](https://github.com/melonDS-emu/melonDS)**, the reference DSperate checks itself against, frame by frame and instruction by instruction. Its DSi DSP programs and its copy of [teakra](https://github.com/wwylele/teakra) (with [FAAD2](https://github.com/knik0/faad2) for AAC) are how DSiWare's DSP sound runs here.

**Other emulators**

- [mGBA](https://github.com/mgba-emu/mgba) for GBA, Game Boy and Game Boy Color in RG DS Play.
- [Tanuki3DS](https://github.com/burhanr13/Tanuki3DS) and [Pocket Native](https://github.com/whovian64/pocket-native) for the Nintendo 3DS.
- [Ruffle](https://github.com/ruffle-rs/ruffle) for Flash games, with packs from [Flashpoint Archive](https://flashpointarchive.org/).
- The [libretro](https://www.libretro.com/) project and the authors of every core we ship: FCEUmm, Snes9x, PicoDrive, Beetle PCE Fast, Mupen64Plus-Next, PCSX ReARMed, PPSSPP, Flycast, YabaSanshiro, Fuse, VICE, PUAE, DOSBox Pure, blueMSX, Caprice32, Stella 2014, ProSystem, a5200, Handy, Beetle VB, Beetle WonderSwan, Beetle NeoPop, Gearcoleco, FreeIntv, fake-08, gw-libretro, FinalBurn Neo, MAME 2003-Plus, ScummVM and EasyRPG Player.

**The system underneath**

- [BananaLinux](https://github.com/JorreFog/BananaLinux) by JorreFog, whose RG DS board layer CORE OS started from, and [ROCKNIX](https://github.com/ROCKNIX/distribution), whose kernel patches, panel and joypad drivers made the hardware work.
- [Buildroot](https://buildroot.org/), the Linux kernel, [Mesa](https://mesa3d.org/)'s Panfrost and PanVK (with the [FristOneRR PanVK](https://github.com/FristOneRR-Admin/FristOneRR-Panvk-Source) tree), [SDL](https://www.libsdl.org/), [Samba](https://www.samba.org/), [libslirp](https://gitlab.freedesktop.org/slirp/libslirp), miniz, FFmpeg, libopenmpt, mpv and bluez-alsa with libopenaptx and libldac.
- [PortMaster](https://portmaster.games/) and its port makers, for the hundreds of ports that run here.

**Online services and game knowledge**

- [RetroAchievements](https://retroachievements.org/) and its rcheevos library.
- [Wiimmfi](https://wiimmfi.de/) and WiiLink, which keep DS online play alive.
- [GameTDB](https://www.gametdb.com/), [ScreenScraper](https://www.screenscraper.fr/), [libretro-thumbnails](https://github.com/libretro-thumbnails/libretro-thumbnails) and the [libretro database](https://github.com/libretro/libretro-database) for covers and game information.
- [GBA DS](https://github.com/kyannon/gba-ds) by kyannon, whose shadow-map idea became our second-screen maps; the [pret](https://github.com/pret) and other disassembly projects and [Data Crystal](https://datacrystal.tcrf.net/) for the memory maps behind them.

**Looks and sound**

- jdgleaver's [DraStic DS shaders](https://github.com/jdgleaver/drastic_ds_shaders), Pokefan531's GBA colour model, SameBoy's Game Boy palettes and the [Nunito](https://github.com/google/fonts/tree/main/ofl/nunito) typeface.
- Nintendo's DSi Menu, which the look of the launcher pays homage to, and the Nokia phones Snake came from.

</details>

Licences and exact versions are in [THIRD_PARTY.md](THIRD_PARTY.md).

## Developing

```sh
make preview   # launcher on your computer
make test      # tests
make package   # the release inside the image (needs the engine payloads)
make image     # CORE OS card image (Buildroot in a Lima VM)
make push      # image into the handheld's other slot, over SSH
make release   # card image, signed update and feed in dist/release-os/ (uploads nothing)
```

[Development](docs/DEVELOPMENT.md) · [All docs](docs/README.md) · [Releases and updates](docs/OTA.md) · [DS engine](dscore/README.md)

AI tools helped write the code, documentation and artwork. Third-party components keep their own licenses; see [THIRD_PARTY.md](THIRD_PARTY.md).
