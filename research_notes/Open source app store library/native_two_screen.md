# Open-source projects that make strong NATIVE two-screen apps on RG DS Core

Research date: 2026-11-30. Target: RG DS (2x 640x480, bottom touch) / RG DS Plus (2x 1024x768), RK3568, Mali-G52 GLES 3.2, SDL2 on KMS/DRM, PortMaster runtimes available. Rule: top shows, bottom is the touch instrument, things cross the hinge; never one app cut in half.

Method notes (for the report writer):
- Licence / language / last-push data for GitHub projects was pulled from the GitHub REST API on 2026-11-30 (`api.github.com/repos/<owner>/<repo>`). "NOASSERTION" means GitHub could not classify the LICENSE file (usually a GPL text plus extra files, or a custom licence); in those rows the licence given in brackets is from my prior knowledge and was NOT re-verified this session, so it is flagged "(unverified)".
- PortMaster presence was checked by downloading the live catalogue `ports.json` (1,574 ports) from [PortMaster-Info](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json) and searching it. "PM: yes (name.zip)" below means the port is in that catalogue; "PM: no" means not found by name.
- Porting effort is my estimate for getting it onto our SDL2/KMS app kit with both panels. Scale: S = days (already SDL2, needs a second window/view), M = weeks (SDL2 but UI must be re-laid-out for 640x480 + touch), L = months (Qt/GTK/Java/Godot or engine work), XL = reimplementation using the project as a library.

---

## Q1. Music: trackers, grooveboxes, synths, drum pads

### Takeaway
Trackers are the single best fit: they are already SDL, already built for tiny screens and d-pads, and the Nintendo DS has proven prior art (NitroTracker: pattern on one screen, stylus instrument/keyboard on the other). Furnace and LittleGPTracker are the top candidates; synth engines (Dexed/msfa, Surge XT, ZynAddSubFX, FluidSynth, sfizz, libpd) are best reused as engines under our own two-screen instrument UI rather than ported whole (their GUIs are JUCE/FLTK/Qt).

