# Nintendo 3DS

The 3DS shelf runs our fork of Tanuki3DS. A game the owner has recompiled with Pocket Native can run that build
instead.

[Engines](#engines) · [Tanuki3DS](#tanuki3ds) · [Performance](#performance) · [Pocket Native](#pocket-native) ·
[Vulkan](#vulkan) · [Open work](#open-work)

## Engines

| | Tanuki3DS | Pocket Native |
| --- | --- | --- |
| Kind | Emulator with a JIT | Games recompiled ahead of time to ARM64 |
| Source | [Tanuki3DS-rgds](https://github.com/kleinrein/Tanuki3DS-rgds), branch `rgds`, GPL-3.0 | Fork of [Pocket Native](https://github.com/whovian64/pocket-native) 0.6.6, MIT, Rust |
| In the OS image | Always (a build without it must pass `--no-3ds`) | Only when staged |
| Save states | Yes | No |
| Used for | Every game without a build | A game with a build, unless set otherwise |

**Game options > 3DS engine** picks per game: Default / Tanuki3DS / Pocket Native (`engine_3ds`, unset prefers a
build). The two keep saves apart, so switching engines does not carry progress across.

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
- Graphics → Internal resolution offers 1×, 1.25×, 1.5×, 1.75×, 2×, 2.25×, 2.5×, 2.75× and 3×. With the matching launcher,
  runtime and Tanuki engine, Apply changes the running game and saves the choice per title.
  The emulator keeps the current resolution when loading a checkpoint saved at another scale.
  Integer saves use format 2. Fractional saves use format 3 and require an updated engine.
- Circle Pad Pro and C-stick: right stick, L2/R2 as ZL/ZR (not verified with a game).
- "Preparing graphics" card while the first shaders build. A new Mesa empties the shader cache once.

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

The owner rebuilds each game from their own dump with Pocket Native's kit (PC) or Android app. We ship the engine and
no game, build or shader list.

### Where builds go

Copy the kit's output folder `Pocket Native` into the 3DS games folder as it is:

```
roms/3ds/Mario Kart 7.cci                                                 the game on the shelf (unchanged)
roms/3ds/Pocket Native/pocket-native/games/0004000000030700/title.so      the kit's build of it
```

- Also found: `pocket-native/games/<title id>/` and `games/<title id>/`, and the same one folder up.
- A build is matched by title id (NCSD media id at 0x108, NCCH program id at 0x118).
- The kit's `games/<id>/game.3ds` copy, launcher scripts and program are unused. The shelf skips build folders.
- The build must come from the same kit version as the engine (0.6.6). There is no version check.

### On RG DS OS

The engine drives both panels with the system Mesa (Panfrost, GLES 3.1), our pad and both touch screens, and needs no
DRM lease. The launch plan is `runtime/pocket_native.py`.

| Item | Place or behaviour |
| --- | --- |
| Engine | `/usr/share/rgds/engines/pocket-native`, or `/data/rgds/engines/pocket-native` first |
| Saves and settings | `emulators/pocket-native/<title id>/`, per profile |
| GPU program cache | `userdata/cache/pocket-native` |
| Game menu | No checkpoints (`RGDS_NO_CHECKPOINTS`): games save themselves, Home quits |
| Clocks | Our power modes; Pocket Native's Power row does nothing |
| Its own menu (L3 + R2) | Layout, frame cap, per-game settings, button mapping |

Our fork adds only `frontend/src/rgds.rs`, which speaks the shared game menu. Build and stage:
[tools/pocket_native/README.md](../tools/pocket_native/README.md).

### Against Tanuki3DS

Mario Kart 7, 10 minutes, Performance clocks, frame cap 60 (Pocket Native's handheld default is 30).

| | Pocket Native | Tanuki3DS |
| --- | ---: | ---: |
| Frame rate in races | 57 fps | 60 fps |
| Peak temperature | 70 °C | 74 °C |
| Busy CPU | About 1.3 cores | About 1.6 cores |
| First start | 583 s building 1590 GPU programs, once (235 MB cache) | Warm |

So it is not a speed win where Tanuki3DS already runs at full speed. It may help games Tanuki3DS cannot hold, heat in
long sessions, and battery with the 30 fps cap. Screenshots carry no layout or frame, and our shaders and frames do not
apply.

## Vulkan

**Verdict: viable only with a patched PanVK; the backend is not built.** GL stays the renderer.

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

- Vulkan backend: offscreen renderer, textures and framebuffers, present, pipeline cache, then A/B against GL.
- Turn the `SPIKE_*` variables into real settings and debug-only switches.
- 3D Land's heavy refresh takes about 21 ms, so its 30 fps is unevenly paced.
- Publish the Pocket Native fork (`build.sh` expects `kleinrein/pocket-native-rgds`), then add a kit version check.
- Pocket Native is not verified by hand play or on the RG DS Plus; frame cap is not set from our menu.
