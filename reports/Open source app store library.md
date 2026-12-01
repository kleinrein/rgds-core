# Trackers, canvases and maps fill the hinge

The best starting library for the RG DS Core store is built around projects whose own design already separates "the thing you look at" from "the thing you touch". In practice that means four kinds of app. **Music trackers** come first: NitrousTracker, LittleGPTracker, pt2-clone and Schism Tracker. Next are **pixel and kids' drawing tools** (GrafX2, LibreSprite, Tux Paint), then **map-plus-panel strategy games and inventory-heavy roguelikes** (Brogue CE, Battle for Wesnoth, OpenTTD, Freeciv), and last **learning tools rebuilt on open engines**: handwriting and kanji with Zinnia, flashcards with FSRS, sheet music with Verovio and typing with Tux Typing. A small set of properly licensed DS homebrew can ship as `.nds` files under DSCore on day one: NitrousTracker, WordleDS, uxnds and DSOrganize. That pool is much smaller than it looks, because most famous DS homebrew has no usable licence. Colors!, the original NitroTracker, Tetattds, Minicraft DS and Protein[DS] cannot be hosted. Almost no one else builds native two-screen apps that are not games: the community makes frontends and per-game map companions. That leaves the lane open, but it also means nearly every pick needs our own two-screen layout rather than a straight port. Licences are verified for about half the shortlist. The rest, including LittleGPTracker, GrafX2, OpenTTD's data sets, KanjiVG and Anki's core, need a LICENSE read before any build is hosted.

## Nobody ships native two-screen apps yet, so the store has the lane to itself

