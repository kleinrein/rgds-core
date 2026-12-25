# Nintendo 3DS

For a regular 3DS game, put the ROM in `roms/3ds/`. For a game you compiled with Pocket Native,
[copy the kit output](#where-builds-go) to the same folder. Launch either from the 3DS shelf.
Updates, extra content and mods for a game [go on the card too](#updates-extra-content-and-mods).

[Engines](#engines) · [Tanuki3DS](#tanuki3ds) · [Updates and mods](#updates-extra-content-and-mods) · [Performance](#performance) · [Pocket Native](#pocket-native) ·
[Vulkan](#vulkan) · [Open work](#open-work)

## Engines

| | Tanuki3DS | Pocket Native |
| --- | --- | --- |
| Kind | Emulator with a JIT | Games recompiled ahead of time to ARM64 |
| Source | [Tanuki3DS-rgds](https://github.com/kleinrein/Tanuki3DS-rgds), branch `rgds`, GPL-3.0 | [Pocket Native 0.7.1](https://github.com/whovian64/pocket-native/releases/tag/v0.7.1) with RG DS menu support, MIT, Rust |
| In the OS image | Always (a build without it must pass `--no-3ds`) | Only when staged |
| RG DS checkpoints | Yes | No |
| Used for | Every game without a build | A game with a build, unless set otherwise |

Under **Game options → 3DS engine**, **Default** uses Pocket Native when both the engine and a matching
build are available. Otherwise it uses Tanuki3DS. You can also choose either engine for an individual game.

**Each engine has its own saves.** If you already have progress in Tanuki3DS, select **Tanuki3DS** to keep
playing that save after adding a build. See [save locations](SAVES.md#locations).

## Tanuki3DS

Upstream [Tanuki3DS](https://github.com/burhanr13/Tanuki3DS) commit `879a1e7`, SDL 3.2.24 and a patched Mesa 25.2.8.
Internals, the `SPIKE_*` switches and per-game fixes are in [tools/tanuki3ds/README.md](../tools/tanuki3ds/README.md).

### Where it lives

| Path | Content |
| --- | --- |
| `/usr/share/rgds/engines/tanuki3ds` | The engine in the OS image, read-only |
| `/data/rgds/engines/tanuki3ds` | A development copy, used first; delete it to go back |
| `userdata/emulators/rgds-play/3ds` | Saves, settings, and `.local/share/Tanuki3DS/` |
| `.local/share/Tanuki3DS/logs`, `crashes.log` | The newest 30 run logs, and crash addresses |
| `/data/rgds/cache/mesa-spike` | Mesa's shader cache |
| `/data/rgds/cache/3ds-content.tsv` | What each `.cia` on the card is; safe to delete |

The engine folder holds two optional files. `features` lists what the build can do; without a line for it, the
menus leave a feature out. `cheats.db` is the [built-in cheat list](CHEATS.md#nintendo-3ds).

### Homebrew with SD card files

Use Tanuki3DS's virtual SD card as the SD card root when installing 3DS homebrew. On the RGDS games partition, the
owner's virtual SD card is `rgds/userdata/emulators/rgds-play/3ds/.local/share/Tanuki3DS/3ds/sdmc/`. For another
profile, insert `profiles/<id>/` after `userdata/`. Create the folders if needed. On macOS, press **Command-Shift-.**
in Finder to show `.local`.

For Emerald 3DS, point the builder at `sdmc/` or merge the generated `3ds/` folder into it. Use the builder from the
same release as the game. [Emerald 3DS installation guide](https://github.com/ZallaxDev/emerald-3ds/blob/main/docs/INSTALLATION.md)

```text
sdmc/
└── 3ds/
    └── emerald3ds/
        ├── Emerald3DS.3dsx
        └── emerald3ds.pak
```

Tanuki3DS creates the `sdmc/3ds/dspfirm.cdc` placeholder for emulated audio when it starts.

With **Settings → Library → Systems → All systems** enabled, the Nintendo 3DS shelf lists `.3dsx` files in this
`sdmc/3ds/` folder alongside games in `roms/3ds/`. If you already have a launcher copy in `roms/3ds/`, you can remove
that copy after confirming the new entry works.

### Build

In the Lima VM (`rgds-image`), under `~/3ds-spike`. `limactl copy` keeps Mac file times, so touch copied files or
`make` keeps old objects.

```bash
sh build-tanuki.sh    # SDL3 and the fork's rgds branch (TANUKI_REF=<ref>, TANUKI_KEEP=1 builds the clone as is)
sh build-mesa.sh      # patched Mesa, without LLVM
sh bundle-tanuki.sh   # tanuki-bundle.tar
```

1. Install the build in `/data/rgds/engines/tanuki3ds` and play it.
2. Run `tools/tanuki3ds/state-check.sh` against the previous engine, then `state-diff.py`.
3. `tools/tanuki3ds/stage_engine.py HOST` (or `--from FOLDER|bundle.tar`) fills `build/engines/tanuki3ds` with an
   `engine.json`. `own_os_build.py` puts exactly those files in the image, and `own_os_release.py` refuses an image
   without them.

The image must stay under the 512 MiB update limit of 0.9.0 handhelds, hence the LLVM-free Mesa (45 MB engine).

### Features

- Save states (about 20 MB) are stored field by field, so they survive engine updates. Rules are at the top of
  `src/savestate.c`; format 1 states are kept as `<state>.refused-1`.
- The shared game menu through `src/rgds_bridge.c`, with auto save and load.
- Graphics → 3D resolution offers [Automatic](#automatic-resolution), 1×, 1.25×, 1.5×, 1.75×, 2×, 2.25×, 2.5×, 2.75× and 3×. With the matching launcher,
  runtime and Tanuki engine, Apply changes the running game and saves the choice per title.
  The emulator keeps the current resolution when loading a checkpoint saved at another scale.
  Integer saves use format 2. Fractional saves use format 3 and require an updated engine.
- Circle Pad Pro and C-Stick use the right stick. L2/R2 default to ZL/ZR.
- "Preparing graphics" card while the first shaders build. A new Mesa empties the shader cache once.
- [Cheats](CHEATS.md#nintendo-3ds) from a built-in list or your own file.
- There is no rewind for 3DS games: one moment is up to 128 MB.

### Updates, extra content and mods

**New, not tried on a handheld yet**, and not with a real update or extra content file either.

Nothing is installed. Put the files on the card and the game finds them. They are read where they lie and never
changed. **Game options → Updates & mods** lists what a game has and switches each part on or off.

| What | File | When it arrives |
| --- | --- | --- |
| Game update | A decrypted `.cia` | On |
| Extra content (DLC) | A decrypted `.cia` | On |
| Mod | A folder | Off |

**From a phone:** choose **Add files** on that page and scan the code. Send `.cia` files as they are and a mod as a
`.zip`. A `.txt` sent here becomes your own [cheat codes](CHEATS.md#nintendo-3ds) for the game.

**By hand:** a `.cia` can lie anywhere in `roms/3ds/`, up to five folders deep, under any name. A mod needs its own
folder, named after the title ID or after the ROM without its extension:

```text
roms/3ds/
├── Mario Kart 7.3ds
├── updates/
│   └── anything.cia
└── mods/
    ├── 0004000000030700/
    │   └── HD Textures/
    │       └── romfs/
    └── Mario Kart 7/
        └── Another mod/
            └── code.ips
```

- A mod folder holds at least one of `romfs/`, `code.ips`, `code.bps`, `code.bin` and `exheader.bin`, directly or
  under `exefs/`. A folder in Luma's layout (`luma/titles/<title ID>/`) works too. Luma plugins and replaced code
  modules (CRO) do not.
- The newest update is used. The number inside the file is not the version the game shows, so the menu shows none.
- Up to 32 mods per game.
- A file that can't be used stays in the list with the reason. An encrypted file has to be decrypted on your own 3DS.
- A game can be a `.cia` as well. Put it in `roms/3ds/`; elsewhere a `.cia` is taken for DSiWare.
- Pocket Native ignores all of this.

**Your saves.** In-game saves stay where they are, with or without the files. A save made with an update may not work
without it: that is up to the game. A save point only fits the files it was made with. When they have changed, the
start asks:

- **Continue as it was** uses the files from that time once more.
- **Start with the new files** begins at the title screen. Load your in-game save there.

See [Save points and other files](SAVES.md#save-points-and-other-files) for what is kept. If a game stops at once with
an update or mod on, the next start offers **Start without updates and mods**.

### Automatic resolution

This is the default for every game without a choice of its own.

**Automatic** starts at 2× and lowers the 3D resolution one step when the game loses pictures because the graphics
processor is full. It goes up again when there is room. The steps are 1×, 1.5×, 2×, 2.5× and 3× on both handhelds.
Battery saver stops at 1.5×.

- **The first time you play a game** it also goes up while you play, one step after every 10 seconds without a lost
  picture. You may see the picture get sharper. This ends with the first step down.
- **After that** it only goes up while the menu is open or the picture stands still, and waits longer each time.
- The next start begins where the last one ended, once you have played for a minute. A run in Battery saver does not
  hold later ones at 1.5×.
- Choosing a number turns it off.

It does nothing while you fast-forward or play together, and nothing at all when the graphics processor does not
report how busy it is. 2D pictures do not change.

### Two-player local wireless preview

Both handhelds need the matching launcher, runtime and Tanuki engine. In
**Nearby**, pick a friend, tap **Play** and choose the game. Accept the
invitation on the second handheld. This uses the [DS direct link](NETWORK.md#the-direct-link)
for one launch and hides checkpoints until you quit. Normal in-game saves
still work. Starting a game from the library keeps wireless off.

The list holds every 3DS game of yours that has local play. Games that have not been
played this way on your handheld say **Not tried yet** until you have been connected for
a minute. **Offering every game is new and has not been tried between two handhelds.** These three were tested:

| Game | In the game | Verified so far |
| --- | --- | --- |
| Mario Kart 7 (`0004000000030700`) | Both choose **Local Multiplayer**. One creates a group and the other selects it. | Both players joined a Download Play group, chose karts and drove in the same race. Captures show seventh and eighth place on lap one. |
| New Super Mario Bros. 2 (`000400000007AF00`) | Both choose **Co-op Play**. Choose Mario on one system and Luigi on the other. Select Mario from Luigi’s list. | Mario and Luigi reached World 1-1. Both screens showed live movement and the shared life count changing. |
| Super Smash Bros. (`00040000000EE000`) | Both choose **Smash**, then **Group**. One creates a group and the other joins it. | A full two-minute match ran in step to the results screen, with the same winner on both sides. |

**Mario Kart 7 between two handhelds, 22 December 2026.** An RG DS and an RG DS
Plus raced each other at 2×, each with its own copy. Standings and items
matched. The RG DS averaged 57.8 fps and the Plus 59.4, with dips to 41 and 46
while the race loaded. Turning one off mid-race gave the game's own
communication error and returned the other to the menu. This used a diagnostic
build over the home Wi-Fi with temporary addresses, so the Nearby invitation
and the direct link have not been tried with a 3DS game.

Smash and New Super Mario Bros. 2 were only checked as two emulator processes
on one RG DS over loopback at 1×. Smash averaged 58.6 fps on both sides there.
Avoid running two 2× copies on one handheld: Mario Kart 7 stalled in the
Panfrost GPU driver that way.

Both players need their own copy of the game, from the same region. The
Japanese, American and European IDs are accepted, but only the European ones
have been played. Mario Kart 7 uses its Download Play lobby with a copy on each
side. There is no game transfer or standalone child launcher.

Both also need the same update, or both none. Otherwise Nearby says that the game is
a different version here. Extra content may differ. Mods, cheats and fast-forward are off while you play
together. Opening the menu keeps the connection. **Return home** and **Leave session** end it for you and tell
the other player.

Smash used to freeze when opening **Group** and crash at the end of every
match, also alone. Both are fixed
([details](../tools/tanuki3ds/README.md#smashs-group-menu-and-the-end-of-a-match)).
A checkpoint saved during a match by an older engine still crashes when that
match ends. Start a new match instead. One saved during a match by
this engine resumed and ran to the results screen.

Speed is unchanged by the two fixes. At 3× on the original RG DS, offscreen,
in ticks/s, from save points, 900 ticks each:

| Scene | Before | After |
| --- | ---: | ---: |
| Super Smash Bros., two runs | 71.0, 70.8 | 72.4, 72.3 |
| Mario Kart 7, one run | 58.8 | 60.7 |

### Controls and borders per game

With the matching launcher and Tanuki build, open the in-game **Graphics**
menu. Settings apply on resume and are saved for that game and player.
Pocket Native uses its own options.

- **3DS controls**, also under **Game options → Controls** before the game starts, lets you reassign the face buttons, shoulders,
  triggers, D-pad, Start and Select. Home stays available for the menu.
  To aim with motion, assign **Tilt with left stick** to L2 and hold it
  while moving the stick. This temporarily replaces Circle Pad movement.
  To turn the camera, assign **C-Stick with ABXY** to R2 and hold it
  while using X/B for up/down and Y/A for left/right. These assignments
  replace ZL/ZR. The D-pad can also drive the C-Stick.
- Adjust the shared camera and tilt sensitivity from 25% to 200%,
  invert either axis and choose a stick dead zone from 0% to 50%.
  **Reset controls** restores the original mappings.
- Assign **Swap screens** to a button to toggle instantly during play.
  Touch follows the emulated lower screen. Use **Second screen** for
  a persistent layout.
- **Position and borders > Fill screen** shows more of a 3D scene above and
  below instead of black bars. It is on by default (**In 3D scenes**). Choose **Off** to
  get the 5:3 picture back for that game, from its next launch. Flat
  games and menus keep their normal shape. Text and icons over a scene are
  25% taller. A scene the game built for its own picture only, such as Donkey Kong's
  island map, leaves empty patches there. The first time that is seen for a second the
  scene goes back to its normal shape, and the game remembers it (`fill.off` beside its
  save point). Choosing **In 3D scenes** yourself keeps the full screen everywhere.
- Leaving a game takes about a second: the save point goes on being written to the
  card for a few seconds while you are back in the menu. The last one is kept until
  that is done, so if the power goes in between, the game continues from there.
- **Position and borders** places the top image at the top, center or
  bottom of its panel. Choose a solid color using the red, green and
  blue channels or select a PNG from `rgds/userdata/frames/3ds/` on the games
  partition. A 640×480 image works best. The launcher scales other
  sizes to 4:3 and composites transparency over black. Images are limited
  to 16 MiB and 4096 pixels per side. Choose **Use Bezel** to restore
  the ordinary frame. Reselect a PNG after editing it.

## Performance

### 0.9.4.2 renderer check

The bundled [Tanuki3DS fork](https://github.com/kleinrein/Tanuki3DS-rgds/commit/3f350a8e61b11edd59160608f5eebf4ad1c54fcc) uses the patched SDL 3.2.24. The launch script enables panel exchange, direct stencil sampling, colour attachment sampling and simplified graphics state. Each shortcut has eligibility checks. A separately installed engine in `/data/rgds/engines/tanuki3ds` still takes priority.

We ran the [Ultra Sun outdoor walk](../tools/tanuki3ds/README.md#ultra-sun-outdoor-walk-on-the-plus) on the RG DS Plus at 2× with both panels, dummy audio, no HUD and automatic skipping. We used the same binary and save, first with the four switches enabled and then without them. The benchmark rounded guest ticks 2220–3720 to whole reporting windows.

| Switches | Seconds | Game updates/s | Screen pairs presented/s | Renderer busy ms/frame |
| --- | ---: | ---: | ---: | ---: |
| On | 24.665 | 30.0 | 29.72 | 7.44 |
| Off | 24.600 | 30.0 | 27.11 | 10.67 |

This was one short run per configuration, with periodic captures. Presentation counts can include repeats. This comparison does not measure distinct FPS or predict performance in other games. The two top-screen captures at tick 2400 differed in 275 of 3,145,728 pixel bytes. Timing and animation can differ between runs.

Mario Kart 7 resume points round-tripped byte for byte between the 0.9.4.1 engine and the candidate in both directions on both models. Super Mario 3D Land passed the same check on the RG DS. Mario Kart 7 accepted ten live resolution changes with Mesa threading enabled and ten with it disabled on the RG DS.

RG DS, Performance power mode, engine installed on the handheld.

| Game | Result |
| --- | --- |
| Mario Kart 7 | 60 fps over 10 minutes of racing, peak 68 °C, no throttling; the same with the CPU fixed at 1608 MHz |
| New Super Mario Bros. 2 | About 60 fps at 1x; 2x loses a quarter of the frames |
| Super Mario 3D Land | About 30 images a second by the game's own design; 2x costs nothing |

- The limit is CPU: emulated game code on the main thread, and the GL driver's work on the renderer and `ctremu:gl0`
  threads. Fragments are not the main limit.
- Separate shader programs make a new fragment program cost 11 ms instead of 246 ms; a new vertex program still costs
  about 280 ms once. A warm step rebuilds a game's shader list after a driver change.
- To judge speed, use real levels. Title screens, maps and attract demos hide the problems.

### Original RG DS at 2×, 21 December 2026

Mario Kart 7 on one original RG DS with both 640×480 panels, fixed 2×,
automatic frame skipping and silent audio. We ran the OS 0.9.4.2 engine
(`88981167`), the [presentation patch](../tools/tanuki3ds/rgds-2x.patch)
on fork `3f350a8` (`c19034c1`, stripped), and the fixed Azahar core from
[Peel v0.2.11 pre-release](https://github.com/ievy3/Peel-3DS/releases/tag/v0.2.11)
with its bundled Mesa. Peel ran on RG DS OS with redirected paths and
installer recovery disabled. Both engines used private saves and caches.
No changes to the installed engines or clocks.

One warm run per row, using the [same button schedule](#same-device-comparison).
The route covers guest ticks 1200–4800, including menus and transitions.
The race sample covers 3600–4800. Tanuki rounds to the nearest reporting
windows. At tick 4850 the screenshots showed Mario in eighth place on
lap one on the grass near the wall. The exact positions and items differed.

| Engine | Route ticks/s | Route flips/s | Race flips/s |
| --- | ---: | ---: | ---: |
| Peel 0.2.11 | 56.22 | 55.63 | 60.00 |
| Tanuki stock | 51.62 | 30.15 | 56.81 |
| Tanuki patched | 59.58 | 46.46 | 60.00 |
| Tanuki patched, Mesa threading off | 59.53 | 45.99 | 60.00 |

The patched renderer waits for the display thread to take a queued pair
before replacing it. Completed pairs discarded fell from 1,029 to zero
over the route. Tanuki still skipped draws before rendering. During the
race the longest gap between presentations fell from 45 to 18 ms. Across
the whole route a gap of about one second remained during a transition.
Peel counts DRM flips and Tanuki counts first-panel swap intervals. Both
can include repeated images. The race sample does not measure a full lap
or distinct frames.

With cold caches the race measured 59.90 flips/s for Peel and 55.90 for
stock Tanuki. With warm caches, enabling the Plus skip rule alone reached
42.05 flips/s over the route. The wait alone reached 45.87 and combining
both reached 45.42. The final patch keeps the wait and preserves the
previous behavior during fast-forward. These short trials do not establish
performance in other games, with speakers enabled or after thermal throttling.

#### Mario Kart 7 stereo optimization on the original RG DS

The handheld uses only the left view. Mario Kart 7 transfers both views
into adjacent RGB565 buffers, with the registered LCD address 16 rows
inside each 256×416 transfer. The [mono renderer](../tools/tanuki3ds/rgds-mono.patch)
recognizes the pair and skips draws targeting the right view's source
and its unused copy. It preserves register updates, vertex retirement,
the bottom display and the full 2× scale. Set `RGDS_KEEP_RIGHT_EYE=1` for
the control. The [layout checks](../tools/tanuki3ds/README.md) are title
specific and run on the original 640×480 model.

One original RG DS, silent audio, both panels, automatic skipping, no HUD.
Each engine warmed its own private profile and shader cache first. We
replayed the same [A-button schedule](../tools/tanuki3ds/mario_route.py).
The captures at tick 4850 show Mario in eighth on lap one by the grass
and wall. Positions and items differ. We measured distinct sampled
top-screen images per second, including loading time in the route.

| Guest ticks | Peel 0.2.11 | Tanuki stereo | Tanuki mono first | Tanuki mono final |
| --- | ---: | ---: | ---: | ---: |
| Route 1200–4800 | 36.11 | 39.98 | 49.08 | 49.00 |
| Selection 1200–1650 | 30.15 | 25.46 | 37.73 | 37.73 |
| Countdown 2220–2700 | 22.77 | 31.63 | 59.31 | 59.34 |
| Start 2700–3600 | 41.44 | 47.65 | 60.00 | 59.67 |
| Race 3600–4800 | 55.26 | 58.70 | 60.00 | 60.00 |

The final run delivered 1,200 distinct race images in 20 seconds. The
longest gap during that section was 17.1 ms versus 33.4 ms for Peel.
The start still had a 99 ms gap in the final run versus 83 ms for Peel.
The full route included a 4.35-second interval without a sampled image
change during loading. The first and final mono runs used the same kart
optimization. The final build added more layout checks and game support.

All 1,174 control race hashes occurred in the first mono race allowing
12 ticks at each boundary. The final run had different item and opponent
state, so the full images could not be matched across those runs.
These results cover one scripted route, not a whole lap.

With scanout tracing disabled, the release build presented all 1,222
frames at 60.00 Hz across the overlapping log windows (ticks 3589–4811).
The longest gap was 18 ms. This check counts presentations only.

#### All six patches together, 21 December 2026

Build `051552fe` on the original RG DS, offscreen at 2× from copied resume points, no
skipping, 480 ticks. Against the 0.9.4.2 engine, five captures each matched byte for
byte in Mario Kart 7, New Super Mario Bros. 2, Ridge Racer 3D, Super Smash Bros. and
Ocarina of Time. Each engine loaded the other's states in those games and in Super
Mario 3D Land.

Those runs were 800×600, where the mono renderer is off. We repeated them with the
installed file and a preloaded shim that opens SDL's window at 640×480, using
scripted input so the games were being played. One timed run per engine:

| Game | 0.9.4.2, ticks/s | Six patches, ticks/s | Matching captures |
| --- | ---: | ---: | ---: |
| Mario Kart 7, laps 2 and 3 | 51.5 | 83.0 | 8 of 8 |
| Super Mario 3D Land, World 1-1 | 53.1 | 77.4 | 5 of 5 |
| New Super Mario Bros. 2, World 1-2 | 57.4 | 57.1 | 9 of 9 |
| Super Smash Bros., one match | 50.9 | 50.7 | 5 of 5 |

The two games without a hidden right view gain nothing. On its world map New Super
Mario Bros. 2 runs at about 28 ticks/s on both. Donkey Kong's intro differed slightly
in two of five captures, as it does between two runs of the old engine. Fire Emblem's
avatar preview was black on both; the ninth patch below fixes it. The combined build has not been timed on the panels.

#### Seven patches at 2×, 3× and 4×, 22 December 2026

New Super Mario Bros. 2's world map ran at 28 ticks/s at 2×. Leaving out
groups of draws and counting shaded samples found two causes:

- The game draws its top screen twice, once for each eye. The mono renderer
  now recognizes its buffers ([layouts](../tools/tanuki3ds/README.md)).
- Lit shaders spent more GPU cycles loading constants than on lighting. They
  now come from registers ([shader constants](../tools/tanuki3ds/README.md#shader-constants)).

One timed run per entry on the original RG DS, 640×480 offscreen, scripted
play, no frames skipped. The title and pause scenes are not included.

| Scene | Six patches, 2× | Seven, 2× | Seven, 3× | Seven, 4× |
| --- | ---: | ---: | ---: | ---: |
| New Super Mario Bros. 2, world map | 27.7 | 60.5 | 34.5 | 21.8 |
| New Super Mario Bros. 2, World 1-2 | 57.7 | 92.8 | 58.4 | 39.8 |
| Mario Kart 7, race | 88.0 | 89.5 | 61.7 | 37.8 |
| Super Mario 3D Land, World 1-1 | 74.7 | 80.4 | 58.4 | 39.9 |
| Super Smash Bros., match | 51.0 | 61.5 | 33.0 | 19.2 |
| Ocarina of Time 3D, save screen | 121.7 | 138.9 | not run | not run |

The runs at different scales differ in length. The level figures include
loading. 4× is only a developer setting. At 640×480 the top screen is shown
at 1.6×, so scales above 2× only smooth edges on this handheld.

Of 34 captures in eight games, 25 are identical. The largest difference
among the rest was 473 pixels, in a Donkey Kong intro frame that also varies
between runs of one engine. Without that frame it was 32 of 307,200 pixels.
States load in both directions in the three games tried. None of this has
been timed on the panels.

Smash and Ocarina draw the top screen at twice its width and shrink it. An
eighth patch renders that axis of Smash at half the scale from 2× up
([details](../tools/tanuki3ds/README.md#surface-width-in-super-smash-bros)).
The same match went from 61.0 to 75.2 ticks/s at 2× (two runs each) and from
33.0 to 51.3 at 3× (one run each). Edges are slightly less smooth. States load
in both directions, and changing the scale during a match works. Ocarina is
unchanged because it already has time to spare.

#### Ninth patch: Fire Emblem's avatar preview, 22 December 2026

The character and the hall behind it now appear at 1× and 2×. The game copies
the finished scene into a texture and shrinks it for a glow; the smaller
sizes were never filled, so the scene came back black. Cube maps, used for
reflections on the character, are drawn too instead of plain white.

The new engine matched the previous one pixel for pixel, from the same save
points, in Mario Kart 7, New Super Mario Bros. 2, Super Mario 3D Land,
Ocarina of Time, Donkey Kong Country Returns, Ridge Racer and Scribblenauts.
Those are title screens and menus, none of which uses a cube map. All of this ran with software drawing on
the Mac.

#### Tenth patch: a 3D view that fills the panel, 22 December 2026

**Fill screen** (then off by default) was compared off and on from the same save
points, with software drawing on the Mac in the panel layout:

| Game | Result |
| --- | --- |
| Mario Kart 7, race | Fills the panel, more sky and track |
| Donkey Kong Country Returns, title and message box | Fills the panel |
| Fire Emblem Awakening, avatar page | Fills the panel, menu 25% taller |
| Super Mario 3D Land, title | Fills the picture (checked without the panel layout) |
| Super Mario 3D Land, story picture card | Stretched: a scene is still drawn behind it |
| Mario Kart 7, main menu | An 8-pixel white strip above the 3D backdrop |
| New Super Mario Bros. 2 | Flat camera, keeps 5:3 |

With the setting off, all 14 pictures from Donkey Kong, Mario Kart 7 and New
Super Mario Bros. 2 match the previous engine exactly. Objects a game leaves
out near the top and bottom edges have not been looked for in longer play.
On the original RG DS, offscreen at 2×, the setting made no measurable
difference in Mario Kart 7, 3D Land, Smash or Donkey Kong. It has not been
seen on the panels, where the direct display plane is not used.

#### Eleventh to thirteenth patches: processor time, 22 December 2026

Wait loops are skipped, generated code is shorter, films convert faster, and
the hidden right eye is also left out on the Plus's panel size
([details](../tools/tanuki3ds/README.md#wait-loops-and-generated-code)).

Original RG DS, 640×480 offscreen, from save points, no frames skipped, in
ticks/s (60 is full speed). The 2× "after" column was timed before the last
two changes (unused flags and the Plus's right eye). The 3× column is the
installed engine, one run each.

| Scene | Ten patches, 2× | After, 2× | Installed, 3× |
| --- | ---: | ---: | ---: |
| Donkey Kong Country Returns 3D | 58.9 | 113 | 81.8 |
| Mario Kart 7 | 85–87 | 88–90 | 63.8 |
| New Super Mario Bros. 2 | 83 | 92 | 59.2 |
| Super Mario 3D Land | 72 | 75 | 61.2 |
| Super Smash Bros. | 74–76 | 81 | 48.7 |
| Radiant Historia | 102 | 220 | not run |

These are averages, so they do not show short drops. All 35 pictures from
seven games match the tenth-patch engine. Save points from Mario Kart 7 and
Donkey Kong load in both directions between this engine and the eighth-patch
one. Not yet played on the panels.

With a 1024×768 window on the original RG DS, leaving out the right eye took
Mario Kart 7 from 59.4 to 91.3 and Donkey Kong from 58.7 to 114.6 at 2×, with
the same pictures. The Plus itself has not been tried.

#### Fourteenth patch: less copying at high resolution, 22 December 2026

A finished screen is now shrunk to its panel's size while it is copied, and
Smash's top surface starts from a clear instead of reloading the last frame
([details](../tools/tanuki3ds/README.md#shrinking-while-copying-and-smashs-top-surface)).

Original RG DS, two 640×480 images drawn offscreen, from save points, in
ticks/s. The same engine, with the change switched off and on, one run each:

| Scene | Resolution | Off | On |
| --- | ---: | ---: | ---: |
| Super Smash Bros. | 3× | 51.3 | 71.1 |
| Super Smash Bros. | 2× | 80.1 | 80.3 |
| Mario Kart 7 | 3× | 63.5 | 67.1 |
| New Super Mario Bros. 2 | 3× | 63.9 | 67.2 |
| Super Mario 3D Land | 3× | 46.0 | 47.1 |
| Donkey Kong Country Returns 3D | 3× | 84.8 | 90.1 |

This test draws both panels, so its figures do not compare with the tables
above. 3D Land stays below full speed at 3× here. Smash and Mario Kart 7 ran
300 ticks, the others 180.

Pictures from seven games, Smash's boot, pause screen and view changes, and
Fill screen in Smash and 3D Land are the same with the change on and off. The
exceptions are the game's clock, the frame on which a resolution change
landed, and up to 18 pixels in New Super Mario Bros. 2 that also vary between
two runs with it off. Smash's save points load in both directions between
this engine and the last one. Not yet played on the panels, and not tried on
the Plus.

#### Clearing a picture before it is drawn over, 23 December 2026

When a game draws over a whole picture, the old one is now cleared first, so the
graphics processor no longer loads it back from memory for nothing. Smash already
had this; now every game does
([details](../tools/tanuki3ds/README.md#shrinking-while-copying-and-smashs-top-surface)).

Original RG DS, offscreen at 3×, in ticks/s (60 is full speed):

| Game | Before | After |
| --- | ---: | ---: |
| Mario Kart 7 | 65 | 88 |
| New Super Mario Bros. 2 | 65 | 70 |

Not yet played on the panels, and not tried on the Plus.


#### Against Peel 0.3.0 on the original RG DS, 22 December 2026

Both engines booted each game with the same button script. Ticks 3,600 to
4,799 were timed, offscreen at 2×, 800×960, in ticks/s:

| Scene | Tanuki | Peel, first run | Peel, repeat |
| --- | ---: | ---: | ---: |
| Mario Kart 7, race | 113.9 | 81.1 | 80.5 |
| New Super Mario Bros. 2, world map | 57.8 | 37.6 | 40.4 |
| Super Mario 3D Land, opening | 105.6 | 47.8 | 64.6 |
| Donkey Kong Country Returns 3D, intro film | 61.8 | 61.4 | not run |

Tanuki ran once per game with `SPIKE_AS_PANEL=1`, which leaves out the right
eye as it does on the panels. Without it, both eyes were drawn and Mario Kart
7 (68.1) and the New Super Mario Bros. 2 map (31.8) were slower than Peel.
Whether Peel draws one eye or both was not checked. The script is
the same but play can differ. Offscreen speed is not the frame rate on the panels.

#### Donkey Kong Country Returns 3D at 2× on the original RG DS

The European game renders both eyes into a single 240×800 RGBA8
surface. During gameplay the right copy has no vertical flip. The
previous check expected a flipped copy, so it missed the pair. The
[renderer](../tools/tanuki3ds/rgds-mono.patch) now checks the transfer
addresses, format and dimensions, then uses the next frame's target,
viewport and scissor to identify draws isolated to the hidden half.
It skips their vertex copies and GPU work. The worker still processes
all register writes. See the [fallback conditions](../tools/tanuki3ds/README.md).

We restored identical private copies of `slot0.dat` and replayed
[dkcr inputs](../tools/tanuki3ds/mario_route.py) on both engines with
warm caches, both screens and silent audio. The first interval includes
level entry. Gameplay covers alternating runs and jumps near the tutorial
pig after breaking out of the hut in Jungle Hijinxs. The cameras and
animation phases can differ across engines. We sampled top-screen RGB
changes on a 200×120 grid. Rates below count distinct images per second.

| Run | Opening 600–1680 | Gameplay 3060–4560 | Gameplay gaps over 45 ms | Longest gameplay gap |
| --- | ---: | ---: | ---: | ---: |
| Peel 0.2.11 first | 19.71 | 29.84 | 18 | 66.7 ms |
| Peel 0.2.11 repeat | 19.50 | 29.82 | 34 | 66.6 ms |
| Tanuki before | 19.14 | 28.38 | 33 | 50.2 ms |
| Skip hidden draws and copy | 22.38 | 28.90 | 0 | 41.2 ms |
| Also skip hidden vertex copies | 23.03 | 29.55 | 0 | 40.6 ms |
| Also skip shader data in the snapshot pass | 22.98 | 29.64 | 0 | 40.8 ms |
| Repeat with Mesa threading | 23.08 | 29.61 | 0 | 40.4 ms |
| Without the extra Mesa thread | 23.09 | 30.00 | 0 | 40.0 ms |
| Automatic launcher repeat | 22.98 | 30.00 | 0 | 37.1 ms |

The rendering variants reproduced the 750 baseline gameplay
hashes in order and both full panel captures at tick 4851. This test
covers the start of one level. It does not establish later levels,
boss fights or long-session performance.

The renderer's work per guest tick fell from 6.49 ms to 2.95 ms
with Mesa threading still enabled. Disabling that extra thread
closed the remaining gap in the tested scene. The [launcher](../tools/tanuki3ds/run.sh)
selects this path by filename on the original RG DS at 2×. The guest
scheduler is unchanged. Shortening its system-core slice to 0.1 ms
gave 26.36 FPS, and lengthening it to 1 ms gave 29.30 FPS. Both
changed the animation timing and were discarded.

The scanout sampler adds overhead. With it off, both engines ran at
essentially full speed. Tanuki logged 60.00 guest ticks/s against
59.99 for Peel. The release build (`177a9ebb`, stripped MD5 prefix)
presented all 746 game frames over ticks 3072–4564 at 30.00 FPS,
with a maximum gap of 39 ms. Peel logged 59.67 flips/s over
3060–4560, including repeats. These counters alone cannot establish
a visible FPS lead. The distinct-image and gap comparisons apply to
the instrumented runs.

#### Stereo checks across the library

An additional survey pressed A for nine ticks every 45 ticks starting
at tick 300. The checks used isolated profiles, 2× rendering and both
panels. We observed the guest's registered LCD addresses through tick
1800. A separate address alone does not establish that a view can be
discarded. The renderer also checks the specific transfer sequence.

| Game | Observed scene | Handling |
| --- | --- | --- |
| Ridge Racer 3D | New Game | Check both clears around the padded right view. |
| Donkey Kong Country Returns 3D | Intro movie | The initial check missed the unflipped copy. See the later gameplay test above. |
| Fire Emblem Awakening | Avatar creation | Keep command lists and omit the matching right copy. |
| Ocarina of Time 3D | Name entry | Shared address, keep normal path. |
| Radiant Historia | Intro | No distinct right buffer, keep normal path. |
| Scribblenauts Unlimited | Title | No distinct right buffer, keep normal path. |
| Super Smash Bros. for Nintendo 3DS | Challenges in Tanuki, character selection in Peel | Shared address, keep normal path. |

Ridge Racer matched both control captures. Donkey Kong reached different
points in the movie at the same tick. Fire Emblem reached the same avatar
menu. The preview was black in both Tanuki runs and visible in Peel.
Both Tanuki logs reported an unsupported cube map and a missing source
framebuffer. The framebuffer was the cause (see the ninth patch above). In Donkey Kong's
intro, Peel ran at 55.52 guest ticks/s vs 45.44 for Tanuki (ticks
600–1680). These are short compatibility checks.
The input sequence does not reach comparable playable sections across
all seven games. Startup shader compilation, private save progression
and static menus make their rates unsuitable for a ranking. Test later
levels and resume points before relying on these paths throughout a game.

#### NSMB2 and Super Mario 3D Land at 2×

We replayed [matched inputs](../tools/tanuki3ds/README.md#matching-mario-inputs-on-the-original-rg-ds)
on the original RG DS with private copies of the same saves. Both panels were
active. The HUD was off and audio was silent. Tanuki used dummy output and
Peel disabled audio. We checked captures after the measured windows.
The cores used their respective Mesa builds. Each row is a single pass.
Final denotes pacing, NEON and the 3D Land mono optimization. The latter
is inactive for NSMB2.

We sampled 200×120 RGB points on the top panel after completed flips and
counted distinct hashes per wall-clock second. The clocks start at the
last flip at or before the first tick. A repeated image counts once in
each window. Guest speed comes from the closest complete reporting windows.

| Game and guest ticks | Build | Guest ticks/s | Distinct images | Distinct FPS | Longest gap between changes |
| --- | --- | ---: | ---: | ---: | ---: |
| NSMB2 map 3600–4560 | Peel 0.2.11 | 51.71 | 481 | 25.88 | 66.7 ms |
| | Tanuki pacing | 59.98 | 427 | 26.69 | 83.2 ms |
| | Tanuki pacing + NEON | 60.00 | 428 | 26.73 | 83.4 ms |
| | Tanuki final | 60.00 | 427 | 26.66 | 83.6 ms |
| NSMB2 World 1-1 5520–6480 | Peel 0.2.11 | 56.04 | 481 | 28.08 | 66.6 ms |
| | Tanuki pacing | 60.00 | 864 | 54.00 | 36.1 ms |
| | Tanuki pacing + NEON | 60.11 | 870 | 54.43 | 34.9 ms |
| | Tanuki final | 60.00 | 869 | 54.27 | 39.2 ms |
| 3D Land World 1-1 1800–3120 | Peel 0.2.11 | 59.70 | 660 | 29.84 | 66.7 ms |
| | Tanuki pacing | 59.97 | 600 | 27.21 | 70.8 ms |
| | Tanuki pacing + NEON | 60.04 | 598 | 27.20 | 71.4 ms |
| | Peel repeat | 59.69 | 660 | 29.87 | 66.7 ms |
| | Tanuki final A | 60.00 | 660 | 30.00 | 38.7 ms |
| | Tanuki final B | 60.04 | 660 | 29.99 | 41.4 ms |

In NSMB2 World 1-1, 48.4% of Peel's flips repeated the previous sample.
Tanuki had no repeats. On the map Tanuki completed the route sooner but
lost more images and had longer stalls. In 3D Land the uninstrumented
pre-mono build (`06bf1a33`) also presented only 27.05 times/s. A deeper
queue, swapping the lower screen first, submitting both draws before
either swap and turning off Mesa threading all stayed within 27.0–27.3
distinct FPS. These experiments are excluded from the build.

The [NEON decoder](../tools/tanuki3ds/rgds-etc1a4.patch) matched the
scalar output on 4,824 textures. In NSMB2 World 1-1, 31 worker intervals
ending within the sample spent 1,463 ms updating 261,054 changed tiles
before and 1,223 ms updating 258,690 tiles after. These counters include
upload work. Probe cost also varied (5.0–5.7 ms per Tanuki flip versus
3.3–3.5 ms for Peel across the NSMB2 runs). The small FPS difference
between the Tanuki builds needs repeat testing. Most of the lead over
Peel was already present before the decoder change.

**3D Land frame pacing.** Two sequences of 135 draws had matching draw
counts, vertex counts and render states in a sampled frame. The transfer
log showed the game writing separate left and right images before drawing
the bottom panel. The [mono patch](../tools/tanuki3ds/rgds-mono.patch)
keeps the left image and skips drawing the unused right view only when the
registered pair, transfer and subsequent buffer clears match. In two runs
the 95th percentile gap between changes fell to 35.6 and 35.9 ms versus
50.0 ms for Peel. Of 659 gaps per run, none exceeded 45 ms for Tanuki.
Peel had 136 and 134. Both engines displayed 660 distinct images, so
the most visible difference is how evenly they arrived.

The control with all draws retained ran at 54.53 guest ticks/s and
27.28 distinct FPS. Both mono runs matched all 660 sampled hashes in
order starting at control tick 1811. At tick 3300 both panels matched
the pre-mono build with normal skipping byte for byte. The stripped
release candidate (`6c476a88`) with sampling off reached 30.00 swaps/s
and reproduced both captures. These checks
cover the beginning of World 1-1. They cannot establish correctness
throughout the game or measure input latency. Set `RGDS_KEEP_RIGHT_EYE=1`
to restore full stereo rendering.

### RG DS Plus race benchmark

Mario Kart 7 (Europe, Rev 2), 16 December 2026, one RG DS Plus in Performance mode on RG DS OS 0.9.3.2.
The test used isolated game homes, both panels and normal speed. Audio mixing ran throughout, with the
speaker amplifiers muted for the head-to-head runs. No system libraries or installed engines were replaced.

#### What changed

The installed engine (`e5e52db7`, first eight MD5 digits) kept emulating at 60 Hz while losing most of
its images **after** rendering. The candidate (`35964536`, based on `ad604ab`) measures the interval
between all renderer submissions before the pending image can be replaced. That removes false 30 Hz
holds, but by itself barely changes throughput.

At 2× or higher on the Plus, if an image is still waiting for the display thread when the next game
frame starts, the candidate can run that frame's logic without drawing it. It requires frame skipping
to be enabled and at least 28 top-screen updates in the previous 32 refreshes. It never requests
another such skip immediately after a skipped frame. The existing renderer backlog rule still applies.
`SPIKE_NOBACKPRESSURE=1` disables the new skip rule. `SPIKE_NOCADENCE=1` disables cadence holds separately.

**Checkpoint replay** at 2×, holding A, no screenshots. Skip three startup windows and measure the
remaining approximately 20 seconds. Drops are completed images replaced in the queue. Drawn percentage
accounts for work skipped earlier.

| Build | Emulated Hz | Drawn | Presentations/s | Queue drops | Cadence holds |
| --- | ---: | ---: | ---: | ---: | ---: |
| Installed, first run | 60.00 | 95.64% | 23.09 | 681 | 169 |
| Installed, second run | 60.00 | 96.73% | 24.07 | 676 | 170 |
| Cadence fix alone | 60.00 | 96.47% | 24.20 | 668 | 0 |
| Candidate, first run | 60.00 | 83.00% | 49.55 | 5 | 0 |
| Candidate, second run | 60.00 | 85.33% | 51.15 | 0 | 0 |
| Candidate, third run | 60.00 | 84.49% | 50.74 | 0 | 0 |

#### Display stability and sharp filter update

**Direct presentation failed the visual check.** Both physical panels flashed violently during
the follow-up tests. The cause is unresolved. Counting flips or reading the render targets missed
the problem. Exclude all direct runs from performance claims. The newer engine (`3197bb02`) restricts
the experimental direct path to SDL's offscreen driver. It also checks the guest's screen update rate
before applying a 30 Hz hold, even when the renderer has skipped frames.

The sharp filter now computes the pixel footprint once per viewport. The [surfaceless GPU test](../tools/tanuki3ds/test_sharp.c)
draws deterministic textures with both shaders and checks every output channel. Across 12 panel and
scale combinations on the Plus GPU, the largest difference was 1/255. At 2× the two filter passes
together took 3.63 → 2.06 ms and 3.68 → 2.41 ms in two trials. These times include GPU synchronization.
They do not predict the combined speed of emulation, rendering and display.

Offscreen Mario Kart 7 checks used SDL offscreen video, dummy audio and `SPIKE_NOASYNC=1` with skipping
disabled. The helper context failed to compile shaders in the first offscreen attempt, which was excluded.
The earlier and updated builds produced byte-identical pixel data at ticks 180, 360, 540 and 720 in the
single-window layout. Both ran near 60 emulated Hz. The new build has no physical-panel measurement.

The follow-up build (`0966a55f`) caches both output programs. When neither axis is enlarged,
the sharp filter reduces to linear sampling, so Tanuki selects the plain shader for that draw.
Run the GPU test with `SHARP_BASELINE=1` to isolate this change. With the variable unset the
reference is the original derivative-based filter. Both checks covered 16 cases across two
screen sizes, both panels and 1× through 4×. Maximum channel difference was 1/255.
In the final isolated pass, the Plus 3× top draw took 0.995 → 0.801 ms and the 4× bottom
draw took 1.497 → 0.992 ms. Both full-size Plus panels still use sharp filtering at 2×.

In a fresh Mario Kart 7 offscreen checkpoint test at 2×, the earlier build averaged 65.44
ticks/s across three runs and the cached build averaged 65.69 across two. This is within
run-to-run variation. All five runs drew 840/840 measured frames. Separate captures matched
byte for byte at ticks 240, 480, 720 and 960. Nearest-filter screen copies and clearing the
destination before copying showed no improvement and were dropped.

#### Same-device comparison

The [Peel 3DS v0.2.0 release](https://github.com/ievy3/Peel-3DS/releases/tag/v0.2.0) ran with its own
Azahar core, frontend, launch options and Mesa 26.3.1 on RG DS OS. Its launcher paths were redirected to
a test folder. This does not measure a full BananaOS installation. Peel used fixed scale, automatic
frame skip on, SGSR off. Tanuki used `SPIKE_SKIP=3` and sharp linear fit. These measurements predate the filter update.

One run per engine and scale, starting from boot. Mean rates in Hz, using the nearest complete
windows. The first pair covers the lead-in (ticks 1200–1980). The second pair covers about 20 seconds
on track (3600–4800). Test captures were outside both intervals.

| Engine | Scale | Lead-in emulation | Lead-in flips | Race emulation | Race flips |
| --- | ---: | ---: | ---: | ---: | ---: |
| Tanuki candidate | 1× | 59.66 | 45.47 | 60.00 | 60.00 |
| Peel | 1× | 54.46 | 54.04 | 60.00 | 60.00 |
| Tanuki candidate | 2× | 53.00 | 23.05 | 60.01 | 50.52 |
| Peel | 2× | 50.14 | 49.49 | 59.92 | 59.92 |

Both hit 60 flips/s at 1× on track. Peel leads by 9.4 flips/s at 2× with the candidate defaults. Tanuki ran the lead-in faster
but delivered fewer flips. Tanuki can leave an unchanged image on screen while the game keeps running.
At 2× its lead-in also included a 1063 ms gap between completed presentations.

The A-only route drives into grass and a wall. Captures show the same course with Toad in Tanuki and
Mario in Peel. Each engine used its own save and cache history. The initial order was Peel 2×, Peel 1×,
Tanuki 2×, Tanuki 1×, starting around 58, 64, 62 and 68 °C respectively. The CPU reached 70 °C
during the Tanuki 2× run.
These short samples describe this route only.

#### Reproducing the route

Use a private copy of each game's data and cache. Start from boot with no state load. Press A for eight
ticks every 45 ticks starting at 600 through 2670, then hold A from 2700. These files supply the same
button schedule to both engines, with `SPIKE_INPUT` set to the Tanuki file and `PEEL_KEYS` set to
`@/absolute/path/to/peel.keys`. Set `PEEL_SEG=60`, `PEEL_FRAMES=4800` and `SPIKE_QUIT_AT=4830` to allow
the last Tanuki stats window to finish.

```sh
awk 'BEGIN {for(i=600;i<2700;i+=45){print i,"A"; print i+8,"-"} print 2700,"A"}' > tanuki.keys
awk 'BEGIN {for(i=600;i<2700;i+=45)print i ":A:8"; print "2700:A:4000"}' > peel.keys
python3 tools/tanuki3ds/benchmark.py --frames 3600 4800 full1.log p1warm.log full2.log p2check.log
python3 tools/tanuki3ds/benchmark.py --skip 3 base1.log base2.log paced1.log paced2.log paced3.log
```

Use Tanuki stderr and Peel's `last.log` from each run. For Tanuki's own log on a known Plus,
add `--assume-plus` because the panel dimensions go only to stderr. The CSV reports actual whole-window
boundaries nearest the requested guest ticks. Time is estimated from each window's tick count and rounded
emulation rate. Tanuki counts intervals between first-panel swap returns, Peel counts top-panel DRM flip
events. Neither verifies unique pictures. Confirm with external video before making player-facing claims.

Before release, repeat with matched saves and drivers on a steered route, check a 30 Hz game for even
two-refresh spacing, compare both screens for artifacts and run a ten-minute heat test.

### Silent offscreen throughput on the Plus

On 16 December 2026 the local Tanuki fork ran Mario Kart 7 Europe Rev 2 from a race
checkpoint with A held, the launcher running, one 1024×768 offscreen surface and dummy
audio. Each run warmed up for 120 guest ticks and measured the next 840 with the GPU
queue drained at both boundaries. All 840 ticks produced a render in each timed run.
The metric is guest ticks per wall-clock second. It excludes dual-panel presentation,
speaker playback and normal 60 Hz pacing. Keep it separate from the Peel flip counts above.

| Internal scale | Mesa GL thread enabled | Disabled |
| --- | ---: | ---: |
| 1× | 110.94 | 108.26 |
| 2× | 66.50, 66.12 | 67.96, 67.94 |

At 2× the order was enabled, disabled, disabled, enabled. Disabling the thread gained
2.5% in that short test. The single 1× pair went the other way, so the default stays
enabled. With threading enabled the main thread waited for the renderer for 0.03 ms
per tick at 1× and 5.89 ms at 2×. Worker and main thread times overlap.

Use the [offscreen instructions](../tools/tanuki3ds/README.md#silent-offscreen-benchmark)
with a matching fork build. Separate screenshot runs serialize the worker and omit timing.

#### Offscreen dual-screen handoff at 2×

On 16 December 2026, build `cef7fb87` replayed both Plus layouts in one offscreen GL
context from a fresh Mario Kart 7 checkpoint. Each run drew all 840 measured guest
ticks after 120 warm-up ticks. The run order was exchange, copy, copy, exchange.

| Handoff | Guest ticks/s | Mean wall time per tick |
| --- | --- | ---: |
| Copy both completed textures | 55.890, 55.935 | 17.89 ms |
| Exchange texture and framebuffer pairs | 59.456, 59.521 | 16.81 ms |

The exchange saved 1.08 ms per tick, a 6.4% throughput gain.
It keeps the presentation fences and moves whole texture and framebuffer pairs into
the next slot. A separate diagnostic without the handoff reached 60.490 and 59.884
ticks/s. Replacing the blits with `glCopyImageSubData` reached only 25.077 ticks/s
in one trial and was discarded.

Both panels matched byte for byte across copy, exchange and inline at ticks 240,
480, 720 and 960. This first test used a single GL context.

#### Separate rendering and presentation contexts

Build `37ca3860` uses separate threads with shared GL resources for the
[two-context offscreen replay](../tools/tanuki3ds/README.md#dual-screen-offscreen-replay-on-the-plus).
The producer waits before reusing a slot. The consumer waits once per distinct producer
fence and flushes the second draw with its completion fence. The benchmark drains both
contexts at the measurement boundaries and rejects missing presentations. It keeps
the filter fixed and blocks when the queue is full. Physical presentation can drop
frames under load, so these figures cannot be compared with physical Peel flips.

With Mesa GL threading disabled, the order was copy, exchange, exchange, copy. All
four runs completed 840 of 840 pairs at 2× on the same Mario Kart 7 race checkpoint.

| Offscreen handoff | Guest ticks/s | Mean main-thread wait per tick |
| --- | --- | ---: |
| Shared copy | 56.486, 56.287 | 7.83 ms |
| Shared exchange | 60.214, 59.966 | 6.75 ms |

Exchange gained 6.6%. Earlier runs with GL threading enabled on `ebd62089` averaged
55.99 and 59.83 ticks/s respectively. The small difference between builds and driver
settings does not justify a global configuration change.

The first complete hash comparison found a difference only on tick 1 of the lower
screen. Copy produced transparent black and exchange produced opaque black. Screen
textures now start at opaque black before any guest transfer. On `8bd924ff`, both
paths then matched on all 1,920 RGBA hashes from 960 ticks including warm-up. There
were 960 distinct top images and 481 distinct bottom images. Synchronous readback
changes scheduling. This does not explain the reported flashing or establish physical
stability. Exchange remains offscreen only. Partial and clipped transfers need further
coverage in other games.

#### Reusing unchanged source textures at 2×

On a new Mario Kart 7 checkpoint, the Plus ran the original shared exchange
build (`37ca3860`) first and last, with two texture reuse runs (`31299516`,
`shared-exchange`) in between. All four used Mesa 25.2.8 with GL threading
off, dummy audio and two offscreen contexts. Each completed 840 pairs after
120 warm-up ticks. Both panels were drawn every tick.

| Tanuki shared exchange | Guest ticks/s | Total timed seconds | Mean wait per tick |
| --- | --- | ---: | ---: |
| Original | 58.441, 58.134 | 28.823 | 7.78 ms |
| Independent texture slots | 59.185, 59.248 | 28.371 | 7.58 ms |

Throughput rose **1.6%**, from 58.29 to 59.22 ticks/s. Each screen keeps
its latest texture until the next transfer, avoiding a copy of the unchanged
lower image. Separate captures matched all 1,920 RGBA hashes including
warm-up, with 960 distinct upper images and 481 distinct lower images.
The standalone texture change (`b35589e5`) matched all 1,920 hashes too and
ran at 59.402 and 59.445 ticks/s in exploratory tests. Partial transfers still
need wider game coverage.

A second experiment kept finished panels in separate renderbuffers and reached
61.70 ticks/s. We excluded it because 960 top and 959 bottom hashes differed.
The maximum channel difference in eight sampled images was 2 out of 255.
Simplified blend and depth state, Mesa 26.3.1, and disabling AFBC or CRC
also showed no consistent advantage over the original build.

The fixed-layout dual-screen test measures Tanuki only. The stacked Peel
comparison below uses a different workload and does not exercise this change.

#### Mario Kart 7 at 1.5× with live resolution controls

Build `75a0cfb9` ran a copied Europe Rev 2 checkpoint on the Plus with dummy audio,
both 1024×768 outputs offscreen and no frame skipping. Each pass used the same
A-button route, 120 warm-up ticks and 1,200 measured ticks. Both contexts drained
every 60 ticks. A window meets the target when all 60 ticks finish in one second.
These measurements exclude physical presentation and do not measure frame pacing
within a window.

| Screen fit | Handoff and Mesa threading | Ticks/s | Windows at 60 or faster | Slowest window, ticks/s |
| --- | --- | ---: | ---: | ---: |
| Sharp fill | Shared exchange, off | 56.70 | 11/20 | 42.54 |
| Whole pixels | Shared exchange, off | 58.57 | 12/20 | 43.02 |
| Smooth fill | Shared exchange, off | 58.37 | 12/20 | 43.90 |
| Sharp fill | Shared copy, on | 55.36 | 7/20 | 43.85 |

All passes drew 1,200 pairs. The demanding section after tick 900 brought all three
fits below 60. A 420-tick sample over the earlier part of the replay overstated
sustained throughput. This test used a different checkpoint from the 2× comparisons.

#### Mario Kart 7 against the Peel core, offscreen

On the Plus, Tanuki build `37ca3860` completed 2,400 measured ticks in 36.399 s.
The fixed-scale Azahar core from Peel v0.2.0 took 39.936 s. **Tanuki led by 9.7%
in this offscreen configuration.** Pooled throughput divides total ticks by total time.

| 2× stacked 800×960 | First run, ticks/s | Repeat, ticks/s | Pooled ticks/s |
| --- | ---: | ---: | ---: |
| Tanuki | 68.210 | 63.807 | 65.94 |
| Peel Azahar | 60.664 | 59.538 | 60.10 |

Each timed run booted Mario Kart 7 Europe Rev 2, followed the A-button route and
measured ticks 3,600 through 4,799. All four reported 1,200 renders or hardware
video callbacks. The [offscreen probes](../tools/tanuki3ds/README.md#matched-2-boot-interval)
used dummy or discarded audio, disabled frame skipping, and ran with the launcher
active. No physical display was used. The Peel probe loads the core directly through
libretro and bypasses the release's display frontend. Tanuki uses its own offscreen
window and a three-frame GPU queue. An earlier unbounded Tanuki attempt failed a GPU
allocation and was excluded.

These results compare two configurations. Tanuki used Mesa 25.2.8 with GL threading
disabled and an existing cache. Peel used bundled Mesa 26.3.1 with threading enabled,
SGSR off and a fresh private profile for its first run. Both kept their own save and
shader histories. Peel ran first in each pair with other tests between runs. Starting
temperatures differed, reaching 80 °C for the Tanuki repeat. The final captures
show lap one on the same course, with Toad against the wall in a separate Tanuki
capture run and Mario on the grass in Peel's first run. The scripted input matched
but the rendered workloads differed. Both engines logged service or emulation
warnings. The figures do not establish a general core ranking,
physical frame rate, compatibility or sustained performance.

#### Pokémon Ultra Sun at 2× on the Plus, offscreen

In Professor Kukui’s opening dialogue, the GPU depth conversion candidate ran
at **99.78 ticks/s**, 28.9% ahead of Peel v0.2.0 across two alternating pairs.
The original Tanuki build averaged 21.45 ticks/s in two earlier runs.
The candidate replaces a depth and stencil readback with two GPU passes.
Eight separate captures matched the original byte for byte.

| Configuration | Run 1 (ticks/s) | Run 2 (ticks/s) | Slowest 60-tick interval (ticks/s) |
|---|---:|---:|---:|
| Original Tanuki | 21.46 | 21.44 | 20.46 |
| Peel Azahar | 77.11 | 77.73 | 72.40 |
| Tanuki with GPU conversion | 99.77 | 99.79 | 93.77 |

The [Ultra Sun procedure](../tools/tanuki3ds/README.md#ultra-sun-at-2-on-the-plus)
uses fresh profiles and 800×960 stacked output. Each run timed ticks 3,600–4,799
with a GPU drain every 60 ticks. The two engines used their respective Mesa
libraries and threading settings from the Mario Kart comparison. A separate
threaded Tanuki run reached 100.34 ticks/s. The original build was
`osb4f26a36` and the candidate binary had MD5 `777cca265611ac47fa6264140183c7c8`.
These are emulation rates in one dialogue scene. See the outdoor walk
below for on-screen gameplay.

#### Ultra Sun live scales on the Plus

The nine-scale build (engine MD5 `818d123243c570619b799b260d48d726`) keeps
the standard dual-screen path. Above 2× the renderer gives the display thread
up to 150 ms to claim a queued pair before replacing it. In the 3× sample,
the display thread went from 3.01 to 24.41 presentations/s. Its longest gap
fell from 1,467 to 86 ms. At 3× the worker still skipped some guest images.

| Internal scale | Game updates/s | Draws/s | Presentations/s | Emulated ticks/s |
|---|---:|---:|---:|---:|
| 2× | 30.07 | 30.90 | 30.90 | 60.14 |
| 2.5× | 30.01 | 30.76 | 30.91 | 60.10 |
| 3× | 30.04 | 24.41 | 24.41 | 60.16 |

One silent run through Kukui’s dialogue, 13 seconds per scale after excluding
the first half-second window following each change. Both 1024×768 panels were
active, with the standard frame skipping and threaded Mesa settings. Presentations
count completed panel pairs and can include repeats. No unique display frame
count or sustained gameplay rate was measured. 2.5× kept up with the game here.

Separate uncapped tests used the same 800×960 offscreen output at all three
internal scales, no skipping, unthreaded Mesa and the original queue policy
(the new wait affects physical panels only). Two runs per scale in forward
and reverse order gave 83.05, 57.89 and 42.03 ticks/s at 2×, 2.5× and 3×.
These numbers are specific to this session. A separate threaded 2.5× run
gave 57.43 ticks/s. The earlier 99.78 ticks/s comparison used a different
build and session. No new Peel run was included in this scale comparison.

#### Ultra Sun outdoor walk on the Plus, 17 December 2026

[Reproduction steps](../tools/tanuki3ds/README.md#ultra-sun-outdoor-walk-on-the-plus).
One silent run per configuration starting from copies of the same in-game
save. The player walked in both directions outside the house. We checked
five points along the route. Screenshot requests can affect pacing. All
runs used both physical panels and automatic frame skipping. Tanuki used
Mesa 25.2.8 and Peel 0.2.0 used its bundled Mesa 26.3.1.

| Engine | Internal scale | Seconds | Emulated ticks/s | Game updates/s | Panel pairs/s | Top flips/s |
|---|---:|---:|---:|---:|---:|---:|
| Peel | 2× | 120.98 | 59.51 | — | — | 45.12 |
| Tanuki | 2× | 119.60 | 60.00 | 30.0 | 26.44 | 26.44 |
| Tanuki | 3× | 123.11 | 58.45 | 29.22 | 15.35 | 15.34 |

Peel counts DRM flips. Tanuki counts intervals between top-screen swaps and
records completed pairs separately. Repeats can count toward either rate.
These figures cannot determine a winner on unique images. At 3× the longest
gap between Tanuki presentations was 211 ms. Neither Tanuki
scale sustained 30 presentations/s outdoors. The two-minute sample excludes
startup and covers one area without battles.

The Tanuki engine (`4b3e45c4164c8e8d291afe8cdc1be0b2`) limits the normal
presentation pool to three pairs, allocates readback storage on demand and
reuses a depth conversion across colour-only draws. It extends the bounded
queue wait to half-rate content at 2× and stops delaying frames that are
already late. The accompanying Panfrost build caps idle large buffers by
size bucket. Two [rapid switching tests](../tools/tanuki3ds/README.md#repeated-live-resolution-changes)
applied all 20 changes and finished with minimum sampled available memory of
283 MiB (threaded) and 289 MiB (unthreaded).

#### Ultra Sun distinct frame comparison, 17 December 2026

On the Plus, each run used the same outdoor save and scripted walk with
audio and the HUD disabled. Both panels were active. Over guest ticks
2220–9420, the [scanout probe](../tools/tanuki3ds/README.md#counting-distinct-images-on-the-plus)
counted distinct top-screen images.

| Renderer | Scale | Distinct images | Distinct FPS |
| --- | ---: | ---: | ---: |
| Peel 0.2.0 | 2× | 3600 | 29.61 |
| Tanuki installed renderer with probe | 2× | 3131 | 26.12 |
| Tanuki experimental texture exchange | 2× | 3238 | 26.99 |
| Tanuki experimental texture exchange | 3× | 1857 | 15.40 |

The opt-in `SPIKE_PANEL_EXCHANGE=1` path avoids two final texture copies.
It missed the 30 FPS target at 3×. With the probe disabled it presented
15.39 FPS including repeats, compared with 15.44 with the probe enabled.
Each configuration ran once. Sampling 200×120 points can miss small
changes and took about 4–5 ms per flip. These results cover walking only.

#### Stencil and synchronization rerun, 17 December 2026

The [stencil experiment](../tools/tanuki3ds/README.md#stencil-only-texture-reads-on-the-plus)
used the same save, input scripts, capture requests and guest tick window.
Five captures per run confirmed movement outside the house. Capture timing
varies, so these checks cannot establish pixel equivalence.

| Renderer | Scale | Distinct images | Seconds | Distinct FPS |
| --- | ---: | ---: | ---: | ---: |
| Peel 0.2.0 | 2× | 3600 | 122.103 | 29.48 |
| Tanuki experimental stencil and sync | 2× | 3307 | 119.971 | 27.57 |
| Tanuki experimental stencil and sync | 3× | 1908 | 120.810 | 15.79 |

Tanuki gained 2.1% at 2× and 2.5% at 3× over the prior texture exchange
runs. Each configuration ran once, so the individual contributions of
stencil processing, synchronization and normal variation remain unknown.
Peel led at 2×. At 3× Tanuki ranged from 15.60 to 15.93 distinct FPS
across twelve consecutive 600-tick intervals, well below 30 FPS.

#### Ultra Sun framebuffer rerun, 17 December 2026

The [framebuffer test](../tools/tanuki3ds/README.md#framebuffer-sampling-and-fullscreen-effects)
kept the stencil and texture exchange options enabled. Both color surfaces
in the diagnostic walk (256×512 and 64×128 before scaling) qualified for
sampling in place. The fullscreen filters remained enabled.

| Renderer | Scale | Distinct images | Seconds | Distinct FPS |
| --- | ---: | ---: | ---: | ---: |
| Peel 0.2.0 | 2× | 3600 | 122.069 | 29.49 |
| Tanuki framebuffer test | 2× | 3522 | 119.907 | 29.37 |
| Tanuki skip threshold 4 | 2× | 3509 | 119.920 | 29.26 |
| Tanuki without cadence delay | 2× | 3511 | 119.819 | 29.30 |
| Tanuki framebuffer test | 3× | 2027 | 120.366 | 16.84 |

Each row used the same outdoor route and tick window as above, once.
Normal pacing gave the highest Tanuki result, about 6.6% above the
prior stencil run at each scale. The small gap at 2× warrants repeated
measurements. At 3× the twelve 600-tick intervals ranged from 16.60 to
17.04 distinct FPS. Checkpoint images verify the route only.

#### Ultra Sun lighting and pacing tests, 17 December 2026

Two alternating pairs of silent 2× runs used the same save, script,
checkpoint requests and [scanout window](../tools/tanuki3ds/README.md#counting-distinct-images-on-the-plus).
Rates below divide the total distinct images counted within individual
runs by their combined duration.

| Renderer | Distinct images per run | Total seconds | Distinct FPS |
| --- | ---: | ---: | ---: |
| Peel 0.2.0 | 3600, 3600 | 244.455 | 29.453 |
| Tanuki early alpha and directional lighting | 3523, 3524 | 239.823 | 29.384 |
| Tanuki with an extra wait and earlier presentation | 3432, 3428 | 239.556 | 28.636 |

At 2×, moving the existing renderer's presentation hold from 23 to
25 ms yielded 28.659 FPS in one run. At 3×, the lighting variant reached
16.786 FPS versus 16.840 previously. Replacing matching-size staging
blits with image copies on the earlier renderer reduced throughput to
7.119 FPS and guest speed to 35.6 ticks/s. Both 3× tests ran once.
The small 2× shader difference from the prior 29.373 FPS gives little
evidence of a gain. These tests used private builds only.

#### Ultra Sun Panfrost layout and output tests, 17 December 2026

Same silent outdoor walk, both panels active, sampled top-screen images
over guest ticks 2220–9420. The default-layout control and Smooth fill
used the previous framebuffer renderer with a private Mesa 25.2.8 build.
The CPU ceiling read 1104 MHz and GPU frequency 800 MHz at spot checks.
Power settings stayed unchanged.

| Configuration | Distinct FPS at 2× | Distinct FPS at 3× |
| --- | ---: | ---: |
| Peel 0.2.0 | 29.204 | — |
| Tanuki Sharp fill | 28.778 | 16.588 |
| Tanuki Smooth fill | 29.317 | 16.719 |
| Sharp fill without large private color target checksums | 28.764 | 16.586 |
| Sharp fill with uncompressed tiled private targets | 26.771 | — |

The two Peel walks showed 7200 distinct images over 246.539 s. The two
2× Smooth fill walks showed 7023 over 239.552 s. The rates overlap across
runs, and the order was not randomized. Each other configuration ran once.
Keep AFBC compression and checksums enabled. The layout log verifies
allocation choices only. No hardware memory traffic counters were sampled.

Peel's display controller scales 800×480 and 640×480 regions to 1024×614
and 1024×768. Tanuki normally draws both enlarged regions on the GPU.
Centering the smaller regions on the Plus without enlarging them yielded
29.524 distinct FPS at 2×. That diagnostic had black borders and is
excluded from the full-size comparison. Peel captures precede the final
hardware scaling step, limiting visual comparisons.

#### Plus hardware display scaling, 17 December 2026

In the paired Tanuki and SDL test build, choose **Game screen → Smooth fill**
with normal lower screen, shader and frame off, and no FPS overlay.
Sharp fill retains the original GPU filter. Overlays, ordinary captures
and unsupported layouts use the full-panel GPU path. Set
`RGDS_PANEL_SCALE=0` before launch to disable hardware scaling.
The display mode stays at 1024×768. The kernel must accept both source
rectangles before the core uses them. On the Plus, the top plane mapped
800×480 at 2× and 1200×720 at 3× to 1024×614 at y=77. The lower plane
mapped 640×480 and 960×720 to 1024×768.

Same silent outdoor route, ticks (2220, 9420], both panels active.
Runs alternated Peel and Tanuki at 2×, followed by one Tanuki 3× walk.
The Tanuki diagnostics used panel exchange, stencil only, sample color
and simple state with the hardware scaler. No direct presentation.

| Core | Scale | Seconds | Distinct images | Distinct FPS |
| --- | ---: | ---: | ---: | ---: |
| Peel A | 2× | 123.186 | 3599 | 29.216 |
| Tanuki A | 2× | 119.773 | 3522 | 29.406 |
| Peel B | 2× | 122.786 | 3600 | 29.319 |
| Tanuki B | 2× | 119.719 | 3522 | 29.419 |
| Tanuki | 3× | 121.353 | 2015 | 16.604 |

Summing each walk's distinct hashes and dividing by combined time
gives 29.412 for Tanuki and 29.268 for Peel at 2×. Tanuki finished
6.480 seconds sooner across the two walks and showed 155 fewer images.
The 0.49% rate advantage is small. Each probe sampled 200×120 RGB
before display scaling, costing about 5.4–5.5 ms for Tanuki at 2×
and 4.7 ms for Peel. The probe affects timing, and these runs do not
establish uninstrumented performance or final panel image quality.
At 3× the previous GPU Smooth fill run reached 16.719. There is no
measured gain at 3× from moving the final resize to the display controller.

#### Ultra Sun lighting shader and screen transfers, 17 December 2026

The [renderer patch](../tools/tanuki3ds/fragment-transfer.patch) requests
level zero for single-level light tables, uses nearest filtering for
one-to-one screen transfers and discards the old private target before a
complete in-bounds replacement on supported drivers. Scaled transfers
retain linear filtering. The driver reported discard support on the Plus.
No GPU memory traffic counters were measured.

Silent on both panels with the previous hardware scaling configuration,
test save, input route and measured guest ticks (2220, 9420]. The two
3× experiments ran between the two 2× pairs. All five checkpoint
requests per run showed the outdoor walk. Images were sampled before
display scaling.

| Run | Scale | Distinct images | Seconds | Distinct FPS |
| --- | ---: | ---: | ---: | ---: |
| Peel A | 2× | 3600 | 123.236 | 29.212 |
| Tanuki A | 2× | 3530 | 119.814 | 29.462 |
| Tanuki | 3× | 2018 | 121.453 | 16.616 |
| Tanuki with additional stencil storage reuse | 3× | 2009 | 120.953 | 16.610 |
| Peel B | 2× | 3600 | 123.169 | 29.228 |
| Tanuki B | 2× | 3552 | 119.819 | 29.645 |

Combined 2× rates were 29.554 for Tanuki and 29.220 for Peel, a
1.14% lead for this sample. Tanuki displayed 7082 distinct images over
239.633 s and Peel displayed 7200 over 246.405 s. The previous Tanuki
pair averaged 29.412. The difference between the two new Tanuki runs
exceeds the improvement over the previous pair. Probe costs averaged
5.40–5.55 ms for Tanuki and 4.66–4.67 ms for Peel. Run order, sampling
overhead and the small sample limit conclusions about the cause.

The 3× results are effectively unchanged from 16.604. The additional
stencil allocation reuse experiment is excluded from the build.

A separate 3× run of the packaged build without hashing or checkpoint
readbacks logged 29.46 guest frames/s, 16.81 drawn/s and 16.79 presented/s
with one presenter drop across the sampled worker windows. Presentation
counts include repeats. This places the main shortfall before presentation.
The test did not isolate specific shader or memory costs.

#### Ultra Sun fullscreen passes on the Plus, 17 December 2026

Two more pairs of the silent, on-screen outdoor route with the same test
save, inputs, five checkpoint requests and top-screen scanout measurement
over guest ticks (2220, 9420]. Both cores ran at fixed 2×. The separate
3× trials used Tanuki with a 1200×720 top source and 960×720 lower source
confirmed in the KMS plane state. The six post-processing draws remained
in place, including the game's smaller effect target.

| Configuration | Scale | Distinct images | Seconds | Distinct FPS |
| --- | ---: | ---: | ---: | ---: |
| Peel A | 2× | 3601 | 123.019 | 29.272 |
| Tanuki A | 2× | 3585 | 119.787 | 29.928 |
| Peel B | 2× | 3601 | 124.070 | 29.024 |
| Tanuki B | 2× | 3586 | 119.854 | 29.920 |
| Texture-sharing experiment, never activated | 3× | 2020 | 121.869 | 16.575 |
| Direct stencil sampling prototype | 3× | 2053 | 120.553 | 17.030 |
| Tanuki with stencil and crop optimizations | 3× | 2040 | 120.103 | 16.985 |

Tanuki delivered 7171 distinct images over 239.641 seconds at 2×,
or 29.924 FPS. Peel delivered 7202 over 247.089 seconds, or 29.147 FPS.
The rate difference was 2.66% and Peel showed 31 more images. The previous
Tanuki pair showed 7082 over 239.633 seconds. The longest gaps between
sampled changes were 104 and 100 ms for Tanuki and 133 and 250 ms for
Peel. Sampling cost roughly 5.2–5.4 ms per Tanuki flip and 4.7 ms per Peel
flip. Small changes can escape the 200×120 sample. These results cover
only this route and include the probe overhead.

At 3× the combined build improved by 2.2% over the previous 16.616 FPS.
Each variant ran once. The stencil prototype finished locally after a
remote disconnect. All five screenshots, full trace and clean exit were
recovered. There is no evidence of a further 3× benefit from the crop
change. See [the renderer notes](../tools/tanuki3ds/README.md) for
conditions on the two optimizations.

Separate diagnostic runs sampled every 29th worker frame. After warmup,
29 baseline and 27 optimized frames had the complete pass sequence.
Timing used CPU wall time and a GPU completion wait at each boundary.
These waits alter tile processing and include driver overhead. The FPS
runs did not include these waits. The medians of the per-frame sums for
stencil setup and both edge draws fell from 10.371 to 8.352 ms. The
setup stage alone went from 2.648 to 0.288 ms. The scene through the
first stencil use remained the largest interval at 43.149 ms after the
change. The three additive draws together took a median 12.899 ms.
They use nonzero weights and accumulate into the previous image.

## Pocket Native

Build from your own dump with the [Pocket Native 0.7.1 kit](https://github.com/whovian64/pocket-native/releases/tag/v0.7.1).
Only install builds you trust. Each `title.so` runs native code on the handheld.

### Where builds go

**The easiest way is to copy the whole `Pocket Native` folder into `roms/3ds/`.**
Keep its name and contents together. Open the 3DS shelf, leave **Game options → 3DS engine** on **Default**
and launch the game. You can skip the kit’s launcher scripts and PortMaster.

For example, the kit supplies both of these files for one game.

```text
roms/3ds/Pocket Native/
├── games/0004000000030700/title.so
└── roms/0004000000030700.3ds
```

The shelf uses the name in the build’s `name.txt` when available. If the same title is already on the shelf,
the original entry keeps its name, settings and play history.

**Already have the ROM?** Save space by copying only the compiled files.

| What you want to add | What to copy from `Pocket Native/` | Where to put it |
| --- | --- | --- |
| One build | The entire numbered folder inside `games/` | Beside the ROM, e.g. `roms/3ds/0004000000030700/` |
| Several builds | The `games/` folder | `roms/3ds/games/` |

Keep each numbered folder intact, including any `vertex/` and `sysdata/` files. The ROM can keep its original
filename. RG DS matches the title ID in its header to the folder name.

### If a game is missing or opens in Tanuki3DS

- **No 3DS shelf?** Enable **Settings → Library → Systems → All systems**.
- **Missing game?** Check that the full kit has both files shown above with matching IDs. A build alone
  needs a separate ROM. The shelf ignores older `game.3ds` copies inside build folders.
- **Wrong engine?** Choose **Pocket Native** explicitly and launch again. RG DS will tell you if the build
  or the OS engine is missing. Copying the kit’s `engine/` to the games folder cannot install the OS engine.
- **Upgrading?** [0.7.0 builds work with 0.7.1](https://github.com/whovian64/pocket-native/releases/tag/v0.7.1).
  For earlier builds, [update the kit and recompile](https://github.com/whovian64/pocket-native/releases/tag/v0.7.0).
  With a separate ROM, RG DS still checks `Pocket Native/pocket-native/games/` and `pocket-native/games/`.
  It searches beside the ROM and one folder up.

### On RG DS OS

Save in the game before quitting. The shared RG DS menu supports captures and quit. Press **L3 + R2**
for Pocket Native’s own layout, frame cap and button settings. RG DS power modes control the clocks.

| Item | Location |
| --- | --- |
| Engine | `/usr/share/rgds/engines/pocket-native` (a development copy in `/data/rgds/engines/pocket-native` takes priority) |
| In-game saves and game settings | `emulators/pocket-native/<title id>/` under the active profile |
| Shared settings for that profile | `emulators/pocket-native/config/` |
| GPU program cache | `userdata/cache/pocket-native` |

See [Build and stage](../tools/pocket_native/README.md#build-and-stage) to include the engine in an OS image.
The 0.7.1 integration still needs gameplay testing on both RG DS models.

### Against Tanuki3DS (Pocket Native 0.6.6)

These measurements cover Mario Kart 7 on the older 0.6.6 build. Both engines ran for 10 minutes with Performance clocks and a 60 fps cap.

| | Pocket Native | Tanuki3DS |
| --- | ---: | ---: |
| Frame rate in races | 57 fps | 60 fps |
| Peak temperature | 70 °C | 74 °C |
| Busy CPU | About 1.3 cores | About 1.6 cores |
| First start | 583 s building 1590 GPU programs, once (235 MB cache) | Warm |

In this run Tanuki3DS held 60 fps. Pocket Native used less CPU and peaked 4 °C cooler.
Only Pocket Native started with a cold shader cache, so the startup times are not directly comparable.

## Vulkan

This section covers the proposed **Tanuki3DS** backend. Tanuki3DS still uses GL. The Vulkan prototype
needed a patched PanVK driver to match GL performance.

The reason to try: on GL the renderer is CPU-bound in the driver (`ctremu:gl0`). A spike
(`tools/tanuki3ds/vkspike`) drew the same 400-draw frame both ways on the RG DS:

| | GL (glthread) | Vulkan, stock PanVK 26.2.5 | Vulkan, patched |
| --- | ---: | ---: | ---: |
| Frame wall time | 10.6 ms | 81.6 ms | 9.9 ms |
| GPU vertex-tiler | 6.4 ms | 153 ms | 8.0 ms |
| Process CPU per frame | 14.0 ms | 7.8 ms | 9.6 ms |
| Busiest thread | 5.7 ms (plus `gl0`) | 7.8 ms | 9.6 ms |

- Stock PanVK on Bifrost turns every `vkCmdDrawIndexed` into an indirect five-job GPU chain.
  `tools/engine_patches/panvk-direct-indexed.patch` draws directly: `PANVK_DIRECT_INDEXED=1`, plus
  `PANVK_VARYING_SLAB_KB=1024`. Indices must be written before the draw is recorded.
- Pictures match GL, and 8.5 minutes ran without a GPU fault.
- The gain is 31% less total CPU, not a faster critical thread. One recording thread holds about 650 draws a frame at
  60 fps; Mario Kart 7 has a median of 346 and a p99 of 465.
- The next cost is PanVK's per-draw descriptor re-emission (about 18 µs a draw).

### Backend design

For whoever builds it:

- A function table in `gpu.c` picks `renderer_vk.c` or `renderer_gl.c` (`RGDS_3DS_RENDERER=vulkan`, default `gl`).
- Keep the shader generators and rewrite their GLSL 330 to 450 by text (`vkspike/vk_glsl.c`). Cache SPIR-V on disk:
  glslang takes about 14 ms a shader.
- Keep GL's memory layout (positive viewport, front face clockwise, depth folded to 0..1), so copies need no flips.
- Map GL's `COPY` logic op to no blending and no logic op, or every opaque draw runs a blend shader.
- Record on the renderer thread, never the emulation thread.
- Upload textures outside the render pass; give an already sampled texture a new image version.
- Present by exporting each screen as a dma-buf into the existing GL present thread (tested: 0 pixels differ). PanVK
  has no displays of its own (`VK_KHR_display` is absent).

## Open work

- Try [updates, extra content and mods](#updates-extra-content-and-mods), [cheats](CHEATS.md#nintendo-3ds),
  [automatic resolution](#automatic-resolution) and the wider [local play](#two-player-local-wireless-preview) on
  handhelds, with an update and extra content of your own.
- Test the [compiled geometry shaders](../tools/tanuki3ds/README.md#geometry-shaders) in a scene that leans on them. On the RG DS they are about 3 to 4 times faster per primitive, but no tested game gains frames.
- Vulkan backend: offscreen renderer, textures and framebuffers, present, pipeline cache, then A/B against GL.
- Turn the `SPIKE_*` variables into real settings and debug-only switches.
- Verify 3D Land mono rendering in later levels, cutscenes and after loading states.
- Track [Pocket Native settings and version checks](ROADMAP.md#ds-and-3ds) and [hardware testing](ROADMAP.md#verify-on-hardware).