### Cited Findings
- **NitroTracker (prior art)** is a FastTracker II style tracker for the Nintendo DS with on-screen keyboard composition, stylus pattern select/copy and WAV sample load/save — [GameBrew](https://www.gamebrew.org:443/wiki/NitroTracker); source at [github.com/0xtob/nitrotracker](https://github.com/0xtob/nitrotracker); reported relicensed as GPLv3 by [CDM](https://cdm.link/nitrotracker-ds-music-tool-now-open-source/), while GameBrew lists licence "Mixed" (conflict, unresolved). An active fork NitrousTracker had a 0.4.10 release 2024-07-29 — [GameBrew NitrousTracker](https://gamebrew.org/wiki/NitrousTracker_DS), [Universal-DB](https://db.universal-team.net/ds/nitroustracker).
- **LittleGPTracker / "the piggy"** (C++): in PortMaster as `littlegptracker.zip` (aarch64, porter ohol-vitaliy), described as "a music tracker optimised to run on portable game consoles" — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json). Active fork [djdiskmachine/LittleGPTracker](https://github.com/djdiskmachine/LittleGPTracker) last pushed 2026-10-17 (GitHub licence NOASSERTION); GameBrew lists a Vita port under GPL-3.0 — [GameBrew LGPT Vita](https://gamebrew.org/wiki/LittleGPTracker_Vita). Fork table lists Miyoo Mini, Garlic, RG35XX Plus, PSP ports — [EQ4 fork](https://github.com/EQ4/LittleGPTracker). Linux Links: written in C++, optimised for handhelds — [LinuxLinks](https://www.linuxlinks.com/little-piggy-tracker-music-tracker/).
  - Two-screen design: top = song/chain/phrase screens (the whole LGPT screen stack stays d-pad driven); bottom = touch instrument: piano/drum pads to audition and step-enter notes into the cursor row, plus an instrument/table parameter panel with sliders. Hinge: tap a pad below, the note lands in the phrase above; drag a sample from a bottom browser up into an instrument slot. Effort: S-M.
- **Furnace** (C++, SDL2 + Dear ImGui, multi-chip chiptune tracker): [tildearrow/furnace](https://github.com/tildearrow/furnace), last push 2026-11-25, 3,945 stars, licence NOASSERTION [GPL-2.0-or-later, unverified]. PM: no.
  - Design: top = pattern editor + oscilloscopes per chip channel; bottom = chip instrument editor (FM operator envelopes drawn with the stylus, wavetable drawn by finger), piano. ImGui already has touch handling, so effort M (needs a second ImGui context per window + a 640x480 layout).
- **MilkyTracker** (C++, SDL2, FT2 clone): [milkytracker/MilkyTracker](https://github.com/milkytracker/MilkyTracker), last push 2026-09-10, licence NOASSERTION [GPL-3, unverified]. PM: no. Design: top = pattern; bottom = FT2 sample editor (draw waveform/loop points by touch) + instrument envelopes + keyboard. Effort M (fixed 640x480/800x600 UI already exists — 640x480 fits our panel exactly).
- **Schism Tracker** (C, SDL, Impulse Tracker clone): [schismtracker/schismtracker](https://github.com/schismtracker/schismtracker), GPL-2.0, last push 2026-11-19. PM: no. Native 640x400 text-mode UI. Design: top = pattern/order list; bottom = sample/instrument list + touch keyboard + IT envelope editor. Effort S-M.
- **pt2-clone** (ProTracker 2 clone, C, SDL2): [8bitbubsy/pt2-clone](https://github.com/8bitbubsy/pt2-clone), BSD-3-Clause, last push 2026-11-27. Permissive licence = easiest to embed. Design: top = pattern + scopes, bottom = sampler (draw/crop samples, mic-record a sample with the built-in mic). Effort S-M.
- **klystrack** (C, SDL2, chiptune tracker+synth): [kometbomb/klystrack](https://github.com/kometbomb/klystrack), licence NOASSERTION [MIT, unverified], last push 2022-03-23 (stale). PM: no.
- **ChooChooTracker** is in PortMaster (`choochootracker.zip`) — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json) (licence not checked).
- **Orca-c** (livecoding grid sequencer, C/ncurses): [hundredrabbits/Orca-c](https://github.com/hundredrabbits/Orca-c), MIT, last push 2025-04-16. Design: top = the Orca grid running; bottom = operator palette (tap A-Z operators to place at the cursor), MIDI/synth mixer. Engine is tiny and MIT. Effort M (replace ncurses view with our renderer; add a synth since Orca only emits MIDI/OSC).
- **Hydrogen** (drum machine, C++/Qt): [hydrogen-music/hydrogen](https://github.com/hydrogen-music/hydrogen), GPL-2.0, last push 2026-11-29. Qt GUI → reuse the **core engine + drumkit format** (`h2core`) under our UI. Design: top = song/pattern grid; bottom = 4x4 touch pads with velocity from tap position, finger-roll repeat. Effort L (core extraction) or XL.
- **Dexed** (DX7 FM synth, JUCE): [asb2m10/dexed](https://github.com/asb2m10/dexed), GPL-3.0, last push 2026-11-27. Loads the large archive of DX7 sysex banks. Design: top = algorithm diagram + 6 operator envelopes animating; bottom = keyboard / XY pad / operator sliders. Effort L (engine reuse, JUCE GUI dropped).
- **Surge XT** (hybrid synth): [surge-synthesizer/surge](https://github.com/surge-synthesizer/surge), GPL-3.0, last push 2026-11-29 — engine reuse only (JUCE GUI). Effort L; CPU budget on A55 cores needs measuring (gap).
- **ZynAddSubFX**: [zynaddsubfx/zynaddsubfx](https://github.com/zynaddsubfx/zynaddsubfx), GPL-2.0, last push 2026-09-10 — has a headless/OSC-controlled engine; UI would be ours. Effort L.
- **FluidSynth** (SoundFont player, C): [FluidSynth/fluidsynth](https://github.com/FluidSynth/fluidsynth), LGPL-2.1, last push 2026-11-30. **sfizz** (SFZ player): [sfztools/sfizz](https://github.com/sfztools/sfizz), BSD-2-Clause, last push 2025-03-17. These are the sound sources for any groovebox/drum-pad/ear-training app.
- **Pure Data / libpd**: [pure-data/pure-data](https://github.com/pure-data/pure-data), licence NOASSERTION [BSD-3, unverified], last push 2026-11-27. Design: top = running patch / visualiser; bottom = generated touch controls bound to Pd receive names (Organelle-style). Effort M with libpd.

### Inferences
- Best bets in order: (1) LittleGPTracker (already on PortMaster, handheld-native), (2) Furnace (huge chiptune community, ImGui touch), (3) pt2-clone/Schism (permissive or simple, 640x480-native), (4) an own "groovebox" built on FluidSynth/sfizz + Hydrogen drumkits with Orca-style sequencing.
- The NitroTracker/DS-10 lineage proves the "pattern above, stylus instrument below" split is what users of DS music tools expect; the mic makes "record a sample on the bottom, drop it into the tracker above" a natural hinge action.
- Synth GUIs (JUCE, FLTK, Qt) are not worth porting; engines are. Our kit draws the controls.

### Gaps
- Exact licences of MilkyTracker, Furnace, LGPT forks, klystrack, Pd were not re-verified (GitHub NOASSERTION).
- No measurements of Surge/Zyn/Dexed CPU cost on RK3568 Cortex-A55; found no published numbers.
- Whether Furnace has been built for any ARM Linux handheld CFW: not found.

---

## Q2. Creative: pixel art, drawing, sprite/tile/map editors

### Takeaway
Grafx2 is already in PortMaster and LibreSprite is an active GPL-2 SDL-based Aseprite fork; both map cleanly to "full canvas/animation preview on top, zoomed touch canvas + palette below". Tux Paint is the standout kids' creative app (GPL, SDL2, touch-first). Map/tile editing is best done as our own editor reading Tiled's TMX format.

### Cited Findings
- **GrafX2** (Deluxe Paint-style 256-colour paint, C, SDL2): in PortMaster as `grafx2.zip` (aarch64, porter Cebion) — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json). Project lives on GitLab (the GitHub path returned 404); licence [GPL-2, unverified]. Design: top = whole picture at 1:1 with the current magnifier rectangle shown (GrafX2 already has a split "magnifier" view — we move it across the hinge); bottom = zoomed pixel canvas + palette + tool strip. Hinge: drag the magnifier frame on top with the d-pad, draw below with stylus. Effort S-M.
- **LibreSprite** (Aseprite fork from the last GPL version, C++): [LibreSprite/LibreSprite](https://github.com/LibreSprite/LibreSprite), GPL-2.0, last push 2026-11-21, 8,896 stars. PM: no. Design: top = animation preview looping + onion skin + timeline; bottom = zoomed frame canvas + palette + layers. Effort M (its UI toolkit is SDL2-backed; layout must shrink to 640x480).
- **Pixelorama** (pixel art editor in Godot/GDScript): [Orama-Interactive/Pixelorama](https://github.com/Orama-Interactive/Pixelorama), MIT, last push 2026-11-29, 11,256 stars. Godot 4 app; see Q4 for Godot on KMS. Effort L. MIT makes it the most reusable code (palette/tilemap logic).
- **Tux Paint** (kids' drawing, C, SDL2): GPL-2.0-or-later per [FSF directory](https://directory.fsf.org/wiki/Tux_Paint) and [Wikipedia](https://www.wikipedia.org/wiki/Tux_Paint); SourceForge lists GPLv2 — [SourceForge](https://sourceforge.net/projects/tuxpaint/). Requires SDL2, SDL2_image, SDL2_gfx, SDL2_ttf, SDL2_Pango — [Debian README/INSTALL](https://sources.debian.org/data/main/t/tuxpaint/1%3A0.9.28-sdl2-1/docs/en/html/INSTALL.html). Runs on Android, Linux etc. — [tuxpaint.org](https://tuxpaint.org/). A reviewer found the Android version "useless" on a small phone screen, fine on tablets — [LinuxReviews](https://linuxreviews.org/Tux_Paint). PM: no.
  - Design: bottom = the canvas (finger/stylus); top = big tool/stamp/brush browser and magic-effect previews, plus the saved gallery. That fixes exactly the small-screen complaint: tool chrome moves off the drawing surface. Hinge: tap a stamp on top, it "drops" onto the canvas below. Effort M.
- **libmypaint** (MyPaint brush engine) and **Tiled** (Qt map editor) — repos `libmypaint/libmypaint`, `mapeditor/tiled` — licence lookup hit the GitHub rate limit; [unverified: libmypaint ISC, Tiled GPL-2 app / BSD libtiled]. Reuse: libmypaint for a natural-media sketchbook; TMX format for a tile-map editor (top = full map overview, bottom = zoomed tile painting + tileset palette).
- **Aseprite** itself is no longer open source (source-available EULA) — [unverified; rate-limited lookup]; LibreSprite exists precisely as the GPL fork.

### Inferences
- GrafX2 is the quickest win (already ARM handheld proven, magnifier split is literally a two-view design).
- LibreSprite gives the "animator" pitch: preview animates on top while you draw frames below — a classic DS homebrew/Flipnote feel (but distinct from the already planned flipbook).
- A Tiled-format map editor would serve the Lua runtime and game makers.

### Gaps
- GrafX2's current licence/build status on GitLab not fetched.
- Whether LibreSprite's SDL2 backend works on KMSDRM without X11 (it may depend on window-manager features): not verified.

---

## Q3. Games with a natural second view (free code AND free data only)

### Takeaway
Strategy/sim and roguelikes give the strongest two-screen wins, and many are already in PortMaster on aarch64 with fully free data: OpenTTD (with OpenGFX), Freeciv, Battle for Wesnoth, Unciv, Widelands, Simutrans, Warzone 2100, Mindustry, Lix, and roguelikes Brogue, DCSS, Angband, Cataclysm DDA, Shattered Pixel Dungeon. Stardual Valley on the AYN Thor (inventory/backpack on the touchscreen, farm on top) is the clearest proof users love this split.

### Cited Findings
PortMaster presence for all rows below: [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json). Licence/activity: GitHub API on each repo URL.

**Strategy / sim** (top = map; bottom = minimap + build/command panels; hinge = drag a unit/building from the bottom palette onto the map)
- **OpenTTD** (C++, SDL2): [OpenTTD/OpenTTD](https://github.com/OpenTTD/OpenTTD) NOASSERTION [GPL-2, unverified], push 2026-11-30. PM: yes (`openttd.zip`, aarch64+x86_64). Free data via OpenGFX/OpenSFX/OpenMSX [unverified licences]. Design: top = world view; bottom = minimap you tap to jump + construction toolbar + vehicle list/timetable. Effort M (multi-viewport already exists in-game).
- **Freeciv** (C): [freeciv/freeciv](https://github.com/freeciv/freeciv) GPL-2.0, push 2026-11-29. PM: yes. Has an SDL2 client. Design: top = map; bottom = city screen / tech tree / unit orders. Effort M.
- **Battle for Wesnoth** (C++, SDL2): [wesnoth/wesnoth](https://github.com/wesnoth/wesnoth) GPL-2.0, push 2026-11-30. PM: yes (porters beniamino, bmdhacks, Cebion). Design: top = battlefield; bottom = selected unit card, attack prediction, recruit list, minimap. Effort M (sidebar already a separate panel in theme WML).
- **Unciv** (Civ V-like, Kotlin/libGDX): [yairm210/Unciv](https://github.com/yairm210/Unciv) MPL-2.0, push 2026-11-30. PM: yes (needs JDK 8 + Weston runtime). Effort L (libGDX + JVM, second window needs LWJGL3 multi-window).
- **Widelands** (C++, SDL2): [widelands/widelands](https://github.com/widelands/widelands) GPL-2.0, push 2026-11-30. PM: yes. Effort M.
- **Simutrans**: PM: yes (`simutrans.zip`). [licence Artistic-1.0, unverified]. Effort M.
- **Warzone 2100**: [Warzone2100/warzone2100](https://github.com/Warzone2100/warzone2100) GPL-3.0, push 2026-11-30. PM: yes (Weston runtime). Effort M-L.
- **Mindustry** (Java): [Anuken/Mindustry](https://github.com/Anuken/Mindustry) GPL-3.0, push 2026-11-18, 30,022 stars. PM: yes (JRE 17). Design: top = factory; bottom = block palette + schematics + core resources. Effort L (JVM).
- **LinCity-NG** (city builder, C++): [lincity-ng/lincity-ng](https://github.com/lincity-ng/lincity-ng) GPL-2.0, push 2026-10-05. PM: no. Design: top = city; bottom = zoning palette + stats graphs. Effort M.
- **Micropolis** (open-sourced SimCity, C): [SimHacker/micropolis](https://github.com/SimHacker/micropolis) (licence field None; [GPL-3 with "Micropolis" name restrictions, unverified]), push 2026-11-10. Effort M-L.
- Excluded because they need non-free original data: OpenRCT2, OpenXcom, fheroes2, VCMI, CorsixTH, DevilutionX, Augustus (all in PM but require the commercial game files) — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json) lists them; data requirement is from my knowledge [unverified per port].

**Roguelikes** (top = dungeon; bottom = inventory grid, message log, character sheet, touch-targeted spell/throw; hinge = drag an item from the bottom bag onto a monster/tile above)
- **Brogue CE** (C, SDL2): [tmewett/BrogueCE](https://github.com/tmewett/BrogueCE) AGPL-3.0, push 2026-11-29. PM: yes (`brogue.zip`). Effort S-M (Brogue's sidebar + message log are already separate regions).
- **Dungeon Crawl Stone Soup** (C++, SDL2 tiles): [crawl/crawl](https://github.com/crawl/crawl) NOASSERTION [GPL-2+, unverified], push 2026-11-29. PM: yes. Tiles UI already has minimap + inventory panels. Effort M.
- **Angband**: PM: yes. [GPL-2 / Angband licence, unverified]. Effort M.
- **Cataclysm: Dark Days Ahead**: [CleverRaven/Cataclysm-DDA](https://github.com/CleverRaven/Cataclysm-DDA) NOASSERTION [CC BY-SA 3.0, unverified], push 2026-11-30. PM: yes. Its biggest handheld pain is menu density — exactly what a bottom touch list solves. Effort M-L.
- **Shattered Pixel Dungeon** (Java/libGDX): [00-Evan/shattered-pixel-dungeon](https://github.com/00-Evan/shattered-pixel-dungeon) GPL-3.0 (code; assets included in repo), push 2026-11-25. PM: yes (JRE 17 + Weston). Effort L.

**Space / RPG**
- **Endless Sky** (C++, SDL2 + OpenGL): [endless-sky/endless-sky](https://github.com/endless-sky/endless-sky) GPL-3.0, push 2026-11-29. PM: no. Design: top = flight; bottom = radar/galaxy map, trading/outfitter screens, comms. Effort M.
- **Naev** (C, SDL): [naev/naev](https://github.com/naev/naev) NOASSERTION [GPL-3, unverified], push 2026-11-30. PM: no. Same design. Effort M.

**Card / board** (top = shared table; bottom = your private hand; hinge = flick a card up to play it)
- **PySolFC** (1,000+ solitaire games, Python): [shlomif/PySolFC](https://github.com/shlomif/PySolFC) GPL-3.0, push 2026-11-29. PM: no. Design: top = tableau + foundations; bottom = stock/waste, hints, and a zoomed touch region for the column under the cursor. Effort L (Tk/Kivy UI → reuse rule engine). Solitaire is single-player, so the "hand" idea is weaker than for multiplayer games.
- Card games already on PM: `cardswithpersonalities.zip`, `dungeondeck.zip` (licences not checked) — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json).
- Pioneers (Settlers of Catan clone, GTK) — GitHub path not found; licence/status [unverified]. Concept fits perfectly (board above, resource hand + trade below, pass-and-play or Wi-Fi).

**Puzzle**
- **Lix** (Lemmings-like, D language, Allegro 5): PM: yes (`lix.zip`). Design: top = level; bottom = skill palette + overview minimap. Effort M.
- **PuzzleScript** (MIT, JS engine with a large library of community games): [increpare/PuzzleScript](https://github.com/increpare/PuzzleScript) MIT, push 2026-11-09; PM: yes as `puzzlescriptpm.zip`. Per-game licences vary [unverified]. Design: top = puzzle, bottom = level select / undo history / rules text. (Overlaps the planned puzzle pack — reuse candidate.)

**Rhythm** (top = note highway; bottom = touch drums/lanes)
- **ITGmania** (StepMania fork): [itgmania/itgmania](https://github.com/itgmania/itgmania) GPL-3.0, push 2026-11-29. **Etterna**: [etternagame/etterna](https://github.com/etternagame/etterna) MIT, push 2026-11-13. **OpenTaiko** (Taiko-style, C#): [0auBSQ/OpenTaiko](https://github.com/0auBSQ/OpenTaiko) MIT, push 2026-11-29. PM: none of these by name; PM does have rhythm games Beat2x, Beatblock, Voidbeat, Friday Night Funkin — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json). Design for a Taiko-style app: top = scrolling notes, bottom = drum face (centre = don, rim = ka) + rumble on hit. Song charts must be free/CC; most StepMania/Taiko simfiles use copyrighted music (gap).

**Interactive fiction / visual novels** (top = text and picture; bottom = word picker / verb buttons / on-screen keyboard / choices)
- **Frotz** (Z-machine): [DavidGriffith/frotz](https://github.com/DavidGriffith/frotz) GPL-2.0, last push 2018 (GitHub mirror stale; main dev moved to GitLab [unverified]). **Gargoyle** (multi-format IF): [garglk/garglk](https://github.com/garglk/garglk) NOASSERTION, push 2026-11-29. Effort M. Many IF games are freely redistributable [per-game, unverified].
- **VNDS Novel Reader (LÖVE)** in PM (`vnds-love.zip`) — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json). VNDS is the original DS visual novel format, i.e. DS-native two-screen precedent.

**Word / kids**
- **Tux Typing** (falling-word typing game, C, SDL): [tux4kids/tuxtype](https://github.com/tux4kids/tuxtype) GPL-2.0, push 2026-08-22. Design: top = falling words; bottom = touch keyboard (teaches touch-typing on a real layout). Effort S-M.
- **TuxMath**: [tux4kids/tuxmath](https://github.com/tux4kids/tuxmath) NOASSERTION [GPL, unverified], push 2026-08-19. Top = comets, bottom = number pad. Effort S-M.
- **GCompris** (100+ kids' activities, Qt/QML): [gcompris/GCompris-qt](https://github.com/gcompris/GCompris-qt) push 2026-11-27 (licence field None; [GPL-3 code, mostly free assets, unverified]). Qt Quick can run without X11 via eglfs (see Q4). Effort L.
- Word games in PM: `wordlesdl.zip`, `wordscoop.zip`, `wordswithfreds.zip` — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json).

**Proof users want this split**
- Stardual Valley gives Stardew Valley a touch backpack (select/move/sort/eat items), drag-and-drop equipment, L/R to switch rows, optional HUD move to the second screen, drawn with the game's own assets; tested on the AYN Thor — [games.gg](https://games.gg/news/stardew-valley-gets-dual-display-support-for-ayn-thor/), [Retro Dodo](https://retrododo.com/stardew-valley-gets-dual-screen-handheld-support-for-ayn-thor-more/).

### Inferences
- The strongest "two-screen clearly beats the original" games: Brogue/DCSS/CDDA (inventory and log off the map), OpenTTD/Wesnoth/Freeciv (map + panels), Tux Typing/TuxMath (keyboard/numpad below), Taiko-style rhythm (drum face below). These are mostly C/C++ SDL2 and already proven on ARM handhelds via PortMaster.
- JVM/libGDX titles (Mindustry, Shattered PD, Unciv) run under PortMaster but a second window is a larger job; treat them as "launch single-screen via PortMaster, second screen = our companion HUD" rather than native rewrites.
- Our existing "companion" system (play/src/companion) is the natural model: we could add companion panels for PortMaster ports that expose state files, but native SDL2 patches give true touch interaction.

### Gaps
- Data licences for OpenGFX/OpenSFX/OpenMSX, Simutrans pak64, Angband, Naev assets not re-verified.
- Rhythm: no source found for a sizeable library of freely licensed Taiko/StepMania charts with free music.
- Pioneers repo location/status not found.

---

## Q4. Engines with (or easy to extend to) two-screen support

### Takeaway
None of the popular engines does "two KMS panels" out of the box. LÖVE and TIC-80 are SDL2-based and the easiest to extend (open a second SDL window per KMS display); Ren'Py also sits on SDL2 (pygame_sdl2). Godot 4 has real multi-window, but only on X11/XWayland/Windows/macOS; PortMaster runs Godot through FRT (Godot 3) and Weston/Godot 4 runtimes, so on our KMS stack Godot needs either a Weston session or an engine-side display server. Qt has a native KMS path (eglfs_kms) with multi-screen virtual desktop, which opens the door to Qt apps (GCompris, Stellarium) without X11.

### Cited Findings
- **LÖVE**: [love2d/love](https://github.com/love2d/love) push 2026-11-30, licence NOASSERTION [zlib, unverified]. By default limited to one window — [itch.io comment](https://itch.io/post/3369826); LÖVE forum notes people build fake windowing inside one window — [LÖVE forum](https://www.love2d.org/forums/viewtopic.php?p=202606). The 12.0 notes I could see show no multi-window API — [LÖVE wiki 12.0](https://www.love2d.org/wiki/12.0) (partial read). PM ships LÖVE games and a LÖVE-based VNDS reader — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json).
  - Path: patch LÖVE (it is SDL2) so `love.window` can open a second window on display 2, or expose a `love.graphics.setScreen("bottom")` that renders to the second KMS output via our app kit. That would give a whole ecosystem of Lua devs a DS-style target, and pairs with our planned Lua runtime.
- **TIC-80** (fantasy console, C, SDL2): [nesbox/TIC-80](https://github.com/nesbox/TIC-80) MIT, push 2026-11-29, 6,212 stars. Not found in PM by name. Design: top = 240x136 game; bottom = live touch gamepad / cart manual / built-in editors (code, sprite, map, sfx, music) — TIC-80's editors become usable with a stylus while the game runs above. Effort S-M.
- **WASM-4** (fantasy console, 160x160): [aduros/wasm4](https://github.com/aduros/wasm4) ISC, push 2026-11-17. Native runtime is C (wasm3/WAMR) [unverified]. Design: top = game, bottom = cart browser/manual/save states. Effort S.
- **Ren'Py**: [renpy/renpy](https://github.com/renpy/renpy) push 2026-11-30 (licence field None; [MIT for most code, LGPL parts, unverified]). PM has `renpy_8.3.4` and `renpy_8.1.3` runtimes (9 ports) — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json). Design: top = scene + sprites; bottom = text box, choices as big touch buttons, history/backlog. Effort M (screen-language patch; uses pygame_sdl2).
- **Godot**: [godotengine/godot](https://github.com/godotengine/godot) MIT. Multiple windows require disabling embedded subwindows, and spawning windows is supported only on Windows, macOS and Linux X11/XWayland, not native Wayland — [Godot docs "Creating applications"](https://docs.godotengine.org/en/stable/tutorials/ui/creating_applications.html), [Multiple-Windows tutorial](https://github.com/geegaz/Multiple-Windows-tutorial). PM runtimes: FRT 2.1–4.0.4 (Godot over KMS/fbdev) used by ~140 ports, `godot_4.x` runtimes (4.2.2–4.7.1) used by ~40, `weston_pkg_0.2` by ~90 — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json) (counts from runtime field). Effort L for true two-screen Godot (needs a KMS display server with two outputs, or Weston with two outputs + XWayland).
- **raylib**: [raysan5/raylib](https://github.com/raysan5/raylib) zlib, push 2026-11-29 — has a DRM platform [single display, unverified].
- **Pyxel** (retro engine): PM ships `pyxel_2.x` runtimes (≈15 ports) — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json).
- **Solarus** (Zelda-like engine, `solarus-1.6.5` runtime, 3 ports in PM) — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json). Natural top = game / bottom = map + inventory.
- **Qt on KMS**: eglfs forms a virtual desktop across screens by default; `QT_QPA_EGLFS_KMS_CONFIG` JSON can position outputs, including `"virtualDesktopLayout": "vertical"` (stacked — like a DS) — [Qt blog, multiple displays on embedded Linux](https://www.qt.io/blog/2016/09/19/qt-graphics-with-multiple-displays-on-embedded-linux); [Qt for Embedded Linux docs](https://doc.qt.io/qt-6/embedded-linux.html). Known problem: QWidget multi-screen on EGLFS misbehaved on Pi 4 with Qt 6.5.3 — [QTBUG-119308](https://bugreports.qt.io/browse/QTBUG-119308). PortMaster already has a `qt6-eglfs-6.6.3` runtime (used by Dust Racing 2D) — [PortMaster ports.json](https://github.com/PortsMaster/PortMaster-Info/blob/main/ports.json).

### Inferences
- Highest leverage: a two-screen patch to **LÖVE** and **TIC-80** (both SDL2, small, permissive). Every game/tool made for them then becomes a potential two-screen title, and it complements the coming Lua runtime (LÖVE is Lua too).
- Qt eglfs with a vertical virtual desktop is the realistic way to bring QML apps (GCompris, possibly Stellarium) without X11/Wayland — the premise "Qt apps are hard" is softer than assumed, at least for Qt Quick.
- Godot is the weakest two-screen target on our stack.

### Gaps
- Could not confirm LÖVE 12's final window API from a full changelog read.
- WASM-4 native runtime internals and raylib DRM multi-display not verified.

---

## Q5. Learning / utility

### Takeaway
The best learning apps here are mostly "engine + our UI": Stellarium/Celestia engines for a planetarium, Anki's Rust core + FSRS for flashcards, Zinnia + KanjiVG for handwriting, Verovio for engraved sheet music, FluidSynth for ear training. Tesseract is OCR for printed text, not handwriting — Zinnia (or an online-stroke recogniser) is the right tool for the touch panel.

### Cited Findings
- **Stellarium** (planetarium, C++/Qt): [Stellarium/stellarium](https://github.com/Stellarium/stellarium) GPL-2.0, push 2026-11-30, 10,216 stars. **Stellarium Web Engine** (C core, WebGL/Emscripten): [Stellarium/stellarium-web-engine](https://github.com/Stellarium/stellarium-web-engine) push 2026-11-05 (licence field None; [AGPL-3, unverified]). **Celestia** (3D space sim, C++): [CelestiaProject/Celestia](https://github.com/CelestiaProject/Celestia) GPL-2.0, push 2026-11-30.
  - Design: top = sky (or Celestia's 3D view); bottom = touch dial for date/time scrubbing, object search, info card for the tapped star, compass-style "point the device" mode if a gyro is present. Hinge: tap a planet in the bottom list → sky above slews to it. Effort L (Stellarium via Qt eglfs, or Celestia core with our GL view).
- **Anki** (Rust core + Python/Qt desktop): [ankitects/anki](https://github.com/ankitects/anki) NOASSERTION [AGPL-3, unverified], push 2026-11-30, 33,131 stars. **FSRS** scheduler: [open-spaced-repetition/fsrs-rs](https://github.com/open-spaced-repetition/fsrs-rs) BSD-3-Clause, push 2026-11-30. Design: top = card front/back; bottom = write the answer (handwriting or keyboard), Again/Hard/Good/Easy as big buttons, stroke check against KanjiVG. Effort M using `rslib` to read .apkg/collections.
- **Zinnia** (online handwriting recogniser, C++): [taku910/zinnia](https://github.com/taku910/zinnia) last push 2022-12-15 (licence field None; [BSD-3, unverified]). **KanjiVG** (stroke-order SVG data): [KanjiVG/kanjivg](https://github.com/KanjiVG/kanjivg) push 2026-11-28 (NOASSERTION; [CC BY-SA 3.0, unverified]). **Tesseract**: [tesseract-ocr/tesseract](https://github.com/tesseract-ocr/tesseract) Apache-2.0 — an OCR engine for images of text [handwriting support weak, unverified].
  - Design for a handwriting/kanji trainer: top = character large with animated stroke order; bottom = writing pad scoring each stroke. Also a system-wide handwriting text input for our keyboard. Effort M.
- **Verovio** (MEI/MusicXML/ABC/Humdrum → SVG engraving, C++): [rism-digital/verovio](https://github.com/rism-digital/verovio) LGPL-3.0, push 2026-11-30. Design for sheet music: top = current page/system; bottom = next system preview + transport + tap-to-turn (or mic-based page turn), metronome. Free scores: Mutopia, OpenScore, IMSLP public-domain [licences per collection, unverified]. Effort M.
- **Ear training**: GNU Solfege (GTK) and LenMus (wxWidgets) — GitHub lookups rate-limited, licences [GPL-3, unverified]. Reuse exercise definitions; sound via FluidSynth ([LGPL-2.1](https://github.com/FluidSynth/fluidsynth)). Design: top = staff/question; bottom = piano/interval buttons; the mic can grade sung pitch.
- **Typing**: Tux Typing (above). 
- **Graphing / maths**: no strong SDL candidate found; [unverified] Giac/Xcas (GPL-3 CAS) could back a graphing app (top = graph, bottom = expression keypad + trace slider). The planned calculator could reuse it.

### Inferences
- A flashcard app with Anki import + handwriting answers is unique on handhelds (AnkiDroid exists on Android, nothing native on Linux CFW that I found).
- A sheet-music reader with hands-free page turn is a classic tablet use that a clamshell does better (two systems visible at once).

### Gaps
- Zinnia trained models (zinnia-tomoe) licence and Latin-script recognition quality not verified.
- No research done on star catalogue licences (HYG, Gaia subsets) for redistribution.
- No graphing project with an SDL front end found.

---

## Q6. How existing dual-screen devices use the second screen; what users wish for

### Takeaway
On Android (AYN Thor, AYANEO Pocket DS, Retroid Dual) the second screen is treated as an external display and is used mainly by emulators (DS/3DS/Wii U), dual-screen launchers, and a new wave of "companion" tools (EmuLnk, Stardual Valley, guides on the other screen). On Windows (AYANEO Flip DS) it is a system panel (stats, quick actions, keyboard) plus "move any window there". Under Linux (Anbernic's own OS, ROCKNIX) it is almost only DS emulation, brightness, swapping, and artwork for single-screen systems. Native apps designed for two screens are essentially absent — this is the gap.

### Cited Findings
- Android dual-screen handhelds see the second panel as an external display; the Thor treats the top as primary, the Pocket DS and Retroid Dual treat the bottom as primary — [Retro Game Corps guide](https://retrogamecorps.com/2025/10/27/dual-screen-android-handheld-guide/).
- Apps named there: dual-screen launchers Cocoon, Console Launcher beta, iiSU DS (alpha), ES-DE companion app; DS Keyboard; Pixel Guide (offline game guide on one screen while playing on the other); PPSSPP experimental fork that shows a zoomed region (e.g. a minimap) on the second screen; Cemu fork with a pad on the external screen — [Retro Game Corps guide](https://retrogamecorps.com/2025/10/27/dual-screen-android-handheld-guide/).
- User complaints there: missing screen-layout settings, games landing on one screen when launched from a frontend, uneven screen sizes in custom layouts — [Retro Game Corps guide](https://retrogamecorps.com/2025/10/27/dual-screen-android-handheld-guide/).
- Thor bottom screen: 3.92" AMOLED 1080x1240; reviewers say its touch "still feels a bit like a work in progress" — search summary of [Android Authority](https://www.androidauthority.com/ayn-thor-screen-size-3589297) / [Geeky Gadgets](https://www.geeky-gadgets.com/ayn-thor-dual-screen-handheld-review/) (not opened directly).
- **EmuLnk**: "a live second screen system for emulators" (RetroArch, Dolphin, PPSSPP, melonDS, Azahar), showing e.g. map location or custom HUDs on the second screen — [retrohandhelds.gg](https://retrohandhelds.gg/emulnk-makes-dual-screen-handhelds-finally-make-sense/), [Time Extension](https://www.timeextension.com/news/2026/03/emulnk-turns-your-emulators-into-a-nintendo-ds-style-experience).
- **GBA SP** emulator adds second-screen features to 51 GBA games; the second screen can show YouTube, a browser or manuals; tested mainly on the RG DS Plus — search summary of [Notebookcheck](https://notebookcheck.net/GBA-games-get-Nintendo-DS-upgrade-with-new-emulator.1449741.0.html) / [Retro Dodo](https://retrododo.com/gba-ds-emulator-turns-game-boy-advance-titles-into-dual-screen-games/) (not opened directly).
- NitroDeck (DS-style Android launcher) getting a dual-screen update, shown running on the RG DS — [Android Authority](https://androidauthority.com/nitrodeck-dual-screen-update-3715691).
- **AYANEO Flip DS (Windows)**: bottom 3.5" touch screen is a second monitor; AYASpace shows quick actions (launch, mute, screenshot), CPU/GPU/RAM/fan stats, an on-screen keyboard, a dedicated dual-screen key, and "smart dual-screen" to assign an app (e.g. Citra) to the lower display — search summary of [Steam Deck HQ review](https://steamdeckhq.com/news/ayaneo-flip-ds-review/), [Time Extension](https://www.timeextension.com/news/2024/01/ayaneo-ceo-explains-how-the-ds-style-flip-ds-will-work) (not opened directly).
- **Anbernic's Linux for the RG DS**: separate brightness per panel, swapping screens, better DS sync, and "system artwork and console graphics can now appear on the secondary screen" for single-screen systems; no other second-screen apps mentioned — [Steam Deck HQ](https://steamdeckhq.com/news/anbernic-releases-linux-for-the-rg-ds/).
- **ROCKNIX** on RG DS: per-display brightness and improved dual-screen functionality, mainly for DS emulation — search summary of [Android Authority](https://www.androidauthority.com/anbernic-rg-ds-linux-official-3667912/) and [Geeky Gadgets](https://www.geeky-gadgets.com/anbernic-rg-ds-review-2026/) (press, not ROCKNIX release notes). Thor and Pocket DS can run ROCKNIX; no detail on its second-screen behaviour found — [Retro Game Corps guide](https://retrogamecorps.com/2025/10/27/dual-screen-android-handheld-guide/).
- A reviewer notes you can "pop open GameFAQs" on the RG DS second screen (Android) — search summary of [Android Authority review](https://www.androidauthority.com/anbernic-rg-ds-review-3623951/).

### Inferences
- What users reach for is "game on one screen, information/controls on the other": maps, inventories, guides, stats, keyboards. EmuLnk, Stardual Valley and GBA SP all appeared in 2026, which shows demand but also that it is being bolted on after the fact.
- No Linux CFW I found ships native two-screen apps beyond emulation; RG DS Core's app kit + native ports (trackers, roguelikes, strategy, Tux Paint/Typing, flashcards) would be distinctive.
- Recurring pain points to avoid: unclear which screen gets what, launch-path differences, and bottom touch that feels unfinished — the kit should own screen assignment so apps never get it wrong.

### Gaps
- No Reddit threads were retrieved (search returned press only), so first-hand user wish lists are thin.
- No source on how BananaOS uses the second screen.
- Stardual Valley's developer/download page and licence not found (it is not open source as far as the articles show).

---

## Quick shortlist (for the writer; ordering is my inference, effort S/M/L defined above)

| # | Project | Licence (code) | Stack | On ARM handhelds | Effort | Top / bottom |
|---|---|---|---|---|---|---|
| 1 | LittleGPTracker | GPL-3 (GameBrew) | C++ SDL | PM yes | S-M | song/phrase / pads + instrument |
| 2 | Furnace | GPL-2+ (unverified) | C++ SDL2 ImGui | no | M | patterns + scopes / FM + wave draw |
| 3 | pt2-clone | BSD-3 | C SDL2 | no | S-M | pattern / sampler + mic |
| 4 | Schism Tracker | GPL-2 | C SDL | no | S-M | pattern / samples + keys |
| 5 | MilkyTracker | GPL-3 (unverified) | C++ SDL2 | no | M | pattern / sample + envelopes |
| 6 | Orca-c + FluidSynth | MIT / LGPL-2.1 | C | no | M | grid / operator palette |
| 7 | Hydrogen core | GPL-2 | C++ | no | L | song grid / 4x4 pads |
| 8 | Dexed engine | GPL-3 | C++ | no | L | algorithm + envelopes / keys + XY |
| 9 | GrafX2 | GPL-2 (unverified) | C SDL2 | PM yes | S-M | full image / magnified canvas |
| 10 | LibreSprite | GPL-2 | C++ SDL2 | no | M | animation preview / frame canvas |
| 11 | Tux Paint | GPL-2+ | C SDL2 | Android | M | stamps + gallery / canvas |
| 12 | Brogue CE | AGPL-3 | C SDL2 | PM yes | S-M | dungeon / bag + log |
| 13 | DCSS | GPL-2+ (unverified) | C++ SDL2 | PM yes | M | dungeon / inventory + minimap |
| 14 | Cataclysm DDA | CC BY-SA 3 (unverified) | C++ SDL2 | PM yes | M-L | map / menus |
| 15 | Angband | GPL-2 (unverified) | C | PM yes | M | dungeon / inventory |
| 16 | OpenTTD | GPL-2 (unverified) | C++ SDL2 | PM yes | M | world / minimap + build |
| 17 | Wesnoth | GPL-2 | C++ SDL2 | PM yes | M | battlefield / unit + recruit |
| 18 | Freeciv | GPL-2 | C SDL2 client | PM yes | M | map / city + tech |
| 19 | Widelands | GPL-2 | C++ SDL2 | PM yes | M | map / economy |
| 20 | LinCity-NG | GPL-2 | C++ | no | M | city / zoning + graphs |
| 21 | Endless Sky | GPL-3 | C++ SDL2 GL | no | M | flight / radar + trade |
| 22 | Mindustry | GPL-3 | Java | PM yes (JRE) | L | factory / blocks |
| 23 | Lix | (unverified) | D Allegro5 | PM yes | M | level / skills + overview |
| 24 | Tux Typing | GPL-2 | C SDL | no | S-M | falling words / keyboard |
| 25 | TuxMath | GPL (unverified) | C SDL | no | S-M | comets / numpad |
| 26 | GCompris | GPL-3 (unverified) | Qt QML | no | L (eglfs) | activity / answer pad |
| 27 | Taiko-style app (OpenTaiko ref.) | MIT | C# | no | L | notes / drum face |
| 28 | Frotz / Gargoyle | GPL-2 / ? | C | no | M | story / verbs + keyboard |
| 29 | LÖVE two-screen patch | zlib (unverified) | C++ SDL2 | PM yes | M | per-game |
| 30 | TIC-80 | MIT | C SDL2 | no | S-M | game / editors or pad |
| 31 | Ren'Py | MIT (unverified) | Python SDL2 | PM runtime | M | scene / text + choices |
| 32 | Stellarium / Celestia | GPL-2 | C++ Qt / C++ | no | L | sky / time dial + info |
| 33 | Anki rslib + FSRS | AGPL-3 (unv.) / BSD-3 | Rust | no | M | card / handwriting answer |
| 34 | Zinnia + KanjiVG | BSD (unv.) / CC BY-SA (unv.) | C++ / data | no | M | stroke anim / writing pad |
| 35 | Verovio | LGPL-3 | C++ | no | M | page / next system + turn |
