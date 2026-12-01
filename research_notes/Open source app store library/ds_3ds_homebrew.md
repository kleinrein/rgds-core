# Open-source DS and 3DS homebrew for the RG DS Core app store

Scope: DS (.nds) and 3DS (.3dsx) homebrew whose code AND assets we may redistribute, that uses two screens (and ideally touch), for DSCore (DS) / Tanuki3DS (3DS) or a native SDL2 rebuild. Checked 2026-11-30 through the GitHub API (licence field, LICENSE/COPYING files, last push), READMEs, and the GameBrew MediaWiki API. Loaders, CFW tools, save/ROM managers and anything that needs commercial game data are left out.

Method notes for the writer:
- GameBrew's "license" infobox field says "Mixed" for almost every old DS entry (Colors!, NitroTracker, DSOrganize, Lemmings DS, Tetattds, Protein[DS], OpenTyrian DS, Fireworlds...), so it says nothing about the real licence. Only a LICENSE/COPYING file in the source counts. — [GameBrew API pages, e.g. NitroTracker](https://www.gamebrew.org/wiki/NitroTracker), [Colors!](https://www.gamebrew.org/wiki/Colors!)
- GameBrew's "DS open source homebrew" category has 598 pages; it is the best pool of candidates, but "open source" there often means "source was posted", not "licensed". — [GameBrew category](https://www.gamebrew.org/wiki/Category:DS_open_source_homebrew)
- "lic=none" below means GitHub found no licence file. Without a licence the code is all rights reserved, and we cannot redistribute it without the author's permission.

## Which DS/3DS homebrew is genuinely open source with a licence that allows redistributing binary and assets?

### Takeaway
About 20 projects have a clear free licence in their own repo. The cleanest top tier, for code plus assets: NitrousTracker (GPL-3 with a per-component licence table, DS + 3DS + SDL builds, active Nov 2026), DSOrganize (GPL-3), WordleDS (GPL-3), uxnds (MIT, DS + 3DS), Really Bad Eggs (MIT), cleancart.nds (Apache-2.0, assets generated from code), Super Haxagon (GPL-3, credited free assets, ships an SDL2/PortMaster build), ctrmus (GPL-3), Craftus-Next (MIT), DS Doom / Chocolate Doom DS (GPL-2) paired with Freedoom data, ScummVM with its freeware games, Abbaye des Morts (GPL-3), C-Dogs (GPL-2) and EasyRPG Player (GPL-3). Several famous titles are NOT clearly redistributable: Colors!, the original NitroTracker repo, Tetattds, Warhawk DS, Minicraft DS, Fireworlds, ccleste, 3DS Paint and Protein[DS].

### Cited Findings

