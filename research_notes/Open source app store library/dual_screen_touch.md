# Open-source dual-screen and touch-first software for the RG DS Core app store

Scope: software built for two screens plus touch, or easy to adapt, to inspire and seed the RG DS Core app store. Target: RG DS (two 640x480 panels, bottom one touch) and RG DS Plus (1024x768 each), RK3568, Mali-G52, Buildroot + SDL2 on KMS. Design rule: the top screen shows, the bottom screen is the touch instrument, never one screen's app split in half. Research done 2026-11-30, 16 web lookups. Licences are only what the sources say. Before hosting anything, read the project's own LICENSE file.

## Which free-licensed NDS/3DS homebrew could run as-is through our DS engine, or be ported to native Linux, and is the licence OK for us to host?

### Takeaway
NitrousTracker is the clearest win. It is a GPLv3 fork of NitroTracker, active as of 2026-11-20, and its CI already builds NDS, 3DS, Windows and Linux with an SDL3 frontend. It can be hosted and ported natively. Most other classic DS homebrew (DSOrganize, Protein[DS], Colors!, DSMI tools) is listed with a "Mixed" or unclear licence, or has no source released, so it needs a per-project licence check before hosting. Several small 3DS drawing apps have source on GitHub, and at least one is MIT.

### Cited Findings
**Music**
- NitrousTracker (fork of 0xtob's NitroTracker, a FastTracker II-style tracker):
  - GPLv3, with bundled parts under LGPL-2.1, BSD-3-Clause and MIT. Mostly C++ (86.6%). — [Codeberg NitrousTracker](https://codeberg.org/NitrousTracker/nitroustracker)
  - Latest commit 2026-11-20, 32 releases, 84 open issues. — [Codeberg NitrousTracker](https://codeberg.org/NitrousTracker/nitroustracker)
  - CI builds for NDS, 3DS, Windows and Linux. There is an `sdl/source` directory, and SDL3 is listed as a component. — [Codeberg NitrousTracker](https://codeberg.org/NitrousTracker/nitroustracker)
- libntxm (the NitrousTracker .xm playback library) is GPLv3. — [Codeberg libntxm](https://codeberg.org/NitrousTracker/libntxm)
- The original NitroTracker source is at github.com/0xtob/nitrotracker. GameBrew lists its licence as "Mixed", and its credits say it is under a free software licence. — [GitHub 0xtob/nitrotracker](https://github.com/0xtob/nitrotracker); [GameBrew NitroTracker](https://gamebrew.org/wiki/NitroTracker)
- A FeOS port exists (fincs/nitrotracker-feos). Its licence shows as "other" on a third-party index. — [ecosyste.ms](https://awesome.ecosyste.ms/projects/github.com%2Ffincs%2Fnitrotracker-feos)
- DSMI (DS MIDI over Wi-Fi):
  - The DSMI server (dsmidiwifi) is GPL (GPL-2 text referenced, © 2007 Tobias Weyand), per the Debian copyright file. — [Debian copyright](https://tracker.debian.org/media/packages/d/dsmidiwifi/copyright-2)
  - libdsmi is described as an open source library. Downloads are on the Google Code archive. — [Google Code dsmi](https://code.google.com/archive/p/dsmi/downloads)
- Protein[DS] (a DS audio scratch/manipulation tool):
  - The author released the sources in 2022 ("Sources v220502"). — [Protein[DS] official page](https://sites.google.com/site/gorgull/proteinds-official-page)
  - GameBrew lists the licence as "Mixed" and credits DSMidiWifi and NDSMotion. — [GameBrew ProteinDS](https://gamebrew.org/wiki/ProteinDS)
- DS MIDI Keyboard and Pulse DS are both listed "Mixed" on GameBrew. — [GameBrew DS MIDI Keyboard](https://www.gamebrew.org/wiki/DS_MIDI_Keyboard); [GameBrew Pulse DS](https://www.gamebrew.org/wiki/Pulse_DS)
- A 2008 Make roundup lists DS homebrew music tools, including OSC for DS. Useful background for a "DS as controller" lineage. — [Make: DS homebrew music roundup](https://makezine.com/?p=41057); [Make: OpenSoundControl for DS](https://makezine.com/article/home/fun-games/opensoundcontrol-for-nint)

**Organiser**
- DSOrganize 3.2 (Jennifer Taylor / DragonMinded), last updated 2008-02-02. It covers calendar, todo, address book, scribble pad, browser and launcher. GameBrew lists the licence as "Mixed". A fan mirror of the source is at github.com/marcosptf/DSOrganize-3.2, and its licence terms were not shown in the results. — [GameBrew DSOrganize](https://gamebrew.org/wiki/DSOrganize); [GitHub mirror](https://github.com/marcosptf/DSOrganize-3.2)

**Drawing**
- Colors! (Jens Andersson), a DS painting app:
  - The developer said the DS source "is not available". — [collectingsmiles comments](https://collectingsmiles.com/news/colors-v106/comment-page-2)
  - One Wikipedia mirror lists it as proprietary, and GameBrew says "Mixed". — [Wikipedia mirror](https://ipfs.ssi.eecc.de/ipns/en.wikipedia-on-ipfs.org/wiki/Colors!); [GameBrew](https://gamebrew.org/wiki/Colors!)
  - The OLPC/Sugar port says "All source code is included in the activity bundle". It is a natural-media painting activity based on the DS program. — [OLPC wiki](https://wiki.laptop.org/go/Colors!); [Sugar Labs](https://wiki.sugarlabs.org/go/Activities/Colors)
- 3DS drawing apps with source:
  - Collab Doodle (ArmstrongThomas/Doodle) is MIT and uses the bottom screen as the canvas, with shared server canvases. — [GameBrew Doodle 3DS](https://www.gamebrew.org/wiki/Doodle_3DS)
  - Magic Draw (natsuneco/magic-draw) has canvases up to 1024x1024, brush, eraser and fill. — [GameBrew Magic Draw](https://www.gamebrew.org/wiki/Magic_Draw_3DS); [GBAtemp post](https://gbatemp.net/posts/10844397/)
  - 3DS Junkdraw (randomouscrap98/3ds_junkdraw) is "extremely simple", with the "focus on simplicity and ease of reimplementation". — [GameBrew 3DS Junkdraw](https://gamebrew.org/wiki/3DS_Junkdraw); [GBAtemp thread](https://gbatemp.net/threads/3ds-junk-draw.658158/post-10495715)
  - Also listed: Pixel-Painter 3DS, 3DS Paint, 3DS Motion (animation) and KSketch 3DS. — [GameBrew Pixel-Painter](https://gamebrew.org/wiki/Pixel-Painter_3DS); [GameBrew 3DS Motion](https://gamebrew.org/wiki/3DS_Motion); [GameBrew KSketch](https://gamebrew.org/wiki/KSketch_3DS)

**Universal-Team DS database**
- The database lists current DS homebrew: Pixel Doodle (pixel-art editor and animation for DS/DSi/3DS, by Thomas Armstrong), Wordle DS, Tic-Tac-DS, Box (Close the Box), LudoNDS, Pistol Pong DS, DSFetch and ds-micpassthrough. The index page shows no licences. — [Universal-Team DB DS](https://db.universal-team.net/ds/)

### Inferences
- **NitrousTracker is the best candidate for a native port.**
  - GPLv3 lets us host and modify it, as long as we ship source.
  - It already has an SDL frontend and Linux CI, so a native aarch64 SDL2/SDL3 build on KMS looks realistic. It should be better than running the .nds through DSCore, since we would get the 640x480/1024x768 panels at full resolution, real audio output and file access.
  - The DS layout already fits our rule: the pattern view sits on the top screen, and the bottom screen is a stylus-driven instrument (keyboard, sample editor). This layout is from general knowledge of NitroTracker, not from a cited source.
  - It needs SDL3 or a backport. We ship SDL2, so check whether the frontend is SDL3-only.
- **Running free .nds homebrew through DSCore is legally simple**, since it needs no BIOS from us if DSCore uses HLE BIOS. Licences still decide whether we may redistribute the .nds file.
  - "Mixed" GameBrew entries should be treated as "ask the author" or "link to the upstream download". They should not be bundled.
- **The Colors! DS source is not free.** The OLPC/Sugar bundle includes source, but no licence was confirmed. Do not port it without checking.
- **Collab Doodle (MIT) and 3DS Junkdraw are small references for reuse in the planned flipbook/notes apps.** They show stroke capture, palettes and simple file formats. Collab Doodle's shared canvas could inspire a Nearby/PictoChat-style shared doodle.
- **DSMI's protocol (DS → PC MIDI over Wi-Fi) is a template for an "RG DS as MIDI controller" app.** Our Linux stack can use ALSA sequencer or RTP-MIDI directly instead of the DSMI server.

### Gaps
- No exact licence texts were read for 0xtob/nitrotracker, DSOrganize, Protein[DS], libdsmi, Magic Draw, Junkdraw or Pixel Doodle. The search results only gave "Mixed" or no licence. Each repo's LICENSE needs a check before hosting.
- It is unconfirmed whether NitrousTracker's SDL frontend is SDL3-only, and how it maps the two DS screens on PC (two windows, or stacked).
- No text-editor DS homebrew with a confirmed free licence was found in the time available.
- 3DS homebrew mostly uses the 3DS's top 400x240 + bottom 320x240 touch. Running it would need porting from libctru/citro2d. Tanuki3DS could run .3dsx/.cia homebrew, but none of these apps were tested on it.

## What do the RG DS communities (ROCKNIX, BananaOS, Reddit r/SBCGaming, Anbernic forums) already do with the second screen, and what do they wish for?

### Takeaway
The community's second-screen work today is mostly:
- dual-screen frontends and themes (ROCKNIXDS, RetroDualStation, canvas-ds, Multi Pop);
- "companion screen" game ports that move map, HUD and inventory to the bottom panel (GASQBDUV's BananaOS forks of SM64, Zelda 3, Minish Cap, Metroids, ScummVM; kyannon's gba-ds).

Native dual-screen apps (not games) barely exist. The only one found is the ROCKNIXDS Pokémon Bank, which shows details on top and boxes below. Requests that keep coming up: Android apps that use the second display, emulator sub-screens on a second monitor, and video or walkthroughs on the spare panel.

### Cited Findings
**ROCKNIX**
- ROCKNIXDS (JorreFog) is MIT, except bank/, which is GPL-3.0 because it links PKHeX.Core. — [GitHub ROCKNIXDS](https://github.com/JorreFog/ROCKNIXDS)
  - It ships libdsflip/SuperDrastic (each DS screen on its own panel; the in-game menu covers both panels; RetroAchievements pop-ups on top).
  - Pixel frontend: cover, stats and achievements on top; system shelf and cartridges on the bottom.
  - dii-ess-aye DSi-style theme: case, screenshot and achievements on top; carousel on the bottom.
  - Döda Kvarter, a zombie roguelike built for both screens.
  - Bank & Trade: Pokémon details and legality on top, boxes on the bottom.
  - Store: what's new on top, Updates tab on the bottom.
  - Stock ROCKNIX themes use the top panel only, with the bottom panel off.
  - Development has moved to BananaOS.
  - Parked or wished items: Wi-Fi online play (full-cone NAT), hardcore RetroAchievements, gptokeyb hotkeys, the RG DS Plus mic (issue 26), and 3x resolution (the page contradicts itself on this).
- RetroDualStation (Ninte86hl) is a dual-screen EmulationStation add-on installed via Ports. The dual-screen build has no ScreenScraper and no RetroAchievements. — [GitHub RetroDualStation](https://github.com/Ninte86hl/RetroDualStation); [rocknix-dualstation](https://github.com/Ninte86hl/rocknix-dualstation)
- canvas-ds (toniremi) is a dual-screen adaptation of the Canvas-ES theme for the RG DS on ROCKNIX. — [GitHub canvas-ds](https://github.com/toniremi/canvas-ds/)
- Multi Pop RG DS (ballardcm) is a prototype dual-screen frontend for the original RG DS only. — [GitHub multi-pop-rgds](https://github.com/ballardcm/multi-pop-rgds)
- gba-ds (kyannon) is a dual-screen GBA setup for Android and Linux handhelds. The game is on one screen, and the game's own live map is on the other. — [GitHub gba-ds](https://github.com/kyannon/gba-ds)

**BananaOS (GASQBDUV forks, all needing user-supplied game data)**
- Metroid Fusion, Super Metroid and Zero Mission run in RetroArch on top. The bottom panel has a status strip, sector map, item tabs and a setup tab. Tested on an RG DS Plus with BananaOS 0.5.0.1. — [Fusion release](https://github.com/GASQBDUV/RetroArch/releases/tag/bananaos-fusion-v1.0); [Super Metroid](https://github.com/GASQBDUV/RetroArch/releases/tag/bananaos-super-metroid-v1.0); [Zero Mission](https://github.com/GASQBDUV/RetroArch/releases/tag/bananaos-zero-mission-v1.0)
- sm64ex-alo: the bottom screen shows a level map with Mario's position, lives, coins, stars and the music title, and the HUD is removed from the top. A touch menu is not yet done. — [GitHub sm64ex-bananaos](https://github.com/GASQBDUV/sm64ex-bananaos)
  - A separate RG DS Plus fork exists. — [Luiz-Wendland/sm64-rgds](https://github.com/Luiz-Wendland/sm64-rgds/releases/tag/v1.0.0)
- Minish Cap: map, quest status and touch inventory on the bottom. — [tmc-android release](https://github.com/GASQBDUV/tmc-android/releases/tag/bananaos-tmc-v1.0.0)
- Zelda 3: one window spans both panels, with map and inventory on the bottom half and touch on that half. — [zelda3-android release](https://github.com/GASQBDUV/zelda3-android/releases/tag/bananaos-zelda3-v1.0)
- ScummVM: the bottom screen can mirror the top, show an enlarged verb and inventory screen, or show a zoomed view with a frame. — [GitHub scummvm-bananaos](https://github.com/GASQBDUV/scummvm-bananaos)

**Android dual-screen community (AYN Thor, GammaOS on the RG DS)**
- A PocketVibe feature request notes the Android app uses only the main display, so on an RG DS with GammaOS Nano the bottom screen stays unused. — [GitHub issue](https://github.com/cobanov/pocketvibe/issues/19)
- Thor Wayfinder is a utility to move or swap apps between the top and bottom displays with back-button gestures. Its README has build-from-source steps, and it is called "experimental". — [GitHub Thor-Wayfinder](https://github.com/Thor-Wayfinder)
- The AYN Thor has a per-app "Screen Launch" setting: Auto, Top or Bottom. — [Retro Game Corps dual-screen guide](https://retrogamecorps.com/2025/10/27/dual-screen-android-handheld-guide/?like_comment=58422)
- Stardual Valley is a Stardew Valley mod that puts maps, inventory, crafting, menus and the wiki on the second screen. It runs on the AYN Thor through Cinderbox. — [TweakTown](https://www.tweaktown.com/news/114754/stardew-valley-mod-brings-inventory-maps-crafting-and-more-to-a-second-screen/index.html); [games.gg](https://games.gg/news/stardew-valley-gets-dual-display-support-for-ayn-thor/)
- A Godot Android dual-screen plugin lets you swap primary and secondary screens. It is name-your-price on itch.io, with no licence confirmed. — [itch.io](https://flametime.itch.io/godot-android-dual-screen-plugin)
- Pre-release coverage pitched the RG DS's second panel for videos or a walkthrough guide while gaming. — [Notebookcheck](https://www.notebookcheck.net/Anbernic-RG-DS-teased-in-fresh-video-before-release-with-dual-screen-versatility-showcased.1147876.0.html)
- In a DS/3DS forum debate, one camp values map and inventory on the bottom screen, and another says this just makes the screen "more controller". — [Famiboards](https://famiboards.com/threads/what-was-the-most-unnecessary-and-necessary-use-of-the-second-screen-of-the-ds-3ds.5603/)

### Inferences
- **Ideas we already ship, or should match:**
  - Store showing what's new on top and actions below.
  - "Details above, collection below" (Bank pattern).
  - Live map and HUD companions. Our Play companions already cover these, and the BananaOS forks are per-game ports of the same idea.
  - A ScummVM verb/zoom screen. We have mouse mode with a touch pad below.
- **Open gap in the community: native non-game dual-screen apps.** The scene has frontends and game companions, but almost no music, drawing, reading or utility apps that use both panels on purpose. That is the space an RG DS Core app store can own.
- **Licences of the community repos:**
  - ROCKNIXDS is MIT, so its themes and Store UI patterns can be studied and reused freely.
  - Bank is GPL-3.0 via PKHeX.
  - The licences of the GASQBDUV forks follow their upstreams. RetroArch and ScummVM are GPL; sm64ex and zelda3 are decompilations or reimplementations that need user-supplied game data. These are excluded under our "no commercial game files" rule except as design reference.

### Gaps
- No Reddit r/SBCGaming, r/RG_DS or Anbernic forum threads came up in search, so community wishlists are only lightly sourced. They come from GitHub issues and a few articles, not a survey of forum posts.
- BananaOS's own docs or issue tracker about the second screen were not found. Only the third-party GASQBDUV forks came up.
- Licences for Thor Wayfinder and Stardual Valley were not confirmed.

## Which open-source touch-first apps translate best to a small touch screen under a display?

### Takeaway
The strongest candidates have a natural "view on top, instrument below" split:
- **Trackers and grooveboxes:** NitrousTracker (GPLv3).
- **OSC/MIDI control surfaces:** Open Stage Control (GPL-3.0) is the reference design, but it is Electron, so reimplement its widget model in SDL rather than port it.
- **Handwriting input:** the Zinnia engine (BSD) with Tomoe-derived models (LGPL-2.1 per most packagers) gives kanji/CJK stylus input on the bottom panel, with candidates and the text on top.
- **Two-pane patterns:** Microsoft's Surface Duo samples (companion pane, dual view, two-page, list-detail, extended canvas) document patterns that map directly onto our two panels.

### Cited Findings
- **Open Stage Control** (Jean-Emmanuel Doucet / AMMD) is GPL-3.0, a "libre, modular OSC/MIDI controller". It is a bi-directional control surface with multi-touch and a built-in live editor, built on web tech and Electron. Latest version seen: 1.26.2. — [ecosyste.ms](https://awesome.ecosyste.ms/projects/github.com%2Fjean-emmanuel%2Fopen-stage-control); [AlternativeTo](https://alternativeto.net/software/open-stage-control/about); [Linux Magazine FOSSPicks](https://www.linux-magazine.com/Issues/2017/198/FOSSPicks/(offset)/9); [Softpedia changelog](https://www.softpedia.com/progChangelog/Open-Stage-Control-Changelog-258428.html)
- **Zinnia** handwriting recognition: the engine is new BSD (FreeBSD port: BSD3CLAUSE). — [SourceForge zinnia](https://www.sourceforge.net/projects/zinnia); [FreshPorts](https://www.freshports.org/japanese/zinnia/)
  - Tomoe-derived Japanese models are LGPL-2.1 per SUSE/Debian packaging, but Arch's tegaki model package says GPL2. — [SUSE PackageHub](https://packagehub.suse.com/packages/zinnia-tomoe); [Debian tegaki-zinnia-japanese](https://packages.debian.org/nl/sid/x32/tegaki-zinnia-japanese); [AUR](https://aur.archlinux.org/pkgbase/tegaki-models-zinnia-japanese)
  - Models derived from KanjiVG take KanjiVG's Creative Commons licence. — [Kanji Recognizer acknowledgments](https://sites.google.com/site/kanjirecognizer/acknowledgments)
  - Traditional and simplified Chinese tegaki-zinnia models are also packaged. — [Linux Mint tegaki-zinnia-traditional-chinese](https://community.linuxmint.com/software/view/tegaki-zinnia-traditional-chinese)
- **Surface Duo two-screen patterns:** Microsoft's samples cover CompanionPane (photo editor: canvas on one screen, tools on the other), DualView (restaurant list + map), TwoPage (e-reader), ListDetail, ExtendCanvas, and Diary (calendar pane + diary editor). They exist in Jetpack Compose, Flutter, Xamarin and Uno versions. — [surface-duo-compose-samples README](https://github.com/microsoft/surface-duo-compose-samples/blob/main/README.md); [Microsoft Learn samples](https://learn.microsoft.com/dual-screen/android/samples); [Flutter samples](https://github.com/microsoft/surface-duo-sdk-samples-flutter); [Large-screen design patterns](https://devblogs.microsoft.com/surface-duo/large-screen-design-patterns/)
- **DSMI / DSMidiWifi** turned the DS into a wireless MIDI controller, the historical precedent for "DS as touch instrument". — [Make: DSMidiWifi](https://makezine.com/article/technology/dsmidiwifi-nintendo-ds-wireles); [MATRIXSYNTH](https://www.matrixsynth.com/2008/11/dsmi-midi-for-nintendo-ds.html)

### Inferences
These two-screen design patterns are worth copying. Each one obeys "top shows, bottom is the instrument, things cross the hinge":
1. **Companion pane / instrument below** (Surface Duo CompanionPane, NitroTracker, Protein[DS]):
   - Output (canvas, pattern grid, waveform) on top; tools, keys, pads and sliders on the touch panel.
   - Hinge-crossing moment: a pad press lights up a note that scrolls up into the pattern view.
2. **Write below, read above** (Zinnia handwriting, DS PictoChat):
   - Stroke box on the bottom; recognised characters and the document on top.
   - Reusable for notes, a kanji dictionary or drill app, and search fields in any app.
   - The Zinnia engine is BSD, so it is safe to link. Model files need a licence pick: KanjiVG (CC BY-SA) or Tomoe (LGPL-2.1, but packagers disagree).
3. **Details above, collection below** (ROCKNIXDS Bank, Store, DSi themes, Surface Duo ListDetail/DualView):
   - Library, store, music library, card collections. Drag an item up to "open" it on the top screen.
4. **Two-page spread** (Surface Duo TwoPage): only for reading, comics and manuals, where two pages really are one object.
   - Otherwise keep the rule (page on top, touch page-strip and annotations below), since two pages side by side split one app in half.
5. **Map/HUD companion** (BananaOS forks, gba-ds, our Play companions): the game or view is on top, and the bottom is a live, touchable map or inventory.
6. **Control surface** (Open Stage Control, DSMI):
   - The bottom panel is a configurable OSC/MIDI surface (faders, XY pad, keys), and the top shows meters, the scene name and the mapping.
   - Rewrite natively in SDL2: Electron is too heavy for our stack, and Open Stage Control's JSON layout format could be read for compatibility. Being GPL-3.0, reusing its code means GPL for that app.

**Reusable code for apps we already plan**:
- Flipbook: 3DS Motion and Pixel Doodle as UX references; Collab Doodle (MIT) for stroke and shared-canvas code.
- Notes: Zinnia for handwriting-to-text, and the DSOrganize scribble pad as a UX reference (licence unclear, so do not copy code).

**Candidates for new apps** (not on the planned list):
- Tracker/groovebox: port NitrousTracker.
- MIDI/OSC controller.
- Handwriting kanji dictionary.
- Shared doodle canvas over Nearby (Collab Doodle idea).
- Audio scratch toy (Protein[DS] concept, after a licence check).
- Small touch games from the DS homebrew DB (Wordle DS, Close the Box, Ludo), after per-licence checks.

### Gaps
- I did not research other touch-first open-source projects in this pass: grooveboxes (e.g. MilkyTracker, Sunvox-like free projects), sketching engines (MyPaint brushlib/libmypaint), on-screen keyboards, map or star-chart tools, and card games. So I have no licence or port findings to cite for them. A follow-up search is needed if the report wants them.
- No Tesseract-on-device evidence was gathered. Zinnia is the lighter fit for stylus input, and Tesseract targets images, not strokes.
- I found no reliable source on open-source apps made for the Ayaneo Flip DS or Retroid dual-screen add-ons.