On every current dual-screen handheld, the second panel goes to emulators, launchers and bolt-on companions, not to apps designed for two screens. Android devices such as the AYN Thor, Pocket DS and Retroid Dual treat the second panel as an external display. Their two-screen software is mostly launchers, a DS keyboard, offline guides and emulator forks that move a pad or minimap to the second screen ([Retro Game Corps](https://retrogamecorps.com/2025/10/27/dual-screen-android-handheld-guide/)). Anbernic's own Linux for the RG DS offers per-panel brightness, screen swap and artwork on the second screen for single-screen systems, and nothing more ([Steam Deck HQ](https://steamdeckhq.com/news/anbernic-releases-linux-for-the-rg-ds/)). The 2026 wave of companions shows real demand. EmuLnk adds live maps and HUDs for emulators ([retrohandhelds.gg](https://retrohandhelds.gg/emulnk-makes-dual-screen-handhelds-finally-make-sense/)). Stardual Valley gives Stardew Valley a touch backpack and drag-and-drop equipment on the second screen ([games.gg](https://games.gg/news/stardew-valley-gets-dual-display-support-for-ayn-thor/)). The BananaOS forks move maps, inventory and verb screens to the bottom panel in Metroid, Zelda and ScummVM ([sm64ex-bananaos](https://github.com/GASQBDUV/sm64ex-bananaos), [scummvm-bananaos](https://github.com/GASQBDUV/scummvm-bananaos)). All of these are retrofits onto existing games.

The only native two-screen app that is not a game turned up in ROCKNIXDS. It is a Pokémon Bank with details on top and boxes below, licensed MIT with a GPL-3 bank module ([ROCKNIXDS](https://github.com/JorreFog/ROCKNIXDS)). The pattern users reach for is consistent: **output on one screen, the controls or the collection on the other**. Microsoft's Surface Duo samples spell out the same patterns: companion pane, list-detail, dual view and extended canvas ([surface-duo-compose-samples](https://github.com/microsoft/surface-duo-compose-samples/blob/main/README.md)). The recurring complaints are apps landing on the wrong screen and bottom-screen touch that feels unfinished ([Retro Game Corps](https://retrogamecorps.com/2025/10/27/dual-screen-android-handheld-guide/)). Both are arguments for letting our app kit own screen assignment, so no store app ever has to decide it.

The owner's both-screens rule cuts deep into the candidate pool. Most native SDL games with 3DS ports are single-screen titles that leave the lower panel blank or showing a status line, so they fail the rule unless we design a companion layout for them. Examples are Super Haxagon, Abbaye des Morts, C-Dogs and EasyRPG. JVM titles such as Mindustry, Unciv and Shattered Pixel Dungeon run under PortMaster, but a true second window means LWJGL or libGDX work. They belong in a later wave.

## Music tools are the strongest first wave

Trackers fit the rule better than anything else. They are already SDL, already sized for small screens and d-pads, and DS users already expect the split: **pattern on top, stylus instrument below**. NitroTracker set that expectation, with an on-screen keyboard, stylus copy and paste, microphone sampling and a screen flip on X/L ([GameBrew](https://www.gamebrew.org/wiki/NitroTracker)).

**NitrousTracker is the anchor app.** It is the maintained fork of NitroTracker and is **GPL-3 with a per-component licence table**: libntxm GPL-3, libdsmi LGPL-2.1, tobkit Apache-2.0 and ft2play BSD-3. Its last commit was in November 2026, and its CI builds NDS, 3DS, Windows and Linux with an SDL frontend ([GitHub](https://github.com/NitrousTracker/nitroustracker), [Codeberg](https://codeberg.org/NitrousTracker/nitroustracker)). We can ship the `.nds` under DSCore immediately. DSCore already captures the microphone, so sampling is plausible, though that is untested. The native SDL build is the better long-term target: full 640x480 or 1024x768 panels, real audio and real file access. The original 0xtob repo has **no licence file**, so only the fork can be shipped ([GitHub 0xtob/nitrotracker](https://github.com/0xtob/nitrotracker)).

The rest of the field supplies alternatives with different personalities. **LittleGPTracker** is already a PortMaster port on aarch64 ([PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json)), and its active fork was last pushed in October 2026 ([djdiskmachine](https://github.com/djdiskmachine/LittleGPTracker)). Its licence is only *reported* as GPL-3 by GameBrew; GitHub cannot classify it ([GameBrew](https://gamebrew.org/wiki/LittleGPTracker_Vita)). **pt2-clone** is **BSD-3**, the most permissive of the group ([GitHub](https://github.com/8bitbubsy/pt2-clone)). **Schism Tracker** is **GPL-2** with a native 640x400 text UI ([GitHub](https://github.com/schismtracker/schismtracker)). **Furnace** is the chiptune community favourite, built on SDL2 and Dear ImGui, but its licence is unverified on GitHub ([GitHub](https://github.com/tildearrow/furnace)). **MilkyTracker** already has a 640x480 layout, but its licence is also unverified ([GitHub](https://github.com/milkytracker/MilkyTracker)).

Synth engines should be reused, not ported, because their GUIs are JUCE, FLTK or Qt. **FluidSynth (LGPL-2.1)** ([GitHub](https://github.com/FluidSynth/fluidsynth)) and **sfizz (BSD-2)** ([GitHub](https://github.com/sfztools/sfizz)) are the sound sources for a groovebox. The **Orca-c** livecoding grid is **MIT** ([GitHub](https://github.com/hundredrabbits/Orca-c)). **Hydrogen (GPL-2)** supplies a drumkit format and engine ([GitHub](https://github.com/hydrogen-music/hydrogen)), and **Dexed (GPL-3)** a DX7 engine ([GitHub](https://github.com/asb2m10/dexed)).

A control-surface app also belongs in this wave. Its lineage runs from DSMI, which turned the DS into a wireless MIDI controller ([Make](https://makezine.com/article/technology/dsmidiwifi-nintendo-ds-wireles)), to Open Stage Control, a GPL-3 Electron OSC/MIDI surface ([ecosyste.ms](https://awesome.ecosyste.ms/projects/github.com%2Fjean-emmanuel%2Fopen-stage-control)). The app should be our own SDL code. It can read Open Stage Control's layout idea but should not take its Electron runtime.

| Project | Licence | Run as | Effort | Top / bottom / hinge |
|---|---|---|---|---|
| NitrousTracker | GPL-3, verified | `.nds` under DSCore now; native SDL build later | S (.nds), M (native) | Pattern and order list / stylus keyboard, sample editor, mic record / a key press lands as a note in the pattern above |
| LittleGPTracker | GPL-3 reported, **unverified** | PortMaster port with a second window | S-M | Song, chain and phrase screens / drum and piano pads plus instrument sliders / tap a pad below and the note lands in the phrase; drag a sample up into an instrument slot |
| pt2-clone | BSD-3, verified | Native SDL2 | S-M | Pattern and scopes / sampler: draw, crop or mic-record a sample / record below, drop it into a pattern slot above |
| Schism Tracker | GPL-2, verified | Native SDL | S-M | Pattern and order list / sample list, touch keyboard, envelope editor |
| Furnace | GPL-2+, **unverified** | Native SDL2 + ImGui, second context | M | Pattern and per-chip scopes / FM envelopes and wavetables drawn with a finger |
| Groovebox (own app on FluidSynth, sfizz, Hydrogen kits, Orca-style grid) | LGPL-2.1 / BSD-2 / GPL-2 / MIT, verified | Native, our kit | M-L | Running grid and song / 4x4 velocity pads and operator palette / pads light up steps travelling up the grid |
| MIDI/OSC control surface (own app) | Our code | Native, our kit | M | Meters, scene name, mapping / faders, XY pad, keys |

## Drawing and learning split cleanly into "view above, canvas below"

Drawing apps map onto the hinge almost literally. **GrafX2** already has a magnifier split, which becomes the whole picture at 1:1 on top and a zoomed pixel canvas, palette and tools below. It is a PortMaster port already ([PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json)), but its GPL-2 licence was not re-read on GitLab. **LibreSprite** is **GPL-2 and active**, the free fork of Aseprite ([GitHub](https://github.com/LibreSprite/LibreSprite)). Its design is an animator: the loop and onion-skin preview play on top while you draw frames below. That sits close to the planned flipbook, so treat it as a pixel-animation tool rather than a sketch flipbook. Whether its SDL2 backend runs on KMS without X11 is unknown. **Tux Paint** is **GPL-2-or-later** ([FSF directory](https://directory.fsf.org/wiki/Tux_Paint)) and is built on SDL2 libraries ([Debian INSTALL](https://sources.debian.org/data/main/t/tuxpaint/1%3A0.9.28-sdl2-1/docs/en/html/INSTALL.html)). A reviewer called its Android build "useless" on a small phone screen ([LinuxReviews](https://linuxreviews.org/Tux_Paint)). Moving the stamp and tool chrome to the top panel leaves the whole touch panel for the canvas, which fixes exactly that complaint and makes Tux Paint a strong Kid-profile app. Pixelorama is MIT but runs on Godot 4 ([GitHub](https://github.com/Orama-Interactive/Pixelorama)), and Godot's multi-window support needs X11 or XWayland ([Godot docs](https://docs.godotengine.org/en/stable/tutorials/ui/creating_applications.html)). That makes it a reference, not a port.

The learning apps are mostly "engine plus our UI", and they make some of the most distinctive two-screen uses.

**Handwriting and kanji trainer.** The **Zinnia** stroke recogniser is **BSD-3** ([FreshPorts](https://www.freshports.org/japanese/zinnia/), [SourceForge](https://www.sourceforge.net/projects/zinnia)). Its models are the catch. Tomoe-derived Japanese models are LGPL-2.1 according to SUSE and Debian, but Arch packages them as GPL-2 ([SUSE](https://packagehub.suse.com/packages/zinnia-tomoe), [AUR](https://aur.archlinux.org/pkgbase/tegaki-models-zinnia-japanese)). Models derived from KanjiVG take KanjiVG's Creative Commons licence ([Kanji Recognizer](https://sites.google.com/site/kanjirecognizer/acknowledgments)). In the trainer, the top screen animates stroke order and the bottom pad scores each stroke. The same engine can give the planned notes app handwriting input.

**Flashcards.** The **FSRS** scheduler is **BSD-3** ([fsrs-rs](https://github.com/open-spaced-repetition/fsrs-rs)). Anki's Rust core, which would let the app import `.apkg` decks, has an unverified licence (AGPL-3 assumed) ([Anki](https://github.com/ankitects/anki)). The card shows on top, and the bottom takes a handwritten or typed answer with large grading buttons.

**Sheet music.** **Verovio** is **LGPL-3** ([GitHub](https://github.com/rism-digital/verovio)). The current system shows on top and the next system, the transport and tap-to-turn sit below. This is a classic tablet task that a clamshell does better.

**Typing.** **Tux Typing** is **GPL-2** ([GitHub](https://github.com/tux4kids/tuxtype)). Words fall on top and a real keyboard layout sits on the touch panel. **TuxMath** works the same way with a number pad, but its licence is unverified ([GitHub](https://github.com/tux4kids/tuxmath)).

**Planetarium.** Stellarium is **GPL-2** ([GitHub](https://github.com/Stellarium/stellarium)) and Celestia is **GPL-2** ([GitHub](https://github.com/CelestiaProject/Celestia)). The sky shows on top, with a time dial and object search below. This is an L-effort app. It needs Qt eglfs, whose KMS backend can stack two outputs vertically like a DS ([Qt blog](https://www.qt.io/blog/2016/09/19/qt-graphics-with-multiple-displays-on-embedded-linux)), or a rewrite of the Celestia core on our GL. Star catalogue licences are unresearched.

## Strategy games, roguelikes and two-screen runtimes are proven and mostly free

Among games with fully free code and data, map-plus-panel strategy and inventory-heavy roguelikes gain the most from a second screen, and most already run as aarch64 PortMaster ports ([PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json)). The run path is the same for all of them: take the PortMaster build and patch its SDL2 layer to open a second window on the bottom panel through our kit. Moving existing UI panels across the hinge is days to weeks of work, not a rewrite.

**Brogue CE** is the cleanest case. It is **AGPL-3**, active, and in PortMaster, and its sidebar and message log are already separate regions ([GitHub](https://github.com/tmewett/BrogueCE)). The dungeon stays on top. The inventory, log and character sheet go to the touch panel, and you drag an item from the bag onto a monster above. **Battle for Wesnoth (GPL-2)** ([GitHub](https://github.com/wesnoth/wesnoth)) puts the battlefield on top. The unit card, attack prediction, recruit list and minimap go below. **Freeciv (GPL-2)** has an SDL2 client ([GitHub](https://github.com/freeciv/freeciv)). **Widelands (GPL-2)** ([GitHub](https://github.com/widelands/widelands)) and **LinCity-NG (GPL-2)** ([GitHub](https://github.com/lincity-ng/lincity-ng)) follow the same layout: map on top, build palette and statistics below. **OpenTTD** is the most loved of the group, but GitHub cannot classify its licence, and the OpenGFX, OpenSFX and OpenMSX data sets that make it free-to-ship are unverified ([GitHub](https://github.com/OpenTTD/OpenTTD)). DCSS and Cataclysm: DDA also return NOASSERTION ([crawl](https://github.com/crawl/crawl), [CDDA](https://github.com/CleverRaven/Cataclysm-DDA)). Cataclysm's menu density is exactly the problem a bottom touch list solves, which makes it worth the licence read. **Endless Sky (GPL-3)** puts flight on top and the radar, galaxy map and trading screens below ([GitHub](https://github.com/endless-sky/endless-sky)). OpenRCT2, OpenXcom, fheroes2, VCMI, CorsixTH, DevilutionX and Augustus are excluded because they need the commercial game files.

The highest-leverage engine work is in two small, permissive SDL2 runtimes:

- **TIC-80 (MIT)** ([GitHub](https://github.com/nesbox/TIC-80)) could run the game on top while its code, sprite, map, SFX and music editors work with the stylus below. That makes it both a game library and a creative tool.
- **LÖVE** (zlib, unverified) ([GitHub](https://github.com/love2d/love)) has no multi-window API ([itch.io](https://itch.io/post/3369826)). A small patch that targets the second KMS output would give Lua developers a DS-style target, next to our planned Lua runtime.

There are two smaller runtime candidates. Ren'Py, already present as PortMaster runtimes, fits "scene above, text and choice buttons below" ([PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json)). The **uxn/Varvara** ecosystem comes through **uxnds (MIT)**, which already puts the display on top and a keyboard on the touch screen ([GitHub](https://github.com/asiekierka/uxnds)). The Varvara ROMs it would run have unchecked licences.

**PuzzleScript (MIT)** is a PortMaster port ([GitHub](https://github.com/increpare/PuzzleScript)). It overlaps the planned puzzle pack, so treat it as an engine for that pack, not a separate store entry. Freedoom likewise belongs to the existing plan. DS Doom (GPL-2), which puts the map, HUD and touch controls below ([GitHub](https://github.com/TheChuckster/dsdoom)), is only a reuse note.

## DS homebrew is the day-one bundle, but most famous titles cannot be hosted

DS homebrew suits the rule better than 3DS homebrew. It was designed around a stylus on the bottom screen and a view on top, and its 256x192 4:3 screens scale cleanly onto 640x480 panels. 3DS homebrew targets a 400x240 top screen and treats the bottom as secondary ([GameBrew 3DS category](https://www.gamebrew.org/wiki/Category:3DS_open_source_homebrew)). Licences are the trap. GameBrew lists "Mixed" for nearly every old DS entry, so only a LICENSE or COPYING file in the source counts ([GameBrew NitroTracker](https://www.gamebrew.org/wiki/NitroTracker)).

Titles with a verified licence in their own repo, usable as `.nds` under DSCore with no porting:

- **NitrousTracker (GPL-3)**, covered above.
- **DSOrganize (GPL-3)** ([Flare183 mirror](https://github.com/Flare183/dsorganize)): calendar, to-do list, address book and scribble pad with a stylus keyboard. It overlaps the planned notes app, and its network features should be hidden.
- **WordleDS (GPL-3)**: board on top, keyboard below, active in 2026 ([GitHub](https://github.com/Epicpkmn11/WordleDS)). Its daily word matches the NYT list and it supports word-list mods, so the content needs a quick check before release.
- **Really Bad Eggs (MIT)**, a Puyo-style puzzler ([GitHub](https://github.com/ant512/ReallyBadEggs)).
- **cleancart.nds (Apache-2.0)**: ten small games whose assets are generated from code. They are built as self-grading emulator tests, which makes them more valuable as DSCore regression tests than as store headliners ([GitHub](https://github.com/devgyurak/cleancart.nds)).

On 3DS, **Craftus-Next (MIT)** puts the world on top and inventory below ([GitHub](https://github.com/tobid7/Craftus-Next)). Its textures are unchecked, and under Tanuki3DS the 5:3 top screen gets bars on our 4:3 panels.

These cannot be hosted: Colors! (the developer says the DS source "is not available") ([collectingsmiles](https://collectingsmiles.com/news/colors-v106/comment-page-2)), the original NitroTracker repo, citratracker, Tetattds, Warhawk DS (the authors ask people not to rehost it) ([GitHub](https://github.com/benbaker76/WarhawkDS)), Minicraft DS, Fireworlds, ccleste, 3DS Paint and Protein[DS]. All lack a licence file, so they are all rights reserved. Spelunky DS has GPL code but uses a separate "Spelunky User License" for its assets ([GitHub](https://github.com/dbeef/spelunky-ds)), which needs a legal read. Collab Doodle (MIT) ([GameBrew](https://www.gamebrew.org/wiki/Doodle_3DS)) is useful as stroke and shared-canvas code for the planned flipbook and for PictoChat, not as a store entry.

Hardware dependencies are an open risk. Much DS homebrew needs DLDI/FAT access, and a minority needs dswifi (DSOrganize's browser, DS Doom netplay, DSMI MIDI) ([GameBrew DSFTP](https://www.gamebrew.org/wiki/DSFTP)). None of the titles above has been run through DSCore's SD or Wi-Fi paths yet.

## A fifteen-app starting shortlist

The order weighs three things: how strongly the app uses both screens, whether the licence is already verified, and effort. Effort runs from S (days) through M (weeks) and L (months) to XL (a reimplementation).

| # | App | Licence | Run as | Effort | Top / bottom / hinge in one line |
|---|---|---|---|---|---|
| 1 | NitrousTracker | GPL-3, verified | `.nds` now, native SDL next | S then M | Pattern / stylus keys and mic sampler / notes rise into the pattern |
| 2 | WordleDS | GPL-3, verified | `.nds` | S | Board / keyboard / letters fly up into the row |
| 3 | uxnds + Varvara tools | MIT, verified (ROMs **unverified**) | `.nds` or native uxn | S | uxn display / keyboard and pointer |
| 4 | pt2-clone sampler | BSD-3, verified | Native SDL2 | S-M | Pattern and scopes / draw or mic-record a sample, drop it above |
| 5 | Brogue CE | AGPL-3, verified | PortMaster port with a second window | S-M | Dungeon / bag, log, character sheet / drag an item onto a monster |
| 6 | Tux Typing | GPL-2, verified | Native SDL | S-M | Falling words / full keyboard |
| 7 | Tux Paint | GPL-2+, verified (stamp packs **unverified**) | Native SDL2 | M | Stamps, tools, gallery / whole-panel canvas / a stamp drops onto the canvas |
| 8 | Battle for Wesnoth | GPL-2, verified (art **unverified**) | PortMaster port with a second window | M | Battlefield / unit card, recruits, minimap |
| 9 | LittleGPTracker | GPL-3 **unverified** | PortMaster port with a second window | S-M | Phrases / pads and instrument sliders |
| 10 | GrafX2 | GPL-2 **unverified** | PortMaster port with a second window | S-M | Picture at 1:1 / zoomed canvas and palette |
| 11 | Kanji and handwriting trainer | Zinnia BSD-3 verified; models **unverified** | Native, our kit | M | Animated stroke order / scored writing pad |
| 12 | Flashcards (FSRS, Anki import) | FSRS BSD-3 verified; Anki core **unverified** | Native, our kit | M | Card / handwritten answer and grading |
| 13 | Sheet music reader | Verovio LGPL-3 verified; scores per collection | Native, our kit | M | Current system / next system, transport, tap-to-turn |
| 14 | TIC-80, two screens | MIT, verified | Native SDL2 patch | S-M | Cart / stylus editors or a touch pad |
| 15 | Groovebox / MIDI surface | Own code on LGPL-2.1, BSD-2 and MIT engines | Native, our kit | M-L | Grid and meters / velocity pads, faders, XY pad |

**Licences to read first, before any build is hosted:**

- LittleGPTracker (the djdiskmachine fork's LICENSE)
- GrafX2 on GitLab
- OpenTTD together with OpenGFX, OpenSFX and OpenMSX
- Furnace, MilkyTracker, DCSS and Cataclysm: DDA (all four report NOASSERTION)
- The Zinnia model files: Tomoe's LGPL-2.1 vs GPL-2 conflict, and KanjiVG's CC BY-SA terms
- Anki's `rslib`
- Each Varvara ROM that uxnds would ship
- Tux Paint's stamp packs and Wesnoth's art
- WordleDS's word list
- TuxMath and LÖVE
- Craftus-Next's textures
- Spelunky DS's asset licence
- DSOrganize's canonical repo, which has moved to negativeflare.xyz

A practical rule: wherever GameBrew says "Mixed" or GitHub says NOASSERTION, the licence status is unknown until someone reads the file.

**Gaps in the research.**

- **Nothing ran on hardware.** No title was tested through DSCore's DLDI or Wi-Fi paths, Tanuki's sdmc, or a two-window SDL build on our KMS stack.
- **NitrousTracker's SDL frontend.** Whether it is SDL3-only, and how it maps the two DS screens on PC, was not confirmed.
- **LibreSprite on KMS** without X11 is unverified.
- **Synth CPU cost.** There are no numbers for Surge, Zyn or Dexed on the A55 cores.
- **Unchecked homebrew.** About 40 GameBrew-listed candidates were never opened, among them POWDER, NetHack DS, Bottomless Block Barrage, Eigenmath DS and DSlibris.
- **Rhythm content.** No free-music chart library was found for a Taiko-style rhythm app.
- **Data licences.** Star catalogue licences were not researched.
- **User wishes.** First-hand wish lists from Reddit and the Anbernic forums are missing, so demand signals come from press and GitHub issues.

## Conclusion

The research changes the store's starting question from "what can we port?" to "what already has a hinge inside it?" The projects that win are the ones whose own UI is already two regions: a tracker's pattern and keys, GrafX2's magnifier, Brogue's sidebar and Wesnoth's unit panel. For these, the work is moving an existing panel across the hinge rather than designing a new one. That makes the two-window SDL patch for PortMaster ports, together with the TIC-80 and LÖVE runtime patches, the most reusable engineering in the plan. Each patch unlocks many apps at once.

The licence picture is the other lesson. The DS homebrew scene looks large but is mostly unlicensed, and the recognisable names (Colors!, NitroTracker, Minicraft DS) cannot be shipped. The store's identity will therefore come less from nostalgia ports and more from **native learning and music apps built on permissive engines** (Zinnia, FSRS, Verovio, FluidSynth). No other handheld OS offers those today, and they keep all of the code under our control.
