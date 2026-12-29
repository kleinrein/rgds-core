# Performance

How performance is measured on the handheld, the current numbers, and what not to try again. For a single repeatable DS
score see [IMPECCABLE.md](IMPECCABLE.md); 3DS numbers are in [3DS.md](3DS.md).

[Measure](#measure) · [DS frame rate](#ds-frame-rate) · [DS latency](#ds-latency) · [Power and heat](#power-and-heat) ·
[PSP](#psp) · [What made DSCore fast](#what-made-dscore-fast) · [Don't retry](#dont-retry)

## Measure

### Rules

- Work on a copy of userdata. A trial must never write the owner's saves or resume points.
- Hold the session before taking the panels: `os/device-bench/session_hold.sh on|off` (RAM only).
- Launch as the launcher does (`real_trial.sh`). An SSH shell has four CPUs, a hand run rarely opens the menu.
- Start every run from the same temperature and the same state.
- Compare frames drawn or presented in a fixed time, not windows of N frames.
- The budget is 16.7 ms a frame. "Game fps" is emulated frames a second, not panel flips.

### Tools

| In `os/device-bench` | Measures |
| --- | --- |
| `run_game.py` | A hand run through the release's own launch plan |
| `real_trial.sh` | A launch as the launcher does it, from a saved state |
| `game_latency.py`, `press_to_flip.py`, `press_to_change.py` | Button press to page flip |
| `flips.py`, `hitchmap.py`, `cadence_stats.py`, `cadence_lock.py` | Flips, hitches and frame pacing from `DS_CADENCE_LOG` |
| `pace_trial.sh`, `stall_trial.sh` | One latency or stall trial |
| `boost_trial.sh` with `mkrun.py` | Clock arms on an input replay (`--replay` also fixes the DS clock) |
| `power_trial.py` | What a power mode does to a running game, per system |
| `rgds_prof.c`, `rgds_prof_report.py` | CPU samples per thread and function |
| `kbench.c` | Kernel path costs |

`dsperate-headless` (built from `dscore/`) runs a game without a display, for comparing frame dumps.

### Engine switches

| Variable | Effect |
| --- | --- |
| `DS_PROFILE=1` | Time per emulation stage and the slowest frames |
| `DS_GPU_TRACE=N` | GPU submit, latency and draws, every N frames |
| `DS_HIRES_DEBUG` | Composition, GPU waits, capture and deferrals |
| `DS_CADENCE_LOG=<path>` | One line a frame and one per page flip |
| `DS_CADENCE_HASH=1` | Adds a picture hash to the cadence log |
| `DS_PRESENT_PROFILE=1` | Present cost per window or panel (`DS_PRESENT_FINISH=1` splits GPU time from the swap) |
| `DS_JIT_CHURN` | Recompiler invalidations and retranslations |
| `DS_RENDERER_SYNC` | Presents on the emulator thread |
| `DS_RGDS_SINK` | Forces the video sink (`renderer` or `auto`) |
| `DS_PACE_LEAD=<refreshes>` | How long a frame may take, start to swap, before the display lock lets go: 2.5 with HD 2D, else 2 |
| `DS_PACE=free` / `display` | Free-running pacer or display phase lock; `DS_PACE_BAND=<ms>` sets the starting margin |
| `DS_FRAME_EDGE=vblank` | Frames end at line 192 (the launcher's default) |
| `DS_ADAPTIVE=0` | No native fallback in heavy 3D |
| `DS_LEAN_SKIP` | Leaves polygons out: 1 opaque, 2 cut-out, 8 translucent, 16 shadows |
| `DS_LEAN_FLAT` | 1 flat colour, 2 no texture |
| `DS_LEAN_MSAA=0` | Needed on a host, or the direct-frame path never runs |
| `DS_LEAN_NODISCARD`, `DS_LEAN_HALFPX` | Shader variants, see [Don't retry](#dont-retry) |
| `DS_HIRES_DUMP=F:N` | Writes N frames from frame F to `/tmp/hd/`, to compare renderers byte for byte |
| `DS_LID_PULSE=0` | No synthetic hinge pulse after a host suspend (the launcher sets it) |

The `DS_GPU_TRACE` latency ends when the first reader asks, not when the GPU finished. It has a floor of about 4.3 ms,
and the driver's timestamp queries report nothing, so only figures well above the floor are GPU time.

## DS frame rate

### Games

Standard RG DS, shader off, frameskip 0, audio muted, first 40 s after boot. Measured on stock Linux, before RG DS OS,
and not re-run since.

| Game, scene | Native | 2x | 2x adaptive | Limit |
| --- | ---: | ---: | ---: | --- |
| Mario Kart DS, race checkpoint | 60 | 60 | 60 | 4x: 52, 5x: 35 |
| Mario Kart DS, Cheep Cheep Beach lap 3, Blooper ink | 60 | 56 | 60 (min 56) | GPU, about 18 ms a frame at 2x |
| Metroid Prime Hunters, intro | 60 | 60 | 60 | |
| Kingdom Hearts 358/2 Days and Re:coded, intros | 60 | 60 | 60 | |
| Golden Sun: Dark Dawn, intro | 60 | 56 | 56 | 53-54 in the 3D cutscene |
| Zelda: Phantom Hourglass, intro | 60 | 54 | 54 | Display capture keeps the CPU rasterizer on |
| Zelda: Spirit Tracks, intro | 60 | 47 | 48 | Same, about 13 ms of CPU raster a frame |
| COP: The Recruit, intro | 41 | 45 | 45 | CPU at every scale |
| Hotel Dusk: Room 215 | - | - | - | Crashed during boot in that build |

### 5x, 22 December 2026

Mario Kart DS from a starting-line state, no input, screen filter off, adaptive off, GPU held at 800 MHz, about 20 s a
run. Standard RG DS, 0.9.4.2's engine against the DSperate 4.6.0 merge with fog by polygon. Work is emulation time a frame.

| Setting | Old work p50 / p90 | New work p50 / p90 | New interval p50 / p99 |
| --- | ---: | ---: | ---: |
| 5x | 21.0 / 23.1 ms | 12.5 / 13.1 ms | 16.7 / 16.8 ms |
| 5x with HD 2D | 23.9 / 26.4 ms | 13.9 / 16.9 ms | 16.7 / 33.2 ms |

GPU time alone on the RG DS Plus, at 5x: starting grid 22.6 to 13.3 ms, desert 19.1 to 8.8 ms.
Other games and full races have not been measured at 5x.

Checked again on the RG DS Plus with the installed version (22 December, kernel #27, 2D filter Native, 22 s a run, 57-63 C):
4x at 1024x768 took 12.3 / 12.8 and 10.1 / 12.1 ms, 5x 10.9 / 13.2 ms. Every counted frame was locked to the display and
no interval was over 33 ms.

The same scene on the RG DS Plus, CPU limit 1608 MHz, from 52 °C (it reached 72 °C by the last run):

| Setting | Old work p50 / p90 | New work p50 / p90 | New interval p50 / p99 |
| --- | ---: | ---: | ---: |
| 5x | 20.3 / 23.9 ms | 12.2 / 13.8 ms | 16.7 / 17.0 ms |
| 5x with HD 2D | 25.2 / 27.1 ms | 17.0 / 19.5 ms | 17.1 / 33.0 ms |

These three tables were taken with the game held to three CPUs, which a real launch is not. With all four (RG DS Plus, same
scene, final build of the day, GPU held at 800 MHz, 64-69 C, two runs of 11 s each):

| Setting | Work p50, each run | Work p90, each run | Frames that never reached the upper / lower panel |
| --- | ---: | ---: | ---: |
| 5x | 9.7, 11.8 ms | 13.1, 13.2 ms | none |
| 5x at 1024x768 (forced) | 15.4, 12.5 ms | 17.4, 14.2 ms | none; one interval over 33 ms in the first run |
| 4x with HD 2D | 12.8, 13.0 ms | 14.7, 14.9 ms | 6-8 % / 8-9 % |
| 5x with HD 2D | 13.5, 14.1 ms | 15.1, 15.9 ms | 21-23 % / 29-42 % |

**5x with HD 2D is not 60 fps on the screen.** The game runs at full speed, but the GPU has no time left for the HD pass, so
about 47 pictures a second reach the upper panel. The interval figures do not show this: read "frames not presented" in
the engine's log. The HD 2D rows above were judged by interval alone, on the RG DS too.

The renderer built with GCC and its profile against the clang build that `make image` used until this day (and that 0.9.4.2
has): 11.3-11.4 against 9.9-11.9 ms typical at 4x and 5x, so no difference in this scene, which waits for the GPU.
Games limited by the CPU have not been compared.

Write `DS_CADENCE_LOG` and `DS_FRAME_SERIES` to `/tmp`. The game thread writes them, and on the card one write held a frame
for up to 3 s while the card was busy.

### 1024x768 composition on the RG DS Plus, 22 December 2026

On by itself at 4x with the 2D filter on Native; every other setting stays at 640x480, and so does the RG DS.
`RGDS_PANEL_WIDTH=640` or `1024` forces a size. Mario Kart DS, CPU ceiling 1608 MHz, about 11 seconds a run.
Emulation time a frame, typical / 90th percentile:

| Setting | 640x480 | 1024x768 |
|---|---|---|
| 4x, starting grid (two runs each) | 12.8 / 14.8, 11.5 / 12.9 ms | 11.6 / 12.8, 11.0 / 12.7 ms |
| 4x, desert | 12.6 / 13.0 ms | 12.4 / 12.8 ms |
| 5x, starting grid | 13.0 / 13.6 ms | 17.2 / 18.5 ms |
| 4x with HD 2D, starting grid | 14.7 / 17.6 ms | 19.8 / 21.2 ms |

A 52-second run at 4x and 1024x768 kept all 3,097 frames locked to the display and ended at 64 C. The 5x and HD 2D rows
were taken before the single-pass 4x copy, which does not change 5x. Full races and other games are not measured.

Crisp at 4x and 1024x768 took 20.8 / 21.9 ms, so it stays at 640x480. There, filtering only the lines that changed on
the second screen and only the 3D lines with 2D on them brought it from 21.3 / 23.0 to 16.6 / 18.6 ms, and HD 2D at 4x
from 18.1 / 20.0 to 17.4 / 18.6 ms (one run each, on a handheld already at 68-71 C). The pictures were compared in 72
cases (two scenes, 3x to 5x, both sizes, every filter): 71 were identical. HD smooth at 3x differed in 14 bytes; in 24
more runs a build the older engine gave a few differing pixels 5 times and the new one 2 times, so it is older than this.

### Rumble Pak games, 22 December 2026

Super Princess Peach on the RG DS Plus at native resolution, a scene that vibrates for about six seconds, two runs each:

| Engine | Emulation time, typical / 90th percentile | Intervals over 33 ms |
|---|---|---|
| 0.9.4.2 | 9.0 / 34.1, 9.5 / 34.9 ms | 81, 98 |
| With the cartridge slot fix | 6.8 / 8.9, 6.9 / 8.8 ms | 0, 0 |

### 2.5x and 3x

Mario Kart DS on RG DS OS, a parked kart on a fogged course, adaptive off, one run a setting (compare loosely). 2.5x
renders 640x480, one rendered pixel per panel pixel; 3x renders 768x576 and samples it down.

| Setting | 3x fps | 2.5x fps |
| --- | ---: | ---: |
| No filter | 56.5-58 | 59.7 |
| DS Classic | 55 | 58.2 |
| HD smooth | 52 | 56.9 |
| HD smooth + DS Classic | 43 | 47.9 |
| Heavy scene | 37.5 | 46.8 |

At 2x, HD smooth with DS Classic runs at 59.9.

- GPU time is frame time: the line-0 join waits for the 3D image, so over about 11 ms of GPU work misses the frame.
- The 3D fragment shader is the GPU's limit, about 6 cycles a pixel on the Mali-G52. Translucent polygons are the
  largest share of a heavy scene.

### Mario Kart DS starting grid, 14 December 2026

The RG DS OS replay starts from the copied AMCE line-up state at frame 13,343 and holds A. To reproduce the input,
run `python3 dscore/tools/mkdsin.py race.rec 19000 k13343:1:5000`. The player seeks past the saved frames.
Both GCC 13.3 PGO builds used the same launch plan, an 800 MHz GPU floor, fixed scale, filters off, no rewind and
no adaptive fallback. Count emulated frames starting in seconds 1 through 13 (12 seconds total) in `DS_CADENCE_LOG`.
These are short race samples. The parked kart and Blooper ink measurements above cover different scenes.

| Device | Scale | Before (fps) | After (fps) |
| --- | ---: | ---: | ---: |
| RG DS | 3x | 59.83 | 59.92 |
| RG DS Plus | 3x | 59.67 | 59.67 |
| RG DS | 4x | 43.08 / 43.08 | 51.17 / 50.83 |
| RG DS Plus | 4x | 45.17 / 44.92 | 56.42 / 55.67 |

The second 4x pair reversed the build order. Starting temperatures were 55–56 °C except for the first optimized
Plus run at 51 °C. At 3x both builds were already near the display limit.

The opaque shader specializes a draw only when all its polygons use modulation. Mixed draws retain the general
shader and the original order. Non-repeating textures clamp the polygon's coordinate limits at the vertex stage,
which removes a second clamp per fragment. The separate empty-pixel pass can be skipped on a covered rear plane.
This last optimization did not apply to the sampled grid, which cleared to alpha zero.

For the accuracy check, compare separate runs with `DS_HIRES_DUMP=120:12` and `DS_HIRES_DUMP=430:12`.
All 24 frames at 3x on the standard unit and 24 at 4x on the Plus matched the baseline byte for byte, including
the full 3D buffer and both screens before and after enhancement. Both [raster rules](RASTER_RULES.md) backgrounds
passed all 16 cells under lavapipe with the usual edge and rounding allowances.

### Follow-up on the Plus at fixed 4x

The next build averaged **58.83 and 58.58 fps** over the same 12-second window. The previous build ran between
those trials at 55.58 fps. The top panel missed 15 and 17 refreshes respectively, down from 53 (flip intervals
above 25 ms). Adaptive resolution stayed off. The renderer produced 1024×768 images throughout. A separate
run with the CPU governor set to `performance` at the same frequency limits reached 58.75 fps.

In a 2,400-frame run, seconds 1–40 averaged 58.92 emulated fps and 58.90 / 58.85 flips per second. Both panels
held 60 from seconds 25–40. The first five seconds averaged 56 emulated fps. Holding A without steering leaves
much less geometry in view later in this replay, so these results do not establish 60 fps for a full lap.

- The mode 0 fast path now requires full polygon alpha and binary texture alpha. The texture supplies the alpha
  test result directly, and surviving pixels are opaque.
- On frames with a resolve pass, shadows that cannot fail the alpha test can use early depth and stencil tests.
- The single-sample fog pass uploads each density interval as a starting value and signed slope. It blends two
  channels per 32-bit word with integer arithmetic.

The new build matched the previous one byte for byte in both 12-frame windows at 4x, including both screens and
the 3D buffer. The two raster-rule backgrounds also matched, as did additional runs with descending fog density,
alternating minimum and maximum densities, and alpha-only fog.

### Smooth 3D on the Plus, 17 December 2026

The compositor averages four RGB666 samples with one packed sum when their alpha values match. At 3×–5× it
can also write fully opaque rows directly in panel order, then restore the 2D overlay. Scroll, master brightness,
partial coverage and more complex layer effects still take the general path.

Both builds include the geometry handoff change below. This is a direct DSCore run from the AMCE Mario Kart
state at frame 1,340 (`dscore/scenes/mkds.dss`), with no input, performance governor, 800 MHz GPU, dual KMS,
smooth 3D on, fixed scale, rewind and frameskip off. Count frame starts in the eight seconds beginning at
frame 120 of the run. Count gaps above 25 ms on panel 0 over matching frames 120–659 in `DS_CADENCE_LOG`.
The mean elapsed time from frame start to presentation handoff includes waits.

| Scale | Emulated fps before / after | Mean ms before / after | Panel gaps before / after |
| --- | --- | --- | --- |
| 3× | 58.25 / 59.63 | 16.05 / 14.02 | 14 / 4 |
| 4× | 56.63 / 58.50 | 17.25 / 15.56 | 31 / 13 |
| 5× | 53.63 / 56.38 | 18.50 / 16.78 | 62 / 32 |

These are single short runs. At each scale the four frames from `DS_HIRES_DUMP=100:4` matched byte for byte
across builds, including the 3D buffer, native and enhanced screens. The dumps precede the measurement window.

### Mario Kart DS on the Plus at fixed 4×, 17 December 2026

A full native screen now expands one row at a time directly into the panel buffer. On the Plus this avoids
writing and rereading a 1024×768 canvas (6 MiB per frame). The bridge still sees the completed image and
its actual pitch before the flip. Filtered, rotated, inset and manual views keep their previous paths.

Releasing the launcher for direct tests can reset the CPU ceiling to 1.104 GHz even with the performance
governor selected. The earlier smooth 3D and HeartGold comparisons on this date did not verify that ceiling.
For these runs we applied the Performance CPU and GPU clock settings after taking the displays, targeting
1.992 GHz CPU and 800 MHz GPU. We sampled both clocks at each endpoint and left thermal limits alone.

Load the FreeBIOS AMCE starting grid at frame 13,343. Generate the replay with
`python3 dscore/tools/mkdsin.py race.rec 19000 k13343:1:5000`. Run 900 frames on dual KMS with audio on,
no microphone, frame skipping off, `DS_FRAME_EDGE=vblank DS_PACE=display DS_DIRECT_PRESENT=1 DS_REWIND=0`
and `RGDS_VK_SCALE=4 RGDS_3D_SMOOTH=1 DS_ADAPTIVE=0`. Use seconds 1–13 relative to frame zero in
`DS_CADENCE_LOG`. Count frame starts, measure start to handoff including waits, and count consecutive
flip intervals above 25 ms separately for each panel. The replay holds A without steering and covers the
start of the race. It cannot establish a sustained lock over a lap.

| Run order | Emulated fps | Mean / p99 work (ms) | Frames over 16.715 ms | Panel 0 / 1 gaps |
| --- | ---: | ---: | ---: | ---: |
| Direct expansion | 59.75 | 11.74 / 17.99 | 21 | 3 / 3 |
| Previous | 59.00 | 14.21 / 18.95 | 102 | 12 / 11 |
| Previous | 59.08 | 13.94 / 19.15 | 78 | 10 / 10 |
| Direct expansion | 59.58 | 11.91 / 17.39 | 16 | 5 / 5 |

The last run finished at 1.800 GHz CPU and 68.75 °C. All other endpoint readings were 1.992 GHz.
No mailbox drops were logged. A separate test hook hashed every third image before adding occasional test
overlay pixels. All 65 samples on each panel matched between builds, excluding pitch padding.

Deferring compilation with `DS_JIT_WARM=2` increased opening frame work. Vulkan's existing fragment store
path beat `DS_LEAN_COPYOUT=1`. A wider initial pacing margin, immediate starts after a predicted late
frame, and caching unchanged map regions gave no consistent improvement in panel cadence. Defaults remain
unchanged for those paths.

### Desert Hills full race on the Plus, 17 December 2026

The enhanced screen can now use the snapshot worker to write directly into an idle KMS buffer.
This removes a 640×480 copy on the present thread. A busy lane, unavailable buffer, padding,
rotation, filters or extra views keep the staging path. The bridge receives the finished image
before the flip. Set `DS_STAGE_ENHANCED=1` to force staging. All 148 sampled panel hashes matched
in a separate 220-frame A/B check with queue drops disabled and a test overlay.

Two temporary benchmark builds steered from the lower screen every 12 frames and reached the
results screen. The steering logic is absent from the regular build. The input streams matched
through frame 10,043 and then diverged. Generate the first run's controls with
`python3 os/device-bench/dsin.py race.dsin 25703 < os/device-bench/desert-hills.input`.
Use the FreeBIOS AMCE lineup state at frame 13,343, `--replay race.dsin --frames 11700 --stats-from 60`,
and the fixed 4× settings above. Verify the finish visually because a replay can drift. Reapply
the selected system Performance preset after borrowing the displays. Setting only the clock limits
leaves the direct session's lower thermal thresholds active.

The comparison window covers frames 60–11,319 from the countdown through the first run's finish.
Gaps count flip intervals above 25 ms per panel. Temperatures are the first CPU sensor readings.
The different starting temperatures, clock throttling and route variation limit comparisons.

| Run | Start °C | Emulated fps | Mean / p99 work, ms | Panel 0 / 1 gaps |
| --- | ---: | ---: | ---: | ---: |
| Staged, live steering | 60.0 | 59.48 | 11.36 / 19.52 | 100 / 100 |
| Direct, live steering | 52.5 | 59.74 | 10.47 / 17.53 | 49 / 50 |
| Direct, regular build with recorded input | 61.7 | 59.72 | 11.10 / 17.67 | 52 / 52 |

The regular build reached results in 3:07.198. Approximate lap rates were 59.91, 59.88 and
59.40 fps. Lap three accounted for 39 of the 52 long intervals on each panel. The longest interval
was 50 ms. Six frames per panel missed a busy presentation lane over the entire 11,700-frame run.
The upper present thread's mean copy stage fell from 1.135 to 0.027 ms. The snapshot worker still
writes the pixels. The table uses cadence start through handoff, including input polling.

For a closer look, set `DS_CADENCE_LOG=race.cad DS_FRAME_SERIES=race.ms` and run
`python3 os/device-bench/frame_spikes.py race.cad race.ms --start 60 --end 11320`.
The series measures work from emulation through handoff, excluding input polling. The last three
columns give 3D wait in ms, present lane wait in ms and cumulative JIT blocks. GPU wait overlaps
CPU work. On the regular build, frame 85 translated 328 blocks with 0.24 ms of GPU wait. Frame
8,679 took 44.21 ms with 36.02 ms of GPU wait, zero lane wait and no new JIT blocks. A replay
of the same controls shows a large fireball at this point. The precise Vulkan pass responsible
has not been isolated. Of 103 lap-three work samples over 16.715 ms, 97 included over 4 ms
waiting on 3D. CPU frequency also dropped as the device warmed. This run did not sustain 60 fps.

### Filter and HD costs

| Item | Cost on the RG DS |
| --- | --- |
| Crisp 2D scaling, Mario Kart ink scene at 2x | 56.1 fps against 60.0 native pixels (58.8 with adaptive) |
| HD reconstruction, both screens | 2.1-3.6 ms of GPU |
| HD smooth reconstruction, both screens | 3.2-6.0 ms of GPU |
| HD outline rules, New Super Mario Bros. title at 3x | 11.6 ms of work a frame against 11.8 with the old corner rules |
| HD at 1x, Castlevania: Dawn of Sorrow | 59.69 fps, against 59.46 with native pixels |
| Screen filter with 3D upscaling | Two more GPU passes; Mario Kart hand-off 15-17 ms at high resolution against 10 native |

### Rewind

Each rewind moment (every 2 s) copies about 6 MB of machine state on the emulation thread. It costs about 8-9 ms mean
(19-25 ms worst), measured in Mario Kart DS 2x on the RG DS Plus.

That is enough to drop a heavy frame, so Rewind is off unless **Settings > Library > Rewind** is on (ui.ini `rewind=1`).
Off, the launcher passes `DS_REWIND=0` to DSCore and `RGDS_PLAY_REWIND=0` to Play; an explicit `DS_REWIND` wins.

### Balanced game boost

Under Balanced, `simple_ondemand` leaves the Mali at 400 MHz in upscaled DS games, because it works in short bursts.
So while a DS game runs above 1x, the runner writes `session/power-boost`: GPU held at 800 MHz, CPU free to reach
1992 MHz, Balanced's 70/75 °C trips. Saver and Performance ignore the marker.

Mario Kart DS 2x with DS Classic on the RG DS Plus, 80 s replay, adaptive off, 50 °C start, two runs each. A hitch is a
flip more than 25 ms after the last.

| Clocks | fps shown | Hitches in 70 s |
| --- | ---: | ---: |
| Balanced without boost | 58.96 / 59.20 | 73 / 56 |
| GPU held at 800 MHz only | 59.17 / 59.00 | 58 / 70 |
| CPU up to 1992 MHz only | 59.58 / 59.31 | 29 / 48 |
| Boost (both) | 59.52 / 59.54 | 33 / 32 |
| Performance mode | 59.52 / 59.41 | 33 / 41 |

The hitches that remain are heavy 3D stretches (1,200-1,500 polygons, 17-18 ms a frame). There the emulation thread
waits at the VBlank cut for engine A's last batch and the compose, a serial tail. The boost's battery cost is not measured.

## DS latency

RG DS OS, 2x, display phase lock, VBlank frame edge. Times are from a button press to the completed flip of the frame
whose poll read it.

| Run, through the launcher, menu opened mid-run | Before menu | After menu |
| --- | ---: | ---: |
| Mario Kart DS 2x, filter 21 (4 runs) | 33.6-42.2 ms | 35.9-39.6 ms |
| New Super Mario Bros 3x, HD smooth (2 runs) | 29.2, 31.8 ms | 26.6, 32.5 ms |
| Mario Kart DS 2x, no filter (hand run, 4 CPUs) | 26.9 ms | 26.9 ms |

| Hand run from one saved state | Result |
| --- | ---: |
| NSMB HD smooth, read to flip | 19.3 ms |
| NSMB pause menu, press to the flip that answers it | 43.9 ms |
| Mario Kart filter 21, read to flip | 26.4 ms |

### Display phase lock

RG DS OS launches DSCore with `DS_PACE=display`: one emulated frame per panel refresh, each started as late as it can
still make the flip. The arithmetic is in `phase_lock.h`, covered by `dscore/tests/phase_lock_test.cpp`.

- The lock frees itself over 2 refresh periods of lead and relocks under 1.8, or after repeated missed ticks.
- Flips carry their frame number, and the menu's return resets the lock.
- Present-lane waits are not counted as frame cost, by the lock or by adaptive resolution.
- A screen filter costs about 11 ms of latency here (about 38 against 27 ms).

### Present paths

Without a filter or HD 2D, DSCore page-flips through KMS itself (`video.sink = auto`). With either, it keeps the SDL
renderer, because they are GPU passes there.

The direct path composes on the CPU (2.3 ms a panel, no GPU job between a frame and its flip) and presents as a
mailbox: a frame queued longer than `DS_KMS_MARGIN_MS` (2 ms) behind a pending flip is dropped. On the renderer path,
any Mali job takes 2.5-4 ms from submit to completion whatever its size.

### Real launches

The launcher's session is pinned to CPUs 0-2, but a game gets all four (`all_cpus()`). With three, DSCore pins no
threads and its present threads compete with emulation. RG DS Play with a pinned main loop is the exception.

## Power and heat

### Power modes

Three global modes (`system.ini` `power=`), for every system and the menu. Balanced is the default.

| Mode | CPU floor to cap | GPU floor to cap | Governors | Passive trips |
| --- | ---: | ---: | --- | ---: |
| Battery saver | 408-1416 MHz | 300-600 MHz | dynamic | 70/75 °C |
| Balanced | 1104-1608 MHz | 400-800 MHz | dynamic | 70/75 °C |
| Performance | 1992 MHz | 800 MHz | `performance` | 80/85 °C |

1608 MHz is the fastest CPU step below the 1.15 V of 1800 and 1992 MHz. While an upscaled DS game runs, the GPU floor
is also raised: see [Balanced game boost](#balanced-game-boost), and `gpu_floor=0` in `performance.ini` or
`RGDS_GPU_FLOOR=0` to opt out.

### Per system

fps / battery net current in mA, 25 s runs from save points, on USB, one run a cell. Positive is charging; compare
differences, not absolutes.

| Game | Saver | Balanced | Performance |
| --- | ---: | ---: | ---: |
| Mario Kart DS 2x, DS Classic | 56.9 / -114 | 58.0 / -180 | 57.4 / -232 |
| Mario Kart 7 | 59.9 / -98 | 60.0 / -142 | 60.0 / -227 |
| OutRun 2006 (PSP) | 24.5 / +153 | 38.5 / +60 | 40.9 / -9 |
| Mario Kart 64 | 51.5 / +121 | 51.6 / +45 | 53.4 / +37 |
| Crash Team Racing (PSX) | 59.1 / +171 | 58.5 / +164 | 59.8 / +114 |
| 2048 Advance (GBA) | 59.7 / +187 | 59.9 / +175 | 59.9 / +130 |

- Performance pays 50-130 mA for little in short cold runs. It matters in long play: Mario Kart DS held 57 fps for ten
  minutes at an 80 °C trip, against 54.3 by minute 9 at 70 °C.
- No mode shows less input lag than another.
- Not measured: unplugged battery life, long play in other systems, shell temperature at 80 °C.
- Back-to-back 2x runs with a filter reach 70 °C in about 3 minutes, and the CPU cap then falls to 1104-1800 MHz.

## PSP

OutRun 2006 races, the heaviest PSP case measured. The game runs at full speed with frame skip 1 + auto, so the numbers
are per drawn frame.

| Build, Performance mode, 90 s | Drawn frames |
| --- | ---: |
| Image Mesa 25.0.7 with LTO and PGO, usual race | 4176-4347 |
| Same, slow scene | 3306-3385 |

A 300-frame window of the heaviest usual stretch takes about 27 ms a frame. Results are bimodal: the input script
sometimes lands in a different mode (dust on sand), so read runs as usual or slow, never as one average.

### Speed of games under 60 fps

A `retro_run` of PPSSPP is a picture, not a refresh, and stock libretro builds never wait out the rest of a longer one.
Core patch 0005 does. Vice City Stories (30 fps) on the RG DS Plus, 22 December 2026: 2x speed before, 1.00x at 30
pictures a second after. OutRun 2006 (60 fps) stays at 1.000x and fast-forward reaches 2.8x. Doing this wait in RG DS
Play instead held the speed but left 15 pictures a second: PPSSPP takes itself for late and skips every other one.
`RGDS_PLAY_DEBUG=1` prints the game's speed by its sound every 5 seconds.

### Where the time goes

- The limit is the GL thread, about 17 ms of CPU a drawn frame: about 24 render passes, each with about 0.45 ms of
  fixed cost, and 48 job submits at about 85 µs.
- The GPU is not the limit: a quarter less GPU clock or AFBC off changes almost nothing.
- The emulation thread is at about half a core (JIT code 42%).
- A `glFlush` after each render pass gives 27% more frames (core patch 0002, `RGDS_GL_FLUSH_PASSES=0` restores
  upstream). Without it Panfrost holds all the batches and the GPU idles while the CPU issues the frame.
- Core patch 0003 saves PPSSPP's shader cache while playing, which cut the worst frame at a race start from about 300
  to 120 ms.
- ISOs over 128 MB are identified by name, not CRC, which saves 16 s at start.

The core's per-pass profiler is `RGDS_GL_PASS_PROFILE=300`. Never set `RGDS_GL_PASS_FINISH=1`: it crashed the handheld.
Measure GPU engine time from panfrost's fdinfo, not its timestamp queries.

### Mesa with LTO and PGO

The image builds `mesa3d-panfrost` with LTO and a profile from OutRun races: 4.6% more frames than plain `-O2` (LTO
alone 1.0%). Retraining steps and traps: `os/buildroot/package/mesa3d-panfrost/pgo/README.md`.

### Mesa driver patches

Package patches 0003 to 0009 on Mesa 25.0.7, and two PanVK patches. Measured on the Mali-G52 in Performance mode,
uncapped. "Stock" is the library the image had before these patches. Percentages are frames per second.

| Patch | What it changes |
| --- | --- |
| 0003 tiler | Two hierarchy levels use far-apart bin sizes (mask `0x82`, was `0x03`) |
| 0004 buffer ranges | GPU writes to storage and transform feedback buffers are recorded with the right byte range. A CPU write after such a GPU write could be overtaken before |
| 0005 cache lock | A lookup in an empty shader cache skips the file lock |
| 0006, 0007 compiler | Loop rotation, compare-and-branch fusion, product factoring, branch threading |
| 0008 uniform buffers | Constant-offset reads from small uniform buffers become pushed constants |
| 0009 sparse passes | A render pass of fewer than seven vertices keeps the coarse bin sizes: on the G52 the two coarsest that cover the framebuffer |
| PanVK empty range | An indexed draw of only restart indices draws nothing |
| PanVK short indices | The index search of a draw of up to 16,384 indices is spread over up to 64 lanes |

The GLES library with patches 0003 to 0009 and the retrained profile, against stock:

- A Quake II lighting view: frame time 8.30 → 6.91 and 8.31 → 6.92 ms in two runs (+20.1%, +20.0%). With the two switches below off, 8.25
  and 8.24 ms on the earlier build of 0009 described below, where the same view took 6.93 ms with them on.
- A native Super Mario 64 port: frame time 5.78 → 4.59 ms in four runs.
- Wipeout Pure, against the same library with `PAN_TILER_HIERARCHY_MASK=0x03`: 2.4% slower at 480×272 (between
  3.1% and 1.7%, six pairs) and 5.9% faster at 960×544 (six pairs; 6.0% in the five whose pictures match).
- Two scenes that were not opened until patches 0003 to 0008 were final: Ridgeline (Dreamcast homebrew in Flycast
  with its render thread off) frame time 30.4 → 21.3 ms with the same pictures. SuperTuxKart's Sand Track on GLES:
  the four frames with the race on screen 36.8 → 15.8 ms each, and 17.5 → 18.8 fps over the timed frames of the
  36-frame run, most of which are loading. With the two PanVK patches, 24.3 → 38.6 fps on Vulkan over 175 frames, same pictures.

Wipeout Pure, Ridgeline and Sand Track on GLES were measured on an earlier build of 0009, before it gained its
checks for a forced mask and for GPUs it does not apply to. Quake II and the Mario port were measured on both builds and differ
by 0.2% or less.

An earlier build of the series, without the locking in 0004 and without `PAN_TILER_HIERARCHY_MASK`; not repeated on
the final library:

- F-Zero X and Star Fox 64 -0.1%, inside the run-to-run spread; OutRun 2006 in PPSSPP at 480×272 14.1% faster on a
  warm shader cache.

One patch at a time:

- 0005, against 0003 alone: entry into the Mario port on a cold shader cache 463 → 324 ms.
- PanVK short indices, against PanVK with the empty-range patch: OutRun 2006 in PPSSPP on Vulkan at 1×, 12.9 → 19.1
  panel flips a second, one launch each.
- 0003, against stock, eight pairs at each of three sizes: two GLMark scenes that draw only full-screen quads lost
  at 1280×960, `effect2d` 1.0% and `texture` 4.0%, and nothing at 640×480 or 320×240.

What the tiler patch costs. Before it the G52 used the two coarsest bin sizes that cover the framebuffer (512 and
1024 px at 1280×960, 128 and 256 px at 480×272); with it the sizes are 32 and 2048 px.

- Every bin of the 32 px level costs about 40 to 55 ns in a render pass that draws anything, used or not: 1,200
  bins at 1280×960. Before 0009 one covering triangle per pass took 1.694 → 1.788 ms there, 0.618 → 0.635 ms at
  640×480 and 0.427 → 0.430 ms at 480×272. A program that draws a few large triangles in many passes pays this and
  gains nothing: the GLMark scenes before 0009, and part of Wipeout Pure at 480×272, which issues ten passes a
  frame.
- 1500 triangles of one size per pass at 960×544 took 77% less time at 16 px, 40% less at 64 px, 2% less at
  128 px and 5% more at 256 px.

Patch 0009 takes that cost away from a pass whose draws add up to fewer than seven vertices, instances included:
a triangle or a quad. Such a pass gets the bin sizes used before the tiler patch.

- One covering triangle per pass is given the mask that `PAN_TILER_HIERARCHY_MASK=0x03` gives; the device test
  reads it back. Each run times five groups of 300 passes. By the fastest group, median of eight runs, the pass
  costs the same as with `0x03` forced at 1280×960, 0.1% more at 960×544 and 640×480 and 1.0% more at 480×272;
  with `0x82` forced it costs 1.8%, 2.1%, 1.7% and 9.5% more. The middle group is less steady: -0.6%, +1.7%,
  +11.7% and -0.7% by default, +1.3%, +2.5%, +2.5% and +3.1% with `0x82`. 1500 triangles of 16 px per pass keep
  their gain (77% less time). The GLMark scenes were not run again.
- It does not recover Wipeout Pure at 480×272, whose passes draw more than that.
- Against the library with 0003 to 0008, on the earlier build of 0009, the games stay inside their spread: the Quake II view 0.3% and 0.2%
  slower, the Mario port's frame 0.4% slower (between 1.0% faster and 1.8% slower).

Switches and limits:

- `BIFROST_MESA_DEBUG=nolateopt` switches the compiler changes off, `PAN_MESA_DEBUG=noubopush` the pushing.
- `PAN_TILER_HIERARCHY_MASK` replaces the bin sizes the tiler patch selects, for one program: bit n enables bins of
  `16 << n` pixels, bits `0x01` to `0x80`, at most two bits on the G52. It is a base mask that moves up on a
  framebuffer its top size does not cover, so `0x03` gives the two coarsest sizes that cover the framebuffer, the
  selection before the patch. The whole value has to be such a number; anything else is ignored with a warning.
- With patches 0006 to 0008 present the Mario port spends 0.8 to 1.5% longer in its rendering calls, also with
  both switched off. The library executes the same instructions per frame in about 1% more cycles, with 4 to 5%
  more first-level data-cache misses. Function alignment and the position of the new structure fields are not the
  cause.
- Product factoring reassociates floating point, so results can differ; `precise` and `invariant` values are exempt.
- Tests: `os/buildroot/package/mesa3d-panfrost/tests/README.md` (on the handheld) and
  `tests/test_panvk_index_helper.py`.

### PSP on Vulkan

With the image's GL Mesa against PPSSPP's Vulkan backend on PanVK 26.2.5:

| Driver | Result |
| --- | --- |
| Stock PanVK | About 3,000 frames: slower than GL, the vertex-tiler engine is the limit |
| `panvk-direct-indexed.patch` | +22% over stock in the same scene, level with GL at 60 fps, 15% less CPU a frame |

PPSSPP stays on GL. Revisit with a same-scene heavy comparison and a zero-copy present (dma-buf into the panel's GL
texture, as planned for [3DS](3DS.md#vulkan)); the Vulkan host is parked in `.cache/parked/psp-vulkan`.

## What made DSCore fast

- **Geometry handoff**. If the CPU needs geometry results before the worker starts its batch, the CPU runs the
  pending commands itself. This avoids waiting behind the native 3D rasterizer on the worker's core.
- **3D on the GPU** through Vulkan. The CPU rasterizer runs only when a game reads the 3D image back.
- **Composition and presentation off the emulator thread**, on helper threads and a present thread
  ([how it works](RGDS_VULKAN.md#how-it-works)).
- **A lean fragment shader**: per-polygon constants decoded per vertex as flat varyings, float colour combine, an RGBA8
  texture atlas, single-sample resolve straight to the readback buffer.
- **No empty passes**: translucent runs that can never produce an opaque pixel skip that pass.
- **Direct frames**: with no fog, colour goes straight to a linear cached image with no resolve.
- **Fans sized to the run** (6, 12 or 24 vertices a polygon).
- **DS Classic without `pow`** (polynomials, within 4/255).
- **Cheap 2D scaling**: filters blend only where pixels differ and run before the wait for the GPU.
- **Frame edge at VBlank**: the picture answering a press is shown a refresh sooner (74 to 52 ms in a menu test).
- **Adaptive resolution**: when 6 of 30 frames miss while composition waits on the GPU, 3D drops to native for 2 s,
  then probes again (a relapse doubles the hold, up to 32 s). A hold that is no faster backs off for a minute.
- **Raised GPU and memory floors** during upscaled games, restored when the game ends.
- **PGO**: the profile in `dscore/pgo/aarch64` was trained on the handheld with the Vulkan engine (3-4% at 2x). The
  device training scripts are not in the tree, and `dscore/tools/pgo_refresh.sh` is upstream's headless flow.

### HeartGold geometry check on RG DS Plus, 17 December 2026

The US HeartGold (IPKE) title animation alternates a new 3D list with a held one. The expensive frames can run
over budget even when the panels average close to 60 Hz. These are frame work times, including the handoff to
presentation, from a direct engine comparison against 0.9.4. The replay covers the title, without a battle or hack.

| Resolution | Mean before / after | p99 before / after | Frames over 16.715 ms before / after |
| --- | --- | --- | --- |
| Native | 10.60 / 6.06 ms | 18.98 / 9.91 ms | 51 / 0 of 500 |
| 3× | 9.74 / 8.77 ms | 15.65 / 9.77 ms | 3 / 0 of 500 |

Generate the input with `python3 dscore/tools/mkdsin.py title.dsin 4200 k300:1:8 k480:1:8`. Use a fresh save,
FreeBIOS, generated firmware, performance governor, dual KMS panels, audio on, no microphone, no filters,
no frameskip and fixed scale. Set `DS_DIRECT_PRESENT=1 DS_PACE=display DS_REWIND=0 DS_FRAME_STATS=1` and pass
`--replay title.dsin --frames 1050 --stats-from 550`. Compare the `work ms` and `work budget` lines. In a separate
native run with `DS_CADENCE_LOG` and `DS_CADENCE_HASH=1`, both screen hashes matched for all 1,250 frames.

## Don't retry

| Idea | Why not |
| --- | --- |
| Run-ahead | Two frames alone cost 18-25 ms, a save and load 19-48 ms more, and loading flushes the JIT |
| `DS_LEAN_HALFPX` (move the viewport instead of `interpolateAtOffset`) | 1.6% faster, but edges rasterize differently |
| `DS_LEAN_NODISCARD=1` (translucent pass without discard) | 7% faster but wrong pixels in 7 of 10 test windows |
| `DS_LEAN_NODISCARD=2` (only where nothing can be discarded) | Identical output, only 1.2% faster. A wider safe variant must pass the [raster rules test](RASTER_RULES.md) |
| Fog in the tile (`dynamic_rendering_local_read`), packed flat varyings, `DS_LEAN_D24` | Measured, no gain |
| Line-0 frame edge to get frames back | No faster, and a refresh more latency |
| Steering the pace lock from swap-to-flip latency | Samples arrive late; about two repeated frames a second |
| Overclocking or lowering resolution for PSP OutRun | The GPU is not the limit |
| Kernel page zeroing as a PSP fix | +0.4% frames. It is already off (with the spinlock and stats debug options) in `linux-board.fragment`, worth 2.7% of DS emulation work |
| Mesa 26.2.5 for GL | Slower than 25.0.7: the GL thread works harder |
| Mesa glthread for PPSSPP | No gain |
| PPSSPP `gpu_hardware_transform=disabled`, `skip_buffer_effects`, lazy texture caching | Slower, black screen, or no gain |
