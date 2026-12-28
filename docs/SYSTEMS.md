# Systems

Which folder each system's games go in, which files work, and what is different about playing them. DS and 3DS aside, games run in RG DS Play with the same in-game menu and library as DS games.

[Folders](#folders-and-file-types) · [Screen options](#screen-options) · [Game Boy](#game-boy-and-game-boy-color) · [Computers](#computers) · [Atari](#atari) · [Arcade](#arcade) · [Dreamcast](#dreamcast) · [ScummVM](#scummvm) · [DOS](#dos) · [Flash](#flash) · [EasyRPG](#easyrpg) · [Nintendo Switch](#nintendo-switch) · [Android](#android) · [More](#other-systems)

Turn on **Settings → Library → Systems → All systems** to see systems other than the DS. BIOS files are listed in [the README](../README.md#bios-files). [Dual-screen games](GAMES.md) have their own list.

## Folders and file types

Folders are under `/data/roms` (the card's games partition). `.zip` and `.7z` archives work when kept in the system's folder; elsewhere a `.zip` is taken as a DS game.

A 3DS `.cia` has to be decrypted and in `3ds`: anywhere else a `.cia` is taken for DSiWare. [Updates and extra content](3DS.md#updates-extra-content-and-mods) for 3DS games are `.cia` files too and are not listed as games.

For [custom box art](SCREENSCRAPER.md#custom-covers) in 0.9.4 and later, put an `Imgs` folder in the same directory as the game. For example, `gba/Game.gba` uses `gba/Imgs/Game.png`.

| System | Folder | Files |
| --- | --- | --- |
| Nintendo DS, DSiWare | `nds` | `.nds` `.dsi` `.srl` `.cia` |
| Nintendo 3DS | `3ds` | `.3ds` `.cci` `.cxi` `.3dsx` `.cia` |
| Game Boy Advance | `gba` | `.gba` |
| Game Boy, Color | `gb`, `gbc` | `.gb` `.sgb`, `.gbc` |
| NES, Famicom Disk System | `nes` | `.nes` `.fds` `.unf` `.unif` |
| Super Nintendo | `snes` | `.sfc` `.smc` |
| Nintendo 64 | `n64` | `.z64` `.n64` `.v64` |
| Virtual Boy | `vb` | `.vb` `.vboy`, `.bin` |
| Game & Watch, LCD games | `gw` | `.mgw` |
| Mega Drive, 32X | `md`, `genesis` | `.md` `.gen` `.smd` `.32x`, `.bin` |
| Mega-CD | `segacd` | `.cue` `.chd` `.m3u` `.iso` |
| Sega Pico | `pico` | `.md` `.bin` `.gen` `.smd` |
| Master System, Game Gear, SG-1000 | `sms` | `.sms` `.gg` `.sg` `.sc` |
| Dreamcast | `dc` | `.gdi` `.cdi` `.chd` `.cue` `.m3u` |
| PlayStation | `psx` | `.cue` `.chd` `.pbp` `.m3u` |
| PlayStation 2 | `ps2` | `.iso` `.chd` `.cso` `.isz` `.cue` `.elf` |
| PSP | `psp` | `.iso` `.cso` `.pbp` `.chd` |
| PC Engine, PC Engine CD | `pce`, `pcecd` | `.pce`; `.cue` `.chd` `.m3u` `.ccd` `.toc` |
| Atari 2600 | `atari` | `.a26` `.bin` |
| Atari 7800, 5200, Lynx | `atari7800`, `atari5200`, `lynx` | `.a78` `.bin`; `.a52` `.bin`; `.lnx` |
| WonderSwan, Color | `wonderswan` | `.ws` `.wsc` `.pc2` |
| Neo Geo Pocket, Color | `ngp` | `.ngp` `.ngc` `.ngpc` `.npc` |
| ColecoVision | `coleco` | `.col` `.cv` `.rom` `.bin` |
| Intellivision | `intellivision` | `.int` `.rom` `.bin` |
| MSX, MSX2 | `msx` | `.mx1` `.mx2` `.cas` `.rom` `.dsk` `.m3u` |
| Amstrad CPC | `cpc` | `.cdt` `.cpr` `.dsk` `.sna` `.m3u` |
| ZX Spectrum | `zx` | `.tzx` `.tap` `.z80` `.sna` `.szx` `.dsk` `.trd` `.scl` |
| Commodore 64 | `c64` | `.d64` `.g64` `.d71` `.d81` `.t64` `.crt` `.prg` `.p00` `.x64` `.tap` `.m3u` |
| Amiga | `amiga` | `.adf` `.adz` `.dms` `.ipf` `.hdf` `.hdz` `.lha` `.uae` `.m3u` |
| DOS | `dos` | `.zip` `.dosz`, `.iso` `.cue` `.chd` `.img` `.ima` `.vhd` `.ins` `.m3u` |
| PICO-8 | `pico8` | `.p8` `.p8.png` |
| Arcade | `arcade` | `.zip` `.7z` |
| ScummVM | `scummvm` | a folder per game |
| EasyRPG (RPG Maker 2000/2003) | `easyrpg` | a folder per game, `.zip`, `.easyrpg` |
| Flash | `flash` | `.swf`, game packs (`.zip`) |
| Nintendo Switch homebrew (experimental) | `switch` | `.nro` |
| Android (experimental) | `android` | `.apk` `.apks` `.xapk` `.apkm` |

Cards laid out for stock firmware (`FC`, `SFC`, `PS`, `MDCD`, ...) are recognised too. Heavy 3DS, Switch, PS2, PSP, Dreamcast and Android games may not run well.

For [Pocket Native](3DS.md#where-builds-go), drop the kit’s `Pocket Native` folder into `roms/3ds/`. If the ROM is already there, copy just its numbered build folder beside it.

3DS homebrew with companion files can be installed together on [Tanuki3DS's virtual SD card](3DS.md#homebrew-with-sd-card-files).

## Screen options

The game menu's **Graphics** page sets these; Settings → Library → System defaults sets them for a whole system.

| Option | Choices |
| --- | --- |
| Game screen | Sharp fill, Whole pixels, Smooth fill, 4:3 (SNES) |
| Second screen | Companion, Info screen, Off, Swap screens, plus a keyboard, keypad or other page where the system has one |
| Bezel | Off, or the system's own machines and TVs, or your own pictures |
| Shader | Off, Sharp bilinear, and the system's own screen looks |

- Picture bezels: put a PNG (640x480 or any size) in `userdata/frames/<system>/`. The game fills its see-through area, so most Miyoo Mini and RG35XX overlays fit.
- Bezels include the Game Boy and Pocket in many colours, Game Boy Color and Advance shells, home consoles on the side rails, and handhelds such as Game Gear and PSP.
- Game Boy Advance games default to **GBA screen**. **GBA true colour** shows the colours the artists drew for; games look faded without it on a modern panel.

**Rewind** works on most systems; see [REWIND.md](REWIND.md).

## Game Boy and Game Boy Color

**Screen colours** (Graphics, last row) picks the handheld a game is shown on.

| Game type | Choices |
| --- | --- |
| Game Boy | Game Boy (default, green), Pocket, Light, Game Boy Color, Black and white |
| Game Boy Color | Game Boy Color (default), darker, Full colour (raw) |

Super Game Boy cartridges play as plain Game Boy games. Checkpoints include the cartridge RAM, and loading an older one never rolls back your in-game save by itself.

## Computers

ZX Spectrum, Commodore 64, MSX, Amstrad CPC and Amiga (and DOS) show the computer's keyboard on the second screen, beside any game view. Shift keys stay down until the next key.

### ZX Spectrum

- Runs as a 48K, or as a 128K when the tape needs it. The pad is a Kempston joystick: Start is Enter, L2 is Space.
- Type menu numbers on the keyboard; Select opens the emulator's keyboard overlay.
- Tapes load at the machine's own speed, fast-forwarded and silent. A failed load left at BASIC is not kept as the resume point.

### Commodore 64

- Disk, tape, cartridge and program files; the pad is joystick port 2.
- List a multi-disk game's disks in an `.m3u`. The keyboard's **Disk** button puts in the next one.

### Amiga

- Left stick and D-pad are the joystick; the right stick is the mouse, with buttons on L2 and R2.
- Games start on the free AROS unless you add a Kickstart. Floppy images and WHDLoad sets often need the real one.

### MSX and Amstrad CPC

- MSX cartridges run on free C-BIOS machines; disks and tapes need your own MSX machine files.
- CPC needs no BIOS. It types the disk's or tape's `RUN` command for you.

## Consoles with keypads and switches

These pages sit on the second screen.

| System | Page |
| --- | --- |
| ColecoVision, Intellivision, Atari 5200 | the controller's keypad |
| Sega Pico | storybook and drawing pad; A is the red button, L/R turn pages |
| Atari 2600, 7800 | the console's switches |

For Pico page scans, put `Game_0.png` to `Game_6.png` and `Game_pad.png` beside a game called `Game`.

## Atari

| System | Controls | Notes |
| --- | --- | --- |
| 7800 | B/Y button 1, A/X button 2, Start Pause, Select Select | Reset and difficulty switches are only on **Console switches** |
| 5200 | left stick (analog) or D-pad, A/B Fire 1/2, Start, Select Pause | keypad on the second screen |
| Lynx | A, B, L/R Option 1/2, Start Pause | upright games are turned automatically |

The optional BIOS files are in the [README](../README.md#bios-files).

## Virtual Boy

- **Second screen → 3D: one eye each** shows the right eye on the bottom screen; the change is immediate.
- The D-pad and left stick are the left D-pad; the right stick is the right D-pad.

## WonderSwan and Neo Geo Pocket

- Upright WonderSwan games turn by themselves: the D-pad is then the Y pad, the face buttons the X pad, A and B on L and R. Sideways, L, R2, L2 and R are the Y pad. Games that change orientation mid-game can't turn.
- Neo Geo Pocket: B is the Pocket's A, A is its B, Start is Option. The cartridge flash save is written shortly after each save, so a crash keeps it.

## Game & Watch

Bring your own MADrigal `.mgw` simulators. Each machine is laid out over both screens.

- Start and Select (and L, R) are Game A and Game B, L2 is Time, R2 is ACL.
- There are no checkpoints or rewind; the simulators keep their own scores.
- Use **Find artwork** or add a [custom PNG cover](SCREENSCRAPER.md#custom-covers).

## Arcade

Sets must match FinalBurn Neo's names and CRCs; a split-set clone needs its parent's zip beside it. BIOS sets (`neogeo.zip`, `pgm.zip`) go in the same folder.

- Select inserts a coin, Start starts. Hold Start for the service menu.
- Vertical games stand over both screens as one tall picture. With the second screen off or the info screen up, the whole game is on top.
- High scores need FBNeo's `hiscore.dat` in `bios/fbneo`.

### Two-monitor cabinets

Punch-Out!!, Super Punch-Out!!, Arm Wrestling and the Vs. dual games put one monitor on each screen ([list](GAMES.md#two-monitor-cabinets)). They use MAME 2003-Plus and MAME 0.78 set names.

B, A and Y are the cabinet's buttons 1 to 3. On Vs. boards you play the upper monitor's first player.

## Dreamcast

- Add `dc/dc_boot.bin` and `dc/dc_flash.bin` to the BIOS folder for reliability ([BIOS](../README.md#bios-files)). `.chd` is the preferred format.
- The handheld's bottom button is the Dreamcast's A. The sticks stay sticks.
- **Second screen → VMU screen** shows the VMU once a game draws on it. Each game has its own VMU file.
- Heavy 3D games (Shenmue, Le Mans 24 Hours) may drop frames. Rewind is not available.

## ScummVM

A game is a folder in `scummvm`, named after the game.

| Button | Action |
| --- | --- |
| A / B | left / right click |
| D-pad, stick | move the cursor |
| X / Y / L | game menu (F5) / skip scene / skip line |
| R / Select / Start | pause / keyboard / ScummVM menu |

- A finger on the game moves the cursor and holds the left button. The bottom screen is a touch pad with Esc, `.`, F5, Space and a PC keyboard.
- Monkey Island and other verb games show verbs and inventory large below.
- There are no checkpoints. The game autosaves when you leave and resumes next time, except where it refuses to save (cutscenes, some demos).

## DOS

A game is a zip of its folder in `dos`. If it has several programs, a start menu asks once.

- The bottom screen starts as a PC keyboard (two pages), then **Mouse**: a touch pad. Slide to move, tap to click, tap then slide to drag.
- Buttons follow DOSBox Pure's mapping for the game; the sticks stay sticks.
- Game saves are kept in `<game>.pure.zip`. Checkpoints work.

## Flash

A movie is a `.swf` anywhere. A game pack is a `.zip` of its web files in `flash` (Flashpoint layout or any zipped game folder).

### Flashpoint

Import from a [Flashpoint Archive](https://flashpointarchive.org) install on a computer:

```bash
python3 runtime/flashpoint.py import <Flashpoint folder> <card>/roms/flash
```

Options: `--search`, `--limit`, `--extreme`. A Flashpoint folder copied into `roms/flash` is imported at the next start. Only Flash games are taken, and nothing is downloaded.

### Controls

- The game starts on the top screen, played by touch. The bottom screen is a touch pad with Left and Right click, arrows, Space and a keyboard.
- Press and hold the pad still to keep the button down while you aim; a second finger also holds it.

| Button | Default | Button | Default |
| --- | --- | --- | --- |
| D-pad | arrows | L / R | mouse button |
| A / B | Space / Z | L2 / R2 | Shift / right click |
| X / Y | X / C | Start / Select | Enter / P |

The left stick moves the pointer, or presses arrow keys in racing, platform and similar games. Racing games also use A to drive and B to brake.

To change a game's controls, edit `<game>.flashpoint` beside it, one `key=value` a line.

| Key | Values |
| --- | --- |
| `launch`, `flashvars` | start address and FlashVars |
| `stick` | `auto`, pointer, `arrows`, `wasd` |
| `touch` | `direct` (default), `hover` (move, tap to click) |
| `btn_a`, `dpad_up`, ... | a letter, digit, arrow, `Space`, `Enter`, `Shift`, `Ctrl`, `Alt`, `Esc`, `Tab`, `Backspace`, `mouse`, `right click`, `none` |
| `quality` | `low`, `medium`, `high` (default), `best` |

### Saving

- Flash games keep their own saves; there are no checkpoints or rewind. Some games have no save feature.
- **Return home** pauses the game, and reopening it continues where you left it. Starting another game or powering off ends it.
- Sword and Sandals II saves even though its online server is gone.
- Heavy games can run below full speed.

## EasyRPG

RPG Maker 2000 and 2003 games. A game is a folder holding `RPG_RT.ldb`, or a `.zip` or `.easyrpg` file.

- Many games need RPG Maker's Run-Time Package: copy it to `bios/rtp/2000` and `bios/rtp/2003`.
- The game is at exactly 2x on top; the bottom screen is a touch pad for the few games that use a mouse.
- D-pad and left stick move, A decides, B and X cancel, Y is Shift, Start opens the game's menu.
- Save from the game's own menu. There are no checkpoints, rewind or RetroAchievements, and leaving the game loses unsaved progress.

Not yet checked on a handheld.

## Nintendo Switch

Switch homebrew is experimental. It runs on our own build of [Eden](https://git.eden-emu.dev/eden-emu/eden), which is not an official Eden release, so please report faults here and not to that project.

- Put `.nro` programs in `roms/switch`. No keys or firmware are needed.
- If a download has a `switch` folder in it, keep it, inside a folder of its own: `roms/switch/SuperTuxKart/switch/...`. The folder above `switch` is what the program sees as its SD card.
- Set the picture size for each game under **Game options**. Smaller is faster.
- The RG DS Plus has 1 GB of memory. A program that needs more closes by itself there.
- Save in the program itself. There are no checkpoints, rewind or cheats.
- Games from a Switch are not supported. No keys, firmware or games are included.

## Android

Android games are experimental, and work on both the RG DS and the RG DS Plus.

- Put `.apk` files in `roms/android` and open **Android** in the library.
- The first time, the handheld offers to download Android itself: 730 MB over Wi-Fi, with 4.2 GB free on the card.
- It is Android 12. An app that needs a newer version, or that is not signed, cannot be installed.
- Google Play is not included, so games that need its services will not work. Heavy games may not run well.
- Games made for an upright phone are shown upright in the middle of the upper screen.
- Save in the game itself. There are no checkpoints, rewind or cheats.

## Other systems

NES, SNES, N64, Mega Drive, Master System, PlayStation, PSP, PC Engine and PICO-8 play with the standard pad and the [screen options](#screen-options). Light gun games (Zapper) and Mario Paint move to the touch screen.

PlayStation 2 uses [ARMSX2](PLAY_CORES.md#armsx2-in-the-menu) at native resolution for `.iso`, `.cso`, `.chd` and `.elf`, and [Play!](PLAY_CORES.md#playstation-2) for the other formats. The two keep separate memory cards. Enable it in Settings → Library → Systems → All systems. Keep discs unpacked in `roms/ps2` and any tracks beside their cue sheet. No BIOS is needed. Save using the game's own memory card menu. Compatibility and speed vary. The US v4.00 disc of Grand Theft Auto: Vice City as an `.iso` has Graphics → Detail distance: how far away detailed models are drawn at most, 40% by default. The game draws them less far while a scene is too heavy for 30 pictures a second.

PS2, PSP and Dreamcast have no rewind. PortMaster ports and apps are covered in [PORTS.md](PORTS.md) and [APPS.md](APPS.md).