**Music**
- NitrousTracker (DS + 3DS; FastTracker II-style XM tracker, the maintained fork of 0xtob's NitroTracker). Licence table in the README: NitrousTracker GPL-3, libdsmi LGPL-2.1, libntxm GPL-3, tobkit Apache-2.0, ft2play BSD-3, BlocksDS parts zlib/MIT/BSD/MPL-2. The repo has `licenses/nds`, `licenses/n3ds` and `licenses/sdl` folders, so an SDL build exists. GitHub detects GPL-3.0; 194 stars; last push 2026-11-21; canonical source on Codeberg; docs at docs.asie.pl/nitroustracker. — [GitHub NitrousTracker/nitroustracker](https://github.com/NitrousTracker/nitroustracker)
- The original NitroTracker repo (0xtob/nitrotracker, 151 stars, last push 2020-07-11) has no licence file that GitHub detects. Its README credits chishm's FAT library and sgstair's Wi-Fi library, and tells users to DLDI-patch the .nds. Features: compose with the stylus on an on-screen keyboard, select/copy/paste with the stylus, record samples with the microphone, X/L flips the screens. — [GitHub 0xtob/nitrotracker](https://github.com/0xtob/nitrotracker); [GameBrew NitroTracker](https://www.gamebrew.org/wiki/NitroTracker)
- citratracker, a 3DS clone of NitroTracker (last push 2026-03-14), has no licence file. — [GitHub prayerie/citratracker](https://github.com/prayerie/citratracker)
- Protein[DS] ("Protein DScratch", gorgull, 2009): play up to 4 modules live, with touch control, MIDI out, motion control and live-recorded samples; needs DLDI. Source is listed on a Google Sites page; no licence was found. — [GameBrew ProteinDS](https://www.gamebrew.org/wiki/ProteinDS)
- ctrmus, a 3DS music player: GPL-3.0, 153 stars, last push 2025-10-22. — [GitHub deltabeard/ctrmus](https://github.com/deltabeard/ctrmus)
- BCSTM-Player (3DS): GPL-3.0, last push 2026-11-24. — [GitHub npid7/BCSTM-Player](https://github.com/npid7/BCSTM-Player)
- Other DS music homebrew in GameBrew's open-source category, licences not checked: Toy Piano, Finger Drum, StringTunerDS, KnobsAndSlidersDS, Korg Monotron DS, Op-1, DS Delay Line, Drummer, Noiz, PocketSPC, SSEQ Player. — [GameBrew category](https://www.gamebrew.org/wiki/Category:DS_open_source_homebrew)

**Organisers, text, readers, chat**
- DSOrganize (DragonMinded; Flare183 mirror): GPL-3.0 with a COPYING file, last push 2019-09-12. The README says the canonical repo moved to negativeflare.xyz. A second mirror (flashcarts/DSOrganize) is also GPL-3.0 (last push 2023-08-03). — [GitHub Flare183/dsorganize](https://github.com/Flare183/dsorganize); [GitHub flashcarts/DSOrganize](https://github.com/flashcarts/DSOrganize)
- DSOrganize features: a home screen with shortcuts, a viewer for files larger than the screen (thumbnail plus drag box), Wi-Fi configuration, and auto DLDI patching. Version 3.2, 2008. — [GameBrew DSOrganize](https://www.gamebrew.org/wiki/DSOrganize)
- Readers, text and chat projects in GameBrew's open-source DS category, licences not checked: DSlibris, IkuReader, Dolphin Reader, MyDsReader, Ands-pdf, NDSkybook, DSwiki, DSDictionary, DSZhongwen, Chinese Touch, Kanji Strike DS, BLARGH Text Editor, Notepad DS, CellWriterDS (handwriting), SylphIRC, CLIRC, DS Chat, Woctochat, Walkie-Talkie, Wifi Voice Chat Client, Bunjalloo (web browser), DSVNC, DSLinux. — [GameBrew category](https://www.gamebrew.org/wiki/Category:DS_open_source_homebrew)
- Calculator, maths and teaching projects in the same category, licences not checked: Eigenmath DS, MathomaticDS, DS-HPCALC, Function Calculator DS, System of Linear Equations Solver DS, Mendeleiev (periodic table), Geografika, Japanese Training, DSLearnJ, VocableDS, TsumegoDS (Go problems), Anki DS Sync. — [GameBrew category](https://www.gamebrew.org/wiki/Category:DS_open_source_homebrew)

**Drawing**
- Colors! (Jens Andersson, DS v1.1b, 2010): GameBrew lists the licence as "Mixed" and links only a binary download. Its features include pressure calibration and a Wi-Fi gallery. The later Colors! franchise is proprietary (iOS/3DS/Vita). No public source or licence for the DS build was found. The OLPC XO port says its activity bundle "includes all source code", but no licence terms are given. — [GameBrew Colors!](https://www.gamebrew.org/wiki/Colors!); [wiki.laptop.org Colors!](https://wiki.laptop.org/go/Colors!); [Siliconera interview](https://www.siliconera.com/the-future-of-colors-and-colors-3d-interview-with-the-creator/)
- 3DS Paint (AlbertoSONIC, 2015): no licence file on GitHub. — [GitHub AlbertoSONIC/3DS_Paint](https://github.com/AlbertoSONIC/3DS_Paint)
- Other DS paint projects in the open-source category, licences not checked: UAPaint, Pixelarter DS, Etch, A-Pix DS, Putzpie Etch A Sketch, Sprite Editor DS. — [GameBrew category](https://www.gamebrew.org/wiki/Category:DS_open_source_homebrew)
- uxnds (asiekierka): MIT, NDS and 3DS builds, 179 stars, last push 2026-11-05. It runs uxn/Varvara ROMs from /uxn, with the uxn display on the top screen and a keyboard on the touch screen. This is a route to Hundred Rabbits' Varvara tools (drawing, music, text) on both screens. — [GitHub asiekierka/uxnds](https://github.com/asiekierka/uxnds)

**Games: DS**
- WordleDS (Pk11): GPL-3.0, 76 stars, last push 2026-06-10. The daily word matches the NYT version; it writes a share file / QR code to `sd:/_nds/WordleDS/`, and supports mods (word lists, graphics, music). — [GitHub Epicpkmn11/WordleDS](https://github.com/Epicpkmn11/WordleDS)
- Really Bad Eggs (ant512), a remake of Super Foul Egg (a Puyo Puyo clone): MIT, last push 2015-02-08. — [GitHub ant512/ReallyBadEggs](https://github.com/ant512/ReallyBadEggs)
- cleancart.nds: Apache-2.0, last push 2026-11-23. It is a set of original BlocksDS games built from "our own code, assets generated from code", made as emulator test games that grade themselves (judge.py, expected.json; checked on a DS Lite against melonDS 1.1 and DeSmuME). The games are Corvane, Hushwell, Paneveil, Lightenette, Ledgerine, Tonewick, Buoyane, Elevane, Heddlemere and Pendulane. Its README says it was co-developed with Claude Code. — [GitHub devgyurak/cleancart.nds](https://github.com/devgyurak/cleancart.nds)
- DS Doom (PrBoom 2.4.2 port): GPL-2.0, last push 2023-02-05. It supports touch control and Wi-Fi netplay through prboom_server, and needs a WAD. — [GitHub TheChuckster/dsdoom](https://github.com/TheChuckster/dsdoom); [GameBrew DS Doom](https://www.gamebrew.org/wiki/DS_Doom)
- Chocolate Doom DS: GPL-2.0, last push 2026-11-12, 0 stars. It ports Chocolate Doom with an NDS-native layer (2,098 lines, 33 upstream lines changed, 576 KB ROM). — [GitHub gufranco/chocolate-doom-ds](https://github.com/gufranco/chocolate-doom-ds)
- Freedoom is the free data that makes either Doom port shippable. The GitHub API reports NOASSERTION (a custom BSD-style licence); last push 2026-11-23. — [GitHub freedoom/freedoom](https://github.com/freedoom/freedoom)
- Spelunky DS: code GPL; assets used under the "Spelunky User License v1.1b", taken from the Spelunky Community Update Project; last push 2019-06-29. Whether that asset licence lets us redistribute needs a legal read. — [GitHub dbeef/spelunky-ds](https://github.com/dbeef/spelunky-ds)
- ScummVM: GPL-3.0; a DS port exists (ScummVM DS is in the open-source category). — [GitHub scummvm/scummvm](https://github.com/scummvm/scummvm); [GameBrew category](https://www.gamebrew.org/wiki/Category:DS_open_source_homebrew)
- Tetattds (a Tetris Attack clone): no licence file on GitHub (last push 2015). It offers local Wi-Fi play for up to 8 players and internet play via dswifi; with more than 4 players, X shows the other players on the top screen. — [GitHub stenlarsson/tetattds](https://github.com/stenlarsson/tetattds); [GameBrew Tetattds](https://www.gamebrew.org/wiki/Tetattds)
- Warhawk DS: no licence; "(c) Copyright 2009 Proteus Developments and Headsoft". The authors ask that people link to their site rather than rehost the game. Written in ARM assembly; the music is stored via EFS/libfat. — [GitHub benbaker76/WarhawkDS](https://github.com/benbaker76/WarhawkDS)
- Minicraft DS Edition: no licence file (last push 2023-12-13). It has a level map, the active item and touch inventory on the bottom screen, and a 3D-engine top screen. It is based on Notch's Minicraft. — [GitHub ArthurCose/Minicraft-DS-Edition](https://github.com/ArthurCose/Minicraft-DS-Edition); [GameBrew](https://www.gamebrew.org/wiki/Minicraft_DS_Edition)
- Fireworlds (Dirbaio, a puzzle-platformer with help on the top screen): no licence file. — [GitHub Dirbaio/Fireworlds](https://github.com/Dirbaio/Fireworlds); [GameBrew Fireworlds](https://www.gamebrew.org/wiki/Fireworlds)
- Lemmings DS: an open-source port of Amiga Lemmings with stylus controls, using the NitroTracker player core (LGPL). It needs original Lemmings data, which is commercial, so it is out. — [GameBrew Lemmings DS](https://www.gamebrew.org/wiki/Lemmings_DS)
- OpenTyrian DS (2008) has a redesigned bottom screen in Arcade/Full Game modes; source is on vespenegas.com. — [GameBrew OpenTyrian DS](https://www.gamebrew.org/wiki/OpenTyrian_DS)
- More DS games in the open-source category worth a licence check: POWDER (roguelike), NetHack DS, AngbandDS, Sopwith, C-Dogs DS, Rockbot, Supaplex DS, Knytt Stories DS, Cave Story DS, Ikachan DS, OpenTTD DS, Lost Cities DS, Triple Triad DS, Reversi DS, DSChess, DSudoku/PA Sudoku, Spider Solitaire DS, JezzballDS, Tetravex DS, Znax, Robot Finds Kitten DS, Dds (StepMania), OniTaiko DS, Space Invaders DS, Bilou: School Rush, Anguna, Wolfenstein 3D, QuakeDS, MicroCityNDS, YahtzeeDS, Uxnds, FAKE-08 DS. — [GameBrew category](https://www.gamebrew.org/wiki/Category:DS_open_source_homebrew)

**Games and apps: 3DS**
- Super Haxagon: GPL-3.0, 170 stars, last push 2025-05-05. It runs on 3DS, Switch, Windows, Linux, PortMaster, Miyoo Mini and TI-Nspire. Sounds are original by TwistBit, and the font is "Bump IT UP" (CC BY-SA 3.0). — [GitHub RedTopper/Super-Haxagon](https://github.com/RedTopper/Super-Haxagon) (README, CREDITS.md)
- Craftus-Next (a Minecraft-like): MIT, last push 2026-11-29. Its predecessor craftus_reloaded has a custom "other" licence. — [GitHub tobid7/Craftus-Next](https://github.com/tobid7/Craftus-Next); [GitHub RSDuck/craftus_reloaded](https://github.com/RSDuck/craftus_reloaded)
- ccleste (Celeste Classic C port, 3DS + PC via SDL): no licence file, 256 stars. The game itself is Maddy Thorson / Noel Berry's PICO-8 Celeste Classic. — [GitHub lemon32767/ccleste](https://github.com/lemon32767/ccleste)
- osu-3ds: GPL-3.0, but needs beatmaps, which are user content. SC-3DS needs StarCraft data. Both are out. — [GitHub osu-3ds](https://github.com/whatdahopper-archive/osu-3ds); [GitHub SC-3DS](https://github.com/darkhunterbg/SC-3DS)
- Native-engine projects with 3DS ports listed on GameBrew:
  - l'Abbaye des Morts: GPL-3.0, last push 2026-10-07. — [GitHub nevat/abbayedesmorts-gpl](https://github.com/nevat/abbayedesmorts-gpl)
  - C-Dogs SDL: GPL-2.0, last push 2026-11-29. — [GitHub cxong/cdogs-sdl](https://github.com/cxong/cdogs-sdl)
  - EasyRPG Player: GPL-3.0, last push 2026-11-28. — [GitHub EasyRPG/Player](https://github.com/EasyRPG/Player)
  - ClassiCube: the GitHub API reports NOASSERTION. — [GitHub ClassiCube/ClassiCube](https://github.com/ClassiCube/ClassiCube)
  - Cro-Mag Rally and Bugdom: the GitHub API reports NOASSERTION. — [GitHub jorio/CroMagRally](https://github.com/jorio/CroMagRally); [GitHub jorio/Bugdom](https://github.com/jorio/Bugdom)
  - All of these are in GameBrew's 3DS open-source list (Abbaye Des Morts 3DS, C-Dogs3DS, EasyRPG Player 3DS, ClassiCube 3DS, Cro-Mag Rally 3DS, Bugdom 3DS). — [GameBrew 3DS category](https://www.gamebrew.org/wiki/Category:3DS_open_source_homebrew)
- More 3DS candidates in GameBrew's open-source list, licences not checked: Apotris 3DS, Bottomless Block Barrage 3DS, Biniax2 3DS, 3DS Piano, Citric Composer 3DS, 3DSoundboard, Doodle 3DS, Angband 3DS, Cataclysm DDA 3DS, Colossal Cave Adventure 3DS, Checkers 3DS, Blackjack 3DS, 3DStris, 2048 3DS, Cookie Clicker 3DS, Beat Rush 3DS, Bomb Golf 3DS, Ballcopter! 3DS, Notebook3DS / Notepad3DS / NoteRoom 3DS, 3DS Ebook Reader, 3DSlibris, CSTimer-3DS. — [GameBrew 3DS category](https://www.gamebrew.org/wiki/Category:3DS_open_source_homebrew)
- Excluded as loaders, managers or piracy-adjacent tools, though they are GPL-3: TWiLight Menu++, GodMode9i, Checkpoint, Universal-Updater. — [GitHub TWiLightMenu](https://github.com/DS-Homebrew/TWiLightMenu); [GitHub GodMode9i](https://github.com/DS-Homebrew/GodMode9i); [GitHub Checkpoint](https://github.com/BernardoGiordano/Checkpoint); [GitHub Universal-Updater](https://github.com/Universal-Team/Universal-Updater)

### Inferences
- Shortlist with a verified licence (aim 30 by adding the "check" rows once confirmed):

| # | Title | Sys | Code / assets licence | Last push | Both screens / touch | Needs | Best path |
|---|---|---|---|---|---|---|---|
| 1 | NitrousTracker | DS+3DS | GPL-3 + component table | 2026-11 | patterns on top, stylus keyboard and editing below, screen flip | FAT for songs; Wi-Fi/USB only for DSMI MIDI | .nds under DSCore now; SDL build exists (licenses/sdl) |
| 2 | DSOrganize | DS | GPL-3 | 2019 | PIM on both screens, stylus keyboard | FAT; Wi-Fi for browser/IRC/HBDB | .nds; disable or hide the network parts |
| 3 | WordleDS | DS | GPL-3 | 2026-06 | board top, keyboard bottom | SD share file | .nds |
| 4 | uxnds (+ Varvara ROMs) | DS+3DS | MIT (ROM licences to check) | 2026-11 | display top, keyboard bottom | /uxn on FAT | .nds, or native uxn SDL2 |
| 5 | Really Bad Eggs | DS | MIT | 2015 | two-screen puzzle | – | .nds |
| 6 | cleancart.nds games (10) | DS | Apache-2.0, generated assets | 2026-11 | DS-native | some need a save chip | .nds; also DSCore regression tests |
| 7 | DS Doom + Freedoom | DS | GPL-2 + BSD-style | 2023 | map/HUD/touch bottom | FAT WAD; Wi-Fi netplay optional | .nds |
| 8 | Chocolate Doom DS + Freedoom | DS | GPL-2 + BSD-style | 2026-11 | check | FAT WAD | .nds (young project) |
| 9 | ScummVM DS + freeware games (BASS, FOTAQ, Lure, Drascula) | DS | GPL-3; game data freeware (verify) | 2026 | game top, touch cursor bottom | FAT | native ScummVM likely better |
| 10 | Super Haxagon | 3DS | GPL-3; CC-BY-SA font, original SFX | 2025 | uses one screen | – | native SDL2 (PortMaster driver) |
| 11 | ctrmus | 3DS | GPL-3 | 2025 | info top, list bottom | SD | .3dsx, or our own music player |
| 12 | Craftus-Next | 3DS | MIT (textures to check) | 2026-11 | world top, inventory bottom | SD | .3dsx under Tanuki |
| 13 | Abbaye des Morts | 3DS | GPL-3 | 2026-10 | one screen | – | native SDL2 |
| 14 | C-Dogs SDL | 3DS/DS | GPL-2 | 2026-11 | one screen | – | native SDL2 |
| 15 | EasyRPG Player + free RPG Maker games | 3DS | GPL-3 | 2026-11 | one screen | game data | native SDL2 |

- On truly using both screens: the DS-native apps (trackers, DSOrganize, WordleDS, uxnds, Doom, Minicraft) use both screens by design. Most 3DS ports and native SDL games (Haxagon, Abbaye, C-Dogs, EasyRPG, ClassiCube, Cro-Mag) are single-screen games with a status or blank lower screen. Under the owner's rule, DS homebrew is the stronger pool, and 3DS titles would need a companion layout from us.
- NitrousTracker and DSOrganize are the two "most loved and properly licensed" DS apps. Colors!, the most loved DS painting app, cannot be shipped without written permission from Jens Andersson (Collecting Smiles).

### Gaps
- No public source or licence was found for Colors! DS, Protein[DS], DSMI (no GameBrew page; "DSMI Server" exists), AXE or the "KORG-like" synths (Korg Monotron DS is listed but its licence was not checked).
- Licences for ~40 GameBrew-listed candidates (POWDER, NetHack DS, Sopwith, SylphIRC, Bunjalloo, DSlibris, Eigenmath DS, Apotris, Bottomless Block Barrage, etc.) were not opened; their repo names could not be resolved within the call budget. Several guessed repo paths returned 404.
- Freedoom, ClassiCube, Cro-Mag Rally and Bugdom report NOASSERTION in the API. The actual licence text (Freedoom BSD-style; Pangea game assets possibly CC BY-NC-SA) was not read here. A non-commercial (NC) asset licence would still allow a free store, but needs confirming.
- Varvara ROM licences (Left, Noodle, Orca and others) were not checked here.
- Whether ScummVM's freeware games may be rehosted is assumed from general knowledge and not verified in this pass.
- No usable "most loved" ranking source: the GBAtemp "best NDS homebrew applications" thread is old and its game list is thin. — [GBAtemp thread](https://gbatemp.net/threads/the-best-nds-homebrew-applications.471251/)

## Which are the most loved and most dual-screen-native?

### Takeaway
By popularity signals (GitHub stars, coverage) and how much each depends on two screens: NitroTracker/NitrousTracker, Colors!, DSOrganize, WordleDS, uxnds, Minicraft DS, Tetattds, Spelunky DS and DS Doom on DS; Super Haxagon, ctrmus and ccleste on 3DS. The DS apps are built around stylus on the bottom plus a view on top. 3DS homebrew mostly treats the bottom screen as secondary.

### Cited Findings
- Stars as of 2026-11-30: ccleste 256, NitrousTracker 194, uxnds 179, Super Haxagon 170, ctrmus 153, NitroTracker (original) 151, Spelunky DS 95, WordleDS 76, craftus_reloaded 58, Minicraft DS 33, DS Doom 19, Fireworlds 17, 3DS Paint 12, DSOrganize mirror 6. — GitHub repos linked above
- NitroTracker uses the stylus for composing on an on-screen keyboard, selecting/copying/pasting and recording samples from the mic, with a screen flip on X/L. — [GameBrew NitroTracker](https://www.gamebrew.org/wiki/NitroTracker)
- Minicraft DS puts the level map, active item and touch inventory on the bottom screen and hardware 3D on the top. — [GitHub Minicraft-DS-Edition](https://github.com/ArthurCose/Minicraft-DS-Edition)
- uxnds shows the uxn display on top and a keyboard on the touch screen. — [GitHub uxnds](https://github.com/asiekierka/uxnds)
- Fireworlds shows level help on the top screen. — [GameBrew Fireworlds](https://www.gamebrew.org/wiki/Fireworlds)
- Tetattds shows the other players' stacks on the top screen. — [GameBrew Tetattds](https://www.gamebrew.org/wiki/Tetattds)
- Protein[DS] uses the touchscreen for MIDI CC and the keypad for notes. — [GameBrew ProteinDS](https://www.gamebrew.org/wiki/ProteinDS)
- Colors! has pressure calibration across the full screen and a Wi-Fi gallery. — [GameBrew Colors!](https://www.gamebrew.org/wiki/Colors!)
- The GBAtemp community thread recommends Lemmings DS, Fireworlds, DSCraft and Portal DS among games. — [GBAtemp thread](https://gbatemp.net/threads/the-best-nds-homebrew-applications.471251/)

### Inferences
- 3DS homebrew targets a 400x240 top and a 320x240 bottom screen. On the RG DS (640x480 each, 4:3) Tanuki will scale the 5:3 top screen with bars. DS homebrew (256x192, 4:3) maps cleanly to 640x480 (2.5x) on both panels. This favours DS homebrew for the owner's both-screens rule.
- Native SDL2 rebuilds are easy where an SDL driver already exists (NitrousTracker `licenses/sdl`, Super Haxagon SDL2/PortMaster, ccleste PC SDL, uxn SDL2, ScummVM, Chocolate Doom, C-Dogs, EasyRPG, Abbaye). libnds-only apps (DSOrganize, WordleDS, Really Bad Eggs, cleancart, Warhawk in ARM asm) are better run as .nds under DSCore; porting them means rewriting their 2D-engine/OAM/background code.

### Gaps
- No download counts are available for old homebrew; stars are only a rough stand-in for how loved a project is.

## Which need hardware/Wi-Fi features an emulator may not provide?

### Takeaway
Most DS homebrew needs DLDI/FAT access to the SD card (songs, WADs, saves, ROM folders). A minority needs dswifi (DSOrganize's browser/IRC/HBDB, Colors! gallery, Tetattds multiplayer, DS Doom netplay, DSFTP, Bunjalloo, IRC clients, DSMI MIDI-over-Wi-Fi). Microphone use (NitroTracker sampling) and pressure-sensitive touch (Colors!) also depend on what the emulator supports.

### Cited Findings
- DLDI/FAT is needed by NitroTracker, Protein[DS], DSOrganize, Lemmings DS, Fireworlds, OpenTyrian DS, Notepad DS and DS Doom. — [GameBrew pages linked above](https://www.gamebrew.org/wiki/NitroTracker)
- WordleDS writes to `sd:/_nds/WordleDS/`. — [GitHub WordleDS](https://github.com/Epicpkmn11/WordleDS)
- uxnds reads `/uxn`. — [GitHub uxnds](https://github.com/asiekierka/uxnds)
- Wi-Fi uses:
  - DSOrganize configures Wi-Fi in firmware plus its own profiles. — [GameBrew DSOrganize](https://www.gamebrew.org/wiki/DSOrganize)
  - Colors! has a Wi-Fi gallery. — [GameBrew Colors!](https://www.gamebrew.org/wiki/Colors!)
  - Tetattds uses local Wi-Fi via liblobby (up to 8 players) and internet play needing firmware Wi-Fi settings. — [GameBrew Tetattds](https://www.gamebrew.org/wiki/Tetattds)
  - DS Doom netplay uses prboom_server on port 5030. — [GameBrew DS Doom](https://www.gamebrew.org/wiki/DS_Doom)
  - DSFTP auto-connects and notes that many homebrew Wi-Fi apps fail on DHCP. — [GameBrew DSFTP](https://www.gamebrew.org/wiki/DSFTP)
- NitrousTracker bundles libdsmi plus dserial and tinyusb, and dswifi/lwIP/mbedTLS from BlocksDS. MIDI output uses DSMI, which needs Wi-Fi or serial/USB hardware. — [GitHub NitrousTracker](https://github.com/NitrousTracker/nitroustracker)
- Other hardware needs:
  - The microphone is needed for NitroTracker sample recording. — [GameBrew NitroTracker](https://www.gamebrew.org/wiki/NitroTracker)
  - Protein[DS] uses motion control (DS Motion Card) and audio in. — [GameBrew ProteinDS](https://www.gamebrew.org/wiki/ProteinDS)
  - Some cleancart games need a save chip or cartridge access ("env" items). — [GitHub cleancart.nds](https://github.com/devgyurak/cleancart.nds)
  - Warhawk DS uses EFS (a filesystem inside the ROM) or FAT. — [GitHub WarhawkDS](https://github.com/benbaker76/WarhawkDS)

### Inferences
- DSCore is melonDS-derived, and melonDS offers homebrew SD/DLDI emulation. Project memory says DSCore already does DS Wi-Fi via slirp for WFC, so basic dswifi homebrew may work, but local multi-console (liblobby) and DHCP quirks are untested. The store should mark Wi-Fi features "may not work" until tested on DSCore.
- Microphone: DSCore has mic support (project memory 2026-11-04), so NitroTracker sampling is plausible. Pressure-sensitive touch (Colors!) is not available on the RG DS panel, but Colors! is not shippable anyway.
- 3DS homebrew under Tanuki3DS needs SD (sdmc:) emulation. Network homebrew (ftpd, Discord clients) should be skipped.

### Gaps
- Not tested here: whether DSCore's DLDI/SD path, dswifi via slirp, or Tanuki's sdmc work with each title. That needs device runs.
- DSMI's current status and licence were not found.
