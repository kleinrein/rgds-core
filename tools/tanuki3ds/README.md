# Tanuki3DS for the RG DS

**Display warning, 16 December 2026.** Both Plus screens flashed during direct presentation tests.
Do not enable `SPIKE_PRESENT_DIRECT` on a handheld. The updated fork restricts it to offscreen use.
See the [Plus benchmarks](../../docs/3DS.md#rg-ds-plus-race-benchmark) and [sharp filter GPU test](test_sharp.c).

The Nintendo 3DS engine: our fork [kleinrein/Tanuki3DS-rgds](https://github.com/kleinrein/Tanuki3DS-rgds), branch
`rgds` (GPL-3.0), on [Tanuki3DS](https://github.com/burhanr13/Tanuki3DS) commit `879a1e7`, with SDL 3.2.24 and a
patched Mesa 25.2.8. Since 0.9.1 it ships in the OS image as `/usr/share/rgds/engines/tanuki3ds` (read-only). 0.9.0
went out without it, because it had only ever been installed by hand on the owner's data partition.

**0.9.4.2 build.** Use [fork revision 3f350a8](https://github.com/kleinrein/Tanuki3DS-rgds/commit/3f350a8e61b11edd59160608f5eebf4ad1c54fcc) and build SDL with `panel-scaling.patch`. Stage both `ctremu` and `lib/libSDL3.so.0` from that build. The bundled launch script sets `SPIKE_PANEL_EXCHANGE`, `SPIKE_STENCIL_ONLY`, `SPIKE_SAMPLE_COLOR` and `SPIKE_SIMPLE_STATE`. To reproduce a control run, remove those exports in a private copy of the launcher. Setting a switch to zero still counts as present to `getenv`. The image builder checks that the staged wrapper matches the repository and that the binary contains its feature names. Compare the final engine and SDL hashes to the files tested on hardware as well.

- `stage_engine.py HOST` copies the engine installed on a handheld (`/data/rgds/engines/tanuki3ds`, the one played and
  state-checked) into `build/engines/tanuki3ds` with an `engine.json` of its files; `--from FOLDER` takes a folder or
  `tanuki-bundle.tar`. Test binaries beside it (`ctremu.ptN`, `ctremu.installed-*`) stay out.
- Two files beside `ctremu` are optional. `features` has a line such as `content 1` for each thing the build can do
  (`content`, `cheats`, `auto-scale`, `wireless-any`); `bundle-tanuki.sh` reads them from the binary. The runtime and
  the launcher leave out whatever has no line, since an older engine would ignore the request without a word. **Copy
  `features` whenever you copy `ctremu` by hand.** `cheats.db` is the [cheat list](#cheats), staged only together with
  `cheats.LICENSE`. `stage_engine.py` prints which of them it found.
- `tools/own_os_build.py` stops when nothing is staged (`--no-3ds` builds without 3DS on purpose) or when one of the
  four features or the cheat list is missing (`--plain-3ds` takes such an engine), and `own_os_release.py` refuses an
  image built without them.
- A copy in `/data/rgds/engines/tanuki3ds` still goes first (`emulators.tanuki_engine`): install development builds
  there as before. Remove it to run the image's engine.
- `lib2` in the image is Mesa without LLVM (`build-mesa.sh` builds mesa_clc/panfrost_compile once with LLVM as
  build tools, then the driver without): 1.6 GB of engine folder became 45 MB, as 0.9.0 handhelds refuse updates
  over 512 MiB. Played on the handheld 2026-11-18 (Mario Kart 7), same speed; a new Mesa empties the shader cache once.
- "Preparing graphics…" (2026-11-18): while nothing has been presented for 500 ms, before the first frame or while
  the renderer waits in `prog_wait` (`g_prog_waiting`), the present thread draws `hud_style.hpp preparing()` on the
  top panel about ten times a second (`present_preparing` in main.c, `rgds_bridge_preparing`). It must bind a vertex
  array itself (the core context drops draws without one until the game's first frame has bound `g_pt.vao`).
  Translated through `RGDS_HUD_PREPARING` (runtime/hud_theme.py). `SPIKE_NOPREPARING=1` turns it off.

Still a spike. The fork mixes real changes with test hooks (the `SPIKE_*` variables, which the launch plan also uses
as settings):

- the renderer on its own thread, with command lists and vertex data copied when the game submits them;
- inline guest memory in the ARM JIT (`-DJIT_FASTMEM`);
- light tables cached by content, whole-tile updates of ETC1 atlases, per-draw GL state cached;
- JIT blocks that save nothing: `jit_enter` keeps the cpu, guest memory and the exit address in x27-x29 while guest code runs;
- Mesa's glthread on, for a third core (`map_unsynchronized_thread_safe` forced in Panfrost);
- the sound device opened at the mixer's 48 kHz, and a soft limiter instead of a hard clamp;
- the DSP mixer after Citra/Azahar's HLE (2026-12-08, fork `src/audio/dsp.c`): each channel's resampler keeps its
  position and last samples from one 160-sample frame to the next (it stretched each frame on its own and dropped the
  rate's fraction, a seam every 4.9 ms: on a Mario Kart 7 recording the sample-to-sample jump at the frame edge was
  30% above the rest, now level), gains ramp across a frame when they change, the rear channels and both aux buses
  reach the output (an aux bus the game enables for its own effects goes through the intermediate samples), the
  simple and biquad source filters run, PCM8 is scaled to 16 bits (was 256 times too quiet), and a looping ADPCM
  buffer restarts from its queued history. None of it is in save states. The sound queue's goal (60 ms) rises by
  30 ms after the queue nearly runs dry (a load stalls the main thread 45-90 ms) up to 150 ms, filled by running the
  missing frames at once rather than by slower playback, and falls back once the game is steady (`aqt` in the stats);
- a clean exit that skips teardown after flushing stdio (the teardown crashed under the renderer thread);
- each 3DS screen on its own panel, the RG DS's buttons and touchscreen read from evdev;
- the Circle Pad Pro and the New 3DS C-stick (2026-12-07, fork `src/services/ir.c`; built in the VM as
  `tanuki-cpp-1207/build/ctremu`, md5 02ccc6ce, not installed, not run with a game yet): the right stick is the second
  stick and L2/R2 are ZL/ZR. `ir:USER` answers RequireConnection for the Circle Pad Pro (device 1) as connected,
  replies to its calibration read and sends its poll packets into the game's receive buffer (Resident Evil
  Revelations, Metal Gear Solid 3D, Monster Hunter 3 Ultimate); `ir:rst` is new and fills the C-stick/ZL/ZR ring for
  games built with a later SDK. The protocol follows Citra/Azahar (`ir_user.cpp`, `extra_hid.cpp`, `ir_rst.cpp`); unlike
  them the pad's R also goes into the Circle Pad Pro's R bit. Games that use neither see nothing new; with SDL's own
  gamepad (not on the handheld) the right stick stays the D-pad and the triggers L/R until a game takes them.
  Packets go once a frame (one per poll interval when that is longer). `SPIKE_NOCPP=1` leaves the Circle Pad Pro
  unplugged; a `SPIKE_INPUT` script takes `ZL`, `ZR`, `CUP`/`CDOWN`/`CLEFT`/`CRIGHT`. Save states: the new objects and fields
  are appended (an older state gets ir:rst's page allocated again on load); not state-checked on the handheld;
- a steady 60 Hz clock, with the sound queue held by a small resampling ratio;
- shader programs built on a helper thread in a shared context; a draw that needs an unbuilt one waits for it, because skipping such draws made backgrounds disappear;
- all JIT blocks side by side in one mapping, instead of a 16 KB mapping per block;
- RG DS Core's shared game menu without the SDL2 bridge (`src/rgds_bridge.c`): the files beside `RGDS_CONTROL_FILE`, the frame in `RGDS_OVERLAY_FILE`, the game held while `.blocked` exists;
- whole-machine save states (`src/savestate.c`, zstd, about 20 MB in Mario Kart 7), stored field by field with kernel objects and callbacks by name, so a state survives engine updates. The rules for keeping that true are at the top of the file. `state-check.sh` on the handheld proves two builds read each other's states, `state-diff.py` compares what they wrote. Build from a fresh folder or touch copied files: `limactl copy` keeps Mac times, and make then keeps an old object. Before installing, `grep -a` the binary: "this engine reads" must be there, "is not for this game and build" must not;
- the Graphics page's choices live: screen fit, second screen, RG DS Core's looks (`.dsd` presets adapted to GL 3.3 and fed the screen upright, as the 3DS screens lie on their side in their textures), and the 3DS lids as bezels (`rgds_bezel_draw`); the volume bar, fast-forward badge and FPS counter (`src/rgds_hud.cpp`, with copies of `src/platform/` headers);
- saves and loads on their own thread, so the menu's spinner goes on;
- a present only when the game has made a new picture (`SPIKE_PRESENT_ALL=1` presents every refresh), and textures rebuilt only when their bytes changed or more mip levels are asked for;
- ETC1 textures sent to the GPU as ETC2 blocks without decoding, each block flipped top to bottom (one step off in the about 2.6% of blocks that have no exact flip, `SPIKE_NOETC=1` decodes as before), and a tile table for the other formats' pixel order;
- frames skipped only when the renderer is 3 refreshes behind (`SPIKE_SKIP` in `run.sh`): at 2, a 30-picture game whose frame takes just over 33 ms lost every other picture, and 3D Land's levels showed 16-20 a second;
- shader sources with the same text share one program (2026-11-05, `ctremu.pt23`, staged, not installed, not run on the panels yet): Mario Kart 7's list held 911 vertex/fragment pairs, but its 617 fragment configurations are 255 texts and its 49 vertex shaders 15, so only 269 programs differ. Two thirds of the programs that still turned up as new late in a race were copies of one already built, each a 20 to 50 ms wait on the Mesa disk cache; the really new ones stay at about 250 ms each (the owner's slight freezes in races) and need another fix: a split link so a new fragment shader does not recompile the vertex shader, or a rewritten uber shader (`hostshaders/gpu.frag` is stale: no fog, procedural textures or shadows, and its uniform blocks no longer match `FragConfig`/`FragUniforms`). `SPIKE_NOTEXTSHARE=1` turns the sharing off. Old lists load as they are;
- an uber fragment shader as a stand-in while a program builds (2026-11-05, `ctremu.pt24`, staged, not installed, not yet run on the handheld's GPU): `shader_gen_uber_fs()` in `shadergen_fs.c` is one fragment shader that reads the whole `FragConfig` from a uniform block (binding 1) instead of having it baked in. A draw whose exact program is still building uses the uber program of the same vertex shader and switches when the exact one is ready, so a new material no longer freezes the picture for the 250 ms its link takes. Each vertex shader's uber program is built ahead of the list. Not used for shadow-map draws (the shadow sampler cannot share unit 0 with the plain one in one program): those wait as before. `SPIKE_NOUBER=1` waits always, `SPIKE_UBERONLY=1` draws everything with the uber shader (slow; for comparing pictures), the stats line ends `uber N` (draws that used it). `test_uber.c` here renders random configurations with both shaders in software GL and compares pixels (build line in its first comment block is the VM's: clang-19, the tree's `shadergen_fs.c.o` and `glad.c.o`, `-lEGL`): 2486 of 2500 within 2 levels of 255, the rest within 9 on lit surfaces (rounding). Change the generator and the uber body together and rerun it. `hostshaders/gpu.frag` is the old upstream uber shader and is no longer used;
- 2026-11-05 device results for the uber stand-in and the present path (`ctremu.pt26`, md5 9ec3a9e5, staged beside the installed engine, not installed):
  - the uber shader links on the Mali in about 1.0 s per vertex shader (once; the Mesa disk cache keeps it) and matches the exact shaders there too (`uber-gpu.sh` on the handheld runs `test_uber` on the render node, no panels: 150 of 150);
  - it is slow: one 400x240 layer costs 24 ms against 0.3 ms (`TEST_UBER_COST=1`), and a frame drawn wholly with it (`SPIKE_UBERONLY=1`) runs into the kernel's 500 ms GPU job timeout, with garbage pictures and page faults in dmesg. So `SPIKE_UBERONLY` is not a usable comparison mode, and the stand-in is only used while at most two programs are waiting (`g_pb.nhot <= 2`); a burst waits for the exact programs as before. Uber programs are built ahead of exact ones;
  - a scripted Mario Kart 7 race with every exact link made to take 250 ms (`SPIKE_NOPROGLIST=1 SPIKE_SLOWLINK=250`, 80 s): waiting for programs 2633 ms with `SPIKE_NOUBER=1` against 329 ms with the stand-in (the rest is the first uber link), windows with a gap over 100 ms 10 against 2, about 425 draws used the stand-in, no GPU timeouts;
  - **the blinking on scripted runs was the direct present path** (display transfers writing straight into a present set): the top panel showed the bottom screen's picture for single frames about once a second, in the installed engine too (13 of 335 frames captured with `SPIKE_SHOT_EVERY=7`, 0 of 338 with the copy path; scan with brightness of the top captures). Not other launches fighting over the panels, as noted on 2026-11-04. The cause is not found. The copy path is the default from pt25 on (direct path now restricted to offscreen); it costs about 0.9 ms of renderer time a frame in that race (99.5% of frames drawn against 99.9%);
  - save-state check against the installed engine both ways: loaded, 60 fps, all chunks the same;
  - installed 2026-11-05 15:12 UTC on the owner's OK as `ctremu` (md5 9ec3a9e5); the engine before it is `ctremu.installed-1105-1512` (4a860b6b, pt21). It also carries the 3D Land present cadence (pt22b), not yet judged by eye; `SPIKE_NOCADENCE=1` turns that off;
- lists per game in the game's home, `shaders/<rom>.list` (built ahead from the start of a run) and `jit/<rom>.list` (compiled ahead in spare frame time, once code with the same hash is in memory). Bump `PROGLIST_VERSION` in `renderer_gl.c` when the shader generators change;
- ETC1 and ETC1A4 textures keep a copy of the bytes they were built from (`shadow`, 8 MB per texture and 96 MB in all at most): when the game writes into one, only the 8x8 tiles whose bytes differ are decoded and uploaded (`tex_diff_update`), instead of decoding the whole atlas again. NSMB2 rebuilt a 1-megapixel ETC1A4 atlas 10-16 times a half second, 23 ms each, in the owner's hand play. `SPIKE_NOSHADOW=1` turns it off, `SPIKE_TEXLOG=1` logs every full rebuild with its reason;
- a present thread: SDL's KMS swap waits for that panel's previous flip, so two panels cost the renderer thread two vblank waits a frame (11-12 ms of its 16 in NSMB2); now the display transfers write into one of eight present sets and the present thread draws the panels and swaps from there, while the renderer goes on;
- a GL state cache on the draw path (`gls_*` setters in `renderer_gl.c`): every GL call is marshalled to Mesa's driver thread, about 39 a draw, most setting what was already set; the setters skip those, 7.6 calls a draw remain, and anything else touching that state invalidates the cache. Mario Kart races went from 88% to 96.5% of frames drawn, the NSMB2 map from 46 to 60 fps. `SPIKE_NOGLCACHE=1` turns it off; the stats line's `glcalls a/b` is calls sent of calls asked. With `GL_ARB_vertex_attrib_binding` (Mesa hides it under the 3.3 version override; `MESA_EXTENSION_OVERRIDE=+GL_ARB_vertex_attrib_binding` shows it, `SPIKE_ATTRIBBINDING=1` uses it) the vertex data's place is one `glBindVertexBuffer` per buffer a draw instead of one `glVertexAttribPointer` per attribute;
- the index range kept through Mesa's glthread (a Mesa patch in `build-mesa.sh`): glthread packs every draw from a buffer without the start and end that `glDrawRangeElementsBaseVertex` gives it, and the driver thread then scans each draw's indices for the vertex range Panfrost's vertex job needs, 14% of that thread in a Mario Kart 7 race. Ranged draws now keep their range. Measured 2026-11-03 at the same heat (the GPU capped at 600 MHz by another session's experiment during the two patched runs, 800 for the two before): race frames drawn 98.2-98.6% before, 99.5% after; the driver thread from 51% to 39% of a core, the renderer thread's frame from 13.3 to 11.5 ms. Without the client wait on the present set's fence on top (now the default; `SPIKE_PSETWAIT=1` restores it): 99.8%, the driver thread at 34%, the renderer at 10.2 ms. In the owner's hands the difference is far larger: through the launcher that wait costs 5.5 ms of every frame (2.5 on a bare test launch, the reason not found) and the owner's own runs drew 78% of frames with it against 97.5% without. The blinking reported the same morning, with either build, was always another launch fighting over the panels (a test run, another session's game or benchmark): never take the panels while the owner is at the device. The scripted test launches themselves (`hold3ds.sh`, the launcher killed under a bind instead of handing the displays over) blink on the panels on the 2026-11-04 image while the same engine launched by hand does not: a test run's numbers still hold, its picture does not, and whatever the killed launcher leaves behind on the displays is not understood yet. Ten minutes of Grand Prix on a copy of the owner's data with both (the chip at its 70 °C trip from minute four, the CPU held at 1416-1608 MHz, the GPU at 600 MHz, harsher than the owner's Performance mode): 99.6% of frames drawn over the run, 99.2-99.8% in every two-minute slice after the first, against 86-88% in the owner's throttled minutes before; what is still lost sits in race starts and first visits of a track (shader builds, texture creates). `MESA_DIR=<folder>` in `run.sh` runs another Mesa folder beside `lib2` (the patched build was tried as `lib2r` before replacing `lib2`'s gallium library);
- the vertex shader's float uniform FIFO replayed by a loop of its own on the renderer thread (most of a command list's words in Mario Kart 7 are uniform data, three or four per vec4, and each went through the 300-way register switch; `SPIKE_NOUNIFORMRUN=1` restores that), built 2026-11-04 as `ctremu.pt20`: a race at the same heat drew the same frames (99.7% against 99.8%) with the renderer thread at 46% of a core instead of 50%, so it is a small saving of heat, not frames; kept beside the installed engine, not installed;
- vertex layouts the driver takes as they are: Panfrost has no vertex format for three 16-bit components, and wants each attribute and the stride aligned to the component size; for any other layout Mesa copies the draw's vertices into one it can use, on its driver thread, for every draw, and scans the indices for the vertex range first (together a quarter of that thread in Mario Kart 7, whose models use 16-bit positions). The main thread, which copies each draw's vertices out of guest memory anyway, now lays such buffers out as it copies (`gpu_vbo_layout` in `gpu.c`, the same rule on both threads): short3 becomes short4 with w = 1, as the PICA fills a missing component, and everything is aligned (`relaid` in the stats counts those draws);
- waits that sleep: the renderer thread spun on `sched_yield` while waiting for commands and the main thread while waiting for presents, two cores busy with nothing, which heats the chip towards its 70 °C trip (the CPU then drops to 1.6 GHz). Each side now spins briefly and sleeps on a futex, woken only when it said it was asleep (`SPIKE_SPINWAIT=1` restores the spinning);
- live per-game resolution through `play-scale:<factor>`. Accepted factors are `1`, `1.25`, `1.5`, `1.75`, `2`, `2.25`, `2.5`, `2.75` and `3`. The supervisor writes `play.ini` after `play-graphics-applied` and passes the saved value via `RGDS_3DS_SCALE` at startup. Update the launcher, supervisor and engine together. The engine drains presentation, resizes the guest and screen buffers, then resumes without restarting the guest. Fractional states store the scale in quarters in format 3. The updated reader also accepts format 2 and scales saved framebuffer colours into the active resolution. Older engines cannot read fractional states.
- every run's numbers in `logs/<time>-<rom>.log` in the game's home (`.local/share/Tanuki3DS/logs`), the newest 30 kept, because the launcher's `rgds-play.log` holds only the tail of one run. The stats line ends with `texdiff N tiles N ms N new/stale/rehash a/b/c`: tile updates, and full rebuilds by reason.

Super Mario 3D Land is a 30 fps game by design (the game itself hands over one new image per two refreshes; GameFAQs and Nintendo Life threads agree, and the engine's `guest` count shows 15 transfers per 30 refreshes even under fast-forward with the renderer idle), so 60 fps is not reachable without a game patch. What the engine can affect is how steady that 30 is: in levels the main thread takes 10-15 ms per refresh with single refreshes at 22-32 ms (log of 2026-11-04 12:15 local), the renderer only 7-9 ms, so the lever is CPU emulation, not drawing. `headless-3dl.sh SECS` in `/data/rgds/3ds-spike` profiles the main thread in a level on the userdata copy without the panels (SDL offscreen driver, EGL surfaceless; untested), from a copy of the owner's checkpoint; the samples land in `tanuki-run/h3-NAME.psamp` (the in-engine `SPIKE_PROF_MAIN` profiler crashes in its stack walker on JIT frames; `psamp` samples the program counter from outside). `headless-3dl.sh NAME SECS` with `BIN=ctremu.ptN` runs a staged build.

Main thread of 3D Land in a level (2026-11-04, 60 s of samples): 48% generated JIT code, 21% the dispatch of blocks through C (`get_jitblock`, `arm_exec_jit`, `jit_enter`: every `bx lr` and every pointer call left the generated code), 10% the GPU command front end (`gw_front_write`/`walk`/`snap_draw`), 10% memcpy (draw data copied out of guest memory), 4% the DSP mixer, 3.5% kernel. The JIT already links direct branches; indirect ones now go through an inline cache (`jit.h` `g_jit_ic`, 65536 entries keyed by pc and the block attributes, looked up in the generated epilogue of a block whose END_RET carries op1 = 1, filled by `arm_exec_jit`, emptied when any block is destroyed). A block that raised an exception, wrote cp15 or switched modes keeps returning to C, since the kernel applies the thread switch to the register file there: the first build without that rule crashed in the TLS read of the next block. Dispatches through C went from about 15000 a refresh to 310 (200 of them system calls), the main thread from 11.9 to 10.7 ms a refresh (headless A/B, same checkpoint); 4096 entries only reached 11.4 (1750 conflict misses a refresh, and `pc >> 1` wasted half the slots on ARM code). The stats line ends with `disp N/C/E`: blocks entered from C per refresh, of which C had to be entered, and conflict evictions. `SPIKE_NOIC=1` compiles blocks without the lookup. Build pt21 (md5 4a860b6b) was state-checked both ways against pt17 on 2026-11-04 12:09-12:11 UTC (each loaded the other's Mario Kart state, ran at 60 fps, wrote it back with all 14 chunks identical) and installed as the engine at 12:13 UTC on the owner's go; the previous binary is `ctremu.installed-1104-1213` (1f1ad3c7).

What that leaves: the heavy refresh of each 3D Land frame (the game does a frame's logic in one refresh and idles the next) still takes about 21 ms against a 16.7 ms budget, so the picture is still paced unevenly; making the main thread 25% faster would need JIT code generation work. The practical lever is presentation, now written as pt22 (md5 732e6501, staged, not installed): the present thread keeps a running average of the gaps between the renderer's hand-offs, and while they come about two refreshes apart (26-42 ms), an image that is ready before the first refresh after the last top-panel flip is held until 23 ms after that flip, so its swap lands on the second refresh (`present_cadence` in main.c; `SPIKE_NOCADENCE=1` turns it off). Costs up to one refresh of latency in such a game, nothing in a 60 fps one. The stats line now shows `pt presented/dropped/held` and `flips a/b/c`, the gaps between top-panel flips of 1, 2 and 3+ refreshes: a steady 30 fps game should read `flips 0/15/0` per half-second window. `land-run.sh NAME BIN SECS` runs 3D Land on the panels from a fixed copy of the owner's checkpoint (needs a window from the owner).
Measured 2026-11-04 12:20-12:23 UTC (land-off / land-on in tanuki-run): with the cadence off 9 of 101 windows were perfect (`flips 0/15/0`), the rest `2/14/0`; with it on 31 of 86. The imperfect windows are the ones where the game delivered 16 images in 30 refreshes: 3D Land is not a fixed 30, it makes about 32 images a second, and 16 cannot all stay up two refreshes in 30. The first build capped the hold at 20 ms, so an image arriving right after a flip was not held; pt22b (md5 d4165017, staged) holds up to 34 ms, which lets the renderer replace that extra image with the next one, so one image a second is skipped instead of two shown for a single refresh. Not measured yet, and whether a skipped image a second beats the 1/3 pattern is for the owner's eyes.

A new Mesa build empties the shader cache (`/data/rgds/cache/mesa-spike` is keyed by the driver), and the first launch of each game after it links every program again at about 270 ms each. A game's list is built in the background from the start of a run, one program at a time, so a level that needs many programs at once before the list has reached them waits for them: Super Mario 3D Land froze for 25 s on its first level load after the 2026-11-04 Mesa change (93 links, 15 s of waiting in one frame), Mario Kart 7 lost 1.7 s at its first race start. The second launch is fine. After a Mesa change, let each game sit on its title screen for a minute before playing, or warm the lists first; a warm step in the install script is the proper fix and not written yet.

Build in the Lima VM (`rgds-image`), under `~/3ds-spike`. Files copied into the VM with `limactl copy` keep their Mac mtime, so a copied file older than its object is not rebuilt: touch what you copy, or `make -B`.

Keep [rgds-2x.patch](rgds-2x.patch), [rgds-etc1a4.patch](rgds-etc1a4.patch),
[rgds-mono.patch](rgds-mono.patch), [rgds-controls.patch](rgds-controls.patch),
[rgds-wireless.patch](rgds-wireless.patch), [rgds-gsh.patch](rgds-gsh.patch),
[rgds-fsconst.patch](rgds-fsconst.patch), [rgds-smash.patch](rgds-smash.patch),
[rgds-cube.patch](rgds-cube.patch), [rgds-tall.patch](rgds-tall.patch),
[rgds-spin.patch](rgds-spin.patch), [rgds-jit.patch](rgds-jit.patch),
[rgds-panels.patch](rgds-panels.patch), [rgds-shrink.patch](rgds-shrink.patch),
[rgds-offline.patch](rgds-offline.patch), [rgds-cro.patch](rgds-cro.patch) and the seven of
[updates, cheats, friends, the bridge and automatic resolution](#updates-cheats-friends-the-bridge-and-automatic-resolution)
beside the build script. On fork revision
`3f350a8e61b11edd59160608f5eebf4ad1c54fcc` the script applies all twenty-five for the
build and takes them off again, last to first, on exit. `TANUKI_KEEP=1` uses the checkout as-is.
When advancing the fork, check for equivalent changes before porting
these patches. The first patch extends the existing 150 ms maximum
wait to full-rate games on the original RG DS at 2×. The worker wakes
as soon as the presenter takes the queued pair. Fast-forward keeps the
previous replacement policy. No save data or resolution settings change.

The second patch decodes each ETC1A4 block with ARM64 NEON and writes the
four rows directly in their final orientation. Other architectures retain
the scalar decoder. On little-endian ARM64, use a clean checkout to compare
both implementations, including non-square textures and randomized blocks.

```sh
sh tools/tanuki3ds/test_etc1a4.sh ../Tanuki3DS-rgds
```

The third patch handles stereo transfers on the original RG DS with
640×480 panels. Set `RGDS_KEEP_RIGHT_EYE=1` to disable it for a control
run. The renderer records the last four registered LCD pairs. After a
matching left transfer it holds up to 2,048 worker messages. A different
sequence, sync or queue pressure releases the work normally. Register
writes and vertex retirement still run. The recognized layouts depend
on the guest title and on the right destination matching the registered
pair. The code assumes the game will not subsequently sample the right
LCD buffer. Check cutscenes and resume points before enabling more titles.

| Game | What the renderer checks |
| --- | --- |
| Super Mario 3D Land | A 240×400 transfer with matching color and depth clears before and after the right view. |
| Mario Kart 7 | Two adjacent 256×416 RGB565 buffers with a 16-row LCD offset. Only draws targeting the original color attachment are candidates. |
| New Super Mario Bros. 2 | The same transfers as Mario Kart 7, with three pairs of buffers that are not adjacent. The two views must not overlap. |
| Ridge Racer 3D | A 240×400 crop of a 256×512 surface. Both clears must recur before discarding the right draws. |
| Donkey Kong Country Returns 3D | A registered left transfer and an adjacent unflipped RGB8 copy from the other half of the 240×800 RGBA8 target. Skip the right copy and draws confined to that view. |
| Fire Emblem Awakening | A second 240×400 copy from the same 256×416 source. Keep the draws. |

Donkey Kong draws both views before transferring either one. A confirmed
pair identifies the target for the following draw lists until the next
top transfer. The renderer checks the address, format, dimensions,
viewport and scissor on each draw. It assumes the hidden region stays
unused over that interval. The producer reserves a vertex snapshot slot
for a hidden draw without copying its data. The worker consumes that
slot and still processes the command list. A changed layout, unrecognized
copy or first frame without a confirmed pair keeps the normal draw path.

With the bundled Mesa on the original RG DS at 2×, `run.sh` leaves
Mesa's extra GL thread off for filenames containing
`Donkey Kong Country Returns 3D`. Set `mesa_glthread=true` to compare
with the threaded path. For a renamed ROM, `NO_GLTHREAD=1` selects
the same launcher behavior. The renderer itself checks the internal
title independently of the filename.

Run `sh tools/tanuki3ds/test_mono.sh ../Tanuki3DS-rgds` on a clean
checkout to check matching, fallback and queue wraparound without a device.

The fourth patch reads `ctr.ini` beside `RGDS_AUTOSTATE_FILE` at startup
and on menu close. The [launcher](../../src/launcher/ctr_options.hpp)
stores numeric options and caches a selected border as `ctr.rgba`
(640×480 opaque RGBA). The image is uploaded on a change. Touch uses
the fe5e0000 bus normally and fe5c0000 when swapped. Run
`sh tools/tanuki3ds/test_controls.sh ../Tanuki3DS-rgds` to check input
mapping and simulated touch devices. See [usage](../../docs/3DS.md#controls-and-borders-per-game).

Keep [panel-scaling.patch](panel-scaling.patch) beside the build script.
It patches SDL 3.2.24 and links libdrm. For the matching engine use the
updated local RGDS fork with `TANUKI_KEEP=1`. [panel-core.patch](panel-core.patch)
records the incremental engine changes for the preceding local renderer.
Check it with `git apply --check` before applying to an older tree.
A fork without the window properties continues to use GPU scaling.

[fragment-transfer.patch](fragment-transfer.patch) is the incremental
renderer patch after the panel changes. The local fork already contains
it. It samples level zero in the generated lighting and distance attenuation
shaders. The light tables have a single level with linear filtering.
If mipmaps or different minification filters are introduced, revisit this
assumption. The renderer retains linear filtering on resizes. For a full
one-to-one transfer to a private screen target, panel exchange can discard
the previous contents when the driver supports ARB_invalidate_subdata.
The stencil allocation experiment is excluded.

[fullscreen.patch](fullscreen.patch) follows the fragment transfer patch.
The local fork includes both. With `SPIKE_STENCIL_ONLY=1` the specialized
fragment shader reads stencil directly on eligible unlit six-vertex
draws. Three nearest, repeating, red-only samples must refer to the same
full D24S8 attachment and pass the alias and depth-state checks. A separate
color-only framebuffer keeps the sampled image out of the draw attachments.
The shader normalizes unsigned stencil values and preserves the three UVs.
It has a separate cache key and waits for its exact shader. After the draw
the worker restores the depth aspect, sampler and draw framebuffer.
Unsupported cases retain the old path. The shader uses stencil texturing
on the renderer thread. Keep `SPIKE_PRESENT_DIRECT` unset.

For an approved KMS crop, the presenter can invalidate the old color buffer
and overwrite the complete visible rectangle. Only the one-to-one rotation
uses nearest sampling here. The display controller still filters the resize.
Uncropped output, including Sharp fill, retains normal clearing and filtering.

For the Ultra Sun tests use Smooth fill and the hardware scaler setup
below with `SPIKE_PANEL_EXCHANGE=1 SPIKE_STENCIL_ONLY=1 SPIKE_SAMPLE_COLOR=1 SPIKE_SIMPLE_STATE=1`.
The uninstrumented test uses the regular SDL and core, without `TRACE_TOP`.
Its worker presentation counts include repeats and cannot establish
distinct FPS.

    sh build-tanuki.sh   # SDL3 and the fork's rgds branch (TANUKI_REF=<branch or commit> for another, TANUKI_KEEP=1 to build the clone as it is)
    sh build-mesa.sh     # Mesa with Panfrost's buffer cache patched
    sh bundle-tanuki.sh  # tanuki-bundle.tar

Settings the handheld needs are in `ctremu.ini`, copied to the game's home on first launch.

The engine folder holds Mesa twice: `lib` is Ubuntu's, `lib2` is our build from `build-mesa.sh` (the Panfrost buffer cache keeps its buffers mapped and skips the label and madvise ioctls per reuse, and the `map_unsynchronized_thread_safe` cap is set so Mesa's glthread starts, which takes the driver's per-draw work off the renderer thread; the system `libLLVM.so.19.1` sits beside it). `run.sh` puts `lib2` first; `MESA_STOCK=1` runs Ubuntu's, `NO_GLTHREAD=1` leaves the driver thread off. Sorted out 2026-11-02 by sampling the renderer thread: the Ubuntu EGL library loads the gallium file by Ubuntu's file name, so a lone gallium library in a folder of its own (`lib3`) only ever loaded next to our own EGL library (`lib2`), and `lib2` itself held a day-older gallium build without the cap. `lib2` now carries the build with it and `lib3` is retired; check with `ls /proc/<pid>/task/*/comm` for `ctremu:gl0` threads.

Test and measurement switches: `SPIKE_PROF_WORKER=1` or `SPIKE_PROF_GL=1` with `SPIKE_PROF_FROM=<frame>` sample the renderer thread or the first driver thread (`SPIKE_PROF_US` between samples) into `prof.txt` in the game's home, written at quit or on SIGTERM; `SPIKE_SKIPDRAW=1|2|4` leaves all, the lit, or the unlit draws out; `SPIKE_DIFFCHECK=1` verifies the texture shadows after each tile diff; `SPIKE_PRESENT_COPY=1` copies the screens into a present set instead of the display transfers writing it; `SPIKE_NOPRESENTTHREAD=1` presents from the renderer thread as before; `SPIKE_GPUTIME=1` turns on GPU timestamp queries, whose `gpu` figure in the stats line is the GPU timeline per frame (polling them costs the renderer thread 12%, so they are off by default), `pt a/b` frames presented and dropped by the present thread.

- 2026-11-06, Radiant Historia: Perfect Chronology, launch error 139: the title has a colon and `/data` is
  exFAT, so `3ds/savedata/<title>` could not be made and `FormatSaveData` wrote to a null file. Fix in
  `src/services/fs.c` (forbidden characters replaced on every platform, null check on the format info file).
  Built as pt27 (md5 7c1d3dd9), on the userdata copy the game ran 75 s at 60 fps and made
  `savedata/Radiant Historia  Perfect Chronology`; state check against pt26 both ways 14/14 chunks same.
  Installed 2026-11-06 14:20 UTC; pt26 kept as `ctremu.installed-1106-pt26`. `rom-run.sh` on the handheld runs any
  game on the copy.

- 2026-12-03, Scribblenauts Unlimited booted to a blank title, a frozen intro and a level with only its sky
  (no ground, no Maxwell), with the image engine and with every `SPIKE_*` change off. Three fixes in the fork,
  built in the VM as `~/3ds-spike/tanuki-scrib` (from `tanuki-dkc`, the image's 6b2dfadb), md5 9f734070, copy in
  `.cache/scrib/ctremu.fix4`; not installed, not in an image:
  - depth clears (`gpu_gl_clear_fb`): the fill pattern repeats through memory, so a 16-bit fill of 0xffff on a
    D24S8 buffer is depth 1.0 and stencil 0xff. Tanuki read it as depth 0xffff/2^24 (0.004), so nothing behind it
    passed the depth test: every mesh was missing, only the untested quads (sky, text) showed. Now decoded by fill
    width and depth format;
  - display transfers into memory that is not a screen (`gpu_display_transfer_fb`, `GW_TRANSFER_FB`): were
    dropped; now a GPU blit (scaled, flipped, alpha opaque for RGB formats) into a framebuffer at the
    destination, so render to texture or a later transfer from there finds it. Guest memory is not written;
  - `SPIKE_HASHTEX=1` (set by `run.sh` for Scribblenauts): the intro is a video whose Y/U/V planes the CPU
    rewrites with no cache flush, so it froze on its first picture with `HashTextures = false` (our
    `ctremu.ini`). The override is applied after `save_config`, so the shared ini keeps its value.
  File reads into linear or video memory now also mark textures there stale (`fs_read_into`). Checked on the
  RG DS with a copy of userdata: title, menu, the whole intro and Edwin's Farm at 60 fps (renderer ~5 ms);
  Mario Kart 7 race same speed and picture as 6b2dfadb, 3D Land and NSMB2 boot normally. Tracing builds:
  `.cache/scrib/mktrace.py` (`SPIKE_DRAWLOG=<frame>` lists draws, textures and transfers for two frames).

- 2026-11-06, Super Smash Bros. stops on an NFC error: the engine had no `nfc:u`, so the stub answered the
  event requests without handles. `src/services/nfc.c` is a reader with no amiibo in range (state, both events,
  communication status; tag reads answer 0xc8a17600). The game's own log showed the calls: 0x03, 0x04, 0x06, 0x0f, 0x12.

- 2026-11-06, Smash then crashed ~60 s in, in the JIT (register allocator, then constant propagation), always under
  `jit_list_step`: compiling a listed block ahead of time also compiled its link targets unchecked, and those were
  sometimes data ("unknown coprocessor cp12"). Now `jit_link_ok` allows a link ahead of time only to a compiled block
  or a listed one whose hash matches, and blocks compiled as link targets while playing go on the list as well.
  pt30 (md5 bba1d318): Smash 2 x 150 s to the character select at 60 fps, no crash; Mario Kart 7 race 2 x 100 s mean
  60.00 fps, no window under 57; state check against pt27 loads and runs both ways (SVCS +1 byte, OBJS +30 bytes:
  the NFC state and events; 12 other chunks same). Installed 2026-11-06 14:55 UTC, pt27 kept as
  `ctremu.installed-1106-pt27`. `/tmp/sum.py` on the handheld is gone (reboot).

## Silent offscreen benchmark

Use a build with `SPIKE_CORE_BENCH` from the local fork. Run it in a disposable copy of
the game profile with the engine's Mesa library paths set, a compatible checkpoint at
`race.dss` and absolute paths in `ENGINE` and `ROM`. Keep the launcher running.

```sh
printf '0 A\n' > route
unset SPIKE_SKIP SPIKE_QUIT_AT SPIKE_NOWORKER SPIKE_SKIPDRAW SPIKE_TINYSCISSOR
unset SPIKE_PRESENT_DIRECT SPIKE_SHOTS SPIKE_SHOT_EVERY
unset SPIKE_BENCH_PANELS SPIKE_BENCH_STACKED SPIKE_BENCH_HASH
export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy EGL_PLATFORM=surfaceless
export SPIKE_NOGUI=1 SPIKE_PANELS=1 SPIKE_PIN=1 SPIKE_NOASYNC=1 SPIKE_CORE_BENCH=840
export RGDS_AUTOSAVE=0 RGDS_NATIVE_AUTOLOAD=1 RGDS_AUTOSTATE_FILE="$PWD/race.dss"
export RGDS_CONTROL_FILE="$PWD/control" SPIKE_INPUT="$PWD/route" RGDS_3DS_VIEW="0 0 0 off"
export RGDS_3DS_SCALE=2 mesa_glthread=true
timeout -k 3 130 nice -n 5 "$ENGINE" "$ROM" > run.log 2>&1
```

Check for a successful state load ending in `ms: 1`, dummy audio and a clean exit.
Use `python3 tools/tanuki3ds/benchmark.py run.log` from the repo with the copied log.
The fork forces offscreen video and dummy audio, suppresses audio queuing and bypasses
the frame limiter. The panels flag selects the handheld filter settings. Keep the
same route, cache and checkpoint across runs.

For pixel comparisons set `SPIKE_SHOTS` to a fresh directory and `SPIKE_SHOT_EVERY=240`.
Those runs emit `CORE_CAPTURE` instead of timing data. Compare the four BMPs at ticks
240, 480, 720 and 960 across configurations.

### Dual-screen offscreen replay on the Plus

Keep the offscreen settings above and set `SPIKE_BENCH_PANELS` to one of the values below.
The benchmark produces two 1024×768 offscreen images per pair and drains the GPU
at the timing boundaries. It flushes after each draw.
All modes exclude display swaps, refresh waits and scanout. Leave direct presentation
unset. Use the same fixed filter throughout a replay.

| Value | Work per rendered guest frame |
| --- | --- |
| `copy` | Copy both completed images into the presentation buffers, fence them, then draw both layouts. |
| `exchange` | Exchange completed texture and framebuffer pairs with the next slot, retaining the fences. Restore missing pixels from the previous slot on partial updates. |
| `inline` | Draw both layouts from the renderer's own textures, without the handoff. |
| `shared-copy` | Copy into presentation buffers and consume them on a separate thread with a shared GL context. |
| `shared-exchange` | Exchange only updated textures and framebuffers. Keep each screen's latest slot until its next update. Draw both layouts on the separate thread. |

Both exchange modes keep independent slots for the two source images. A partial
transfer restores pixels from the last slot for that screen. An unchanged screen
still gets drawn. For a before-and-after test, use `shared-exchange` with both
binaries and compare all panel hashes. On failure the tool reports the first
difference and the total number of mismatches for each screen.

Leave the variable unset to run the original combined-window test. Use a matching checkpoint,
the default two-screen fit and a separate log per run. For example, after the environment setup above,

```sh
for run in shared-exchange1 shared-copy1 shared-copy2 shared-exchange2; do
    SPIKE_BENCH_PANELS=${run%?} timeout -k 3 130 nice -n 5 "$ENGINE" "$ROM" > "$run.log" 2>&1 || exit 1
done
```

For a sustained-rate check, use `SPIKE_BENCH_WINDOWS=1` with a measured duration
divisible by 60, for example `SPIKE_CORE_BENCH=1200`. Both contexts drain at
each boundary, adding synchronization overhead. The CSV includes the number
of 60-tick intervals completed in one second or less and the slowest interval.
Use separate logs for live scale commands and timing runs. A change during the
replay invalidates a fixed-scale result.

Summarize the logs with `benchmark.py`. Check the layout column, the successful state load and
the rendered count before comparing rates. For capture runs, use a different empty directory
per mode and compare both files at each tick, for example `240t.bmp` and `240b.bmp`.
The shared modes block instead of replacing queued frames. The consumer waits for each
distinct producer fence before drawing and the producer waits before reusing a slot.
Each timing boundary drains both contexts and checks the number of completed pairs.
The shared offscreen test cannot confirm physical display stability.

For a complete pixel comparison on a 60 Hz game, leave the screenshot variables unset.
This reads back both 1024×768 RGBA images on every tick, including the warm-up. It
serializes frames and can take several minutes. Use the stderr logs for this check.

```sh
for mode in shared-copy shared-exchange; do
    SPIKE_BENCH_HASH=1 SPIKE_BENCH_PANELS=$mode timeout -k 3 300 nice -n 5 \
        "$ENGINE" "$ROM" > "$mode.hash.log" 2>&1 || exit 1
done
python3 tools/tanuki3ds/benchmark.py --compare-hashes shared-copy.hash.log shared-exchange.hash.log
```

The comparison checks that both XXH3 hashes occur in order for every tick and rejects
incomplete runs. It can detect a difference between the paths. A defect common to both
paths or a race hidden by synchronous readback can still escape detection.

### Matched 2× boot interval

The [libretro probe](test_libretro.c) runs Peel v0.2.0's fixed-scale Azahar core
directly in a surfaceless EGL context. It requests GLES 3, supplies a single 800×960
RGBA8 framebuffer, discards audio and never opens a display. Use a private profile
and the corresponding release's bundled Mesa libraries. Compile on ARM64 Linux
with the matching libretro header, EGL and GLES development headers. For example,
from a directory with the release core and libraries,

```sh
clang-19 -O2 -Wall -Wextra -I"$LIBRETRO_INCLUDE" "$REPO/tools/tanuki3ds/test_libretro.c" \
  -L. -Wl,-rpath-link,. -l:azahar_libretro.so -l:libEGL.so.1 -l:libGLESv2.so.2 -o probe
```

Create empty `save` and `system` directories in a scratch profile. Copy the release's
`core-options.cfg`, change `citra_resolution_factor` to `"2"` and set
`citra_screen_upscaling` to `"off"`. Use the core and Mesa tuning exports from
`run-peel` with the video clock governor on, async shaders set to 2, GL threading
enabled and `PEEL_GL_FRAMESKIP` unset. Point `LD_LIBRARY_PATH` to the private
runtime and `HOME`, `XDG_CONFIG_HOME` and `MESA_SHADER_CACHE_DIR` to the scratch
profile and its cache. Run `nice -n 5 ./probe "$ROM" > peel.log 2>&1` there.
Check the exit status, the GPU name, the count of 1,200 hardware frame callbacks
and the final bottom-up image in `last.rgba`. This bypasses the release frontend.

For Tanuki use the same ROM and the offscreen environment above. Unset
`RGDS_NATIVE_AUTOLOAD`, `SPIKE_BENCH_PANELS`, `SPIKE_BENCH_HASH`, `SPIKE_SHOTS`
and `SPIKE_SHOT_EVERY`. Use `SPIKE_BENCH_STACKED=1`, `SPIKE_CORE_BENCH=1200`,
`RGDS_3DS_SCALE=2` and the [boot input schedule](../../docs/3DS.md#reproducing-the-route)
as `SPIKE_INPUT`. The probe supplies that A-button schedule internally. The two
tests drain the GPU at ticks 3,600 and 4,800. Exclude allocation failures and
incomplete runs. Compare stderr logs with `benchmark.py tanuki.log peel.log`.
The rate measures the selected interval only. Report the driver settings and
cache history with it. Neither test measures physical refresh or input latency.

### Ultra Sun at 2× on the Plus

Use the stacked offscreen setup above with a fresh profile for every run and
the European Ultra Sun CCI (00040000001B5000). Set `SPIKE_BENCH_WINDOWS=1`
for both engines. Use `./probe "$ROM" --ultra-sun` for Peel and keep Tanuki's
original A schedule. The probe holds A from tick 2,745 instead of 2,700 so
the two initial setup sequences reach the same dialogue with Kukui holding
a Poké Ball. Verify the scene again after any core or input changes.

Use `python3 tools/tanuki3ds/benchmark.py --half-rate tanuki.log peel.log`.
The flag requires exactly 600 Tanuki draws per 1,200 stacked ticks. Peel
reports 1,200 callbacks. Compare elapsed time over the same emulated interval.
A callback may repeat an image. To compare Tanuki images separately, unset
`SPIKE_BENCH_WINDOWS`, set `SPIKE_SHOTS` to an empty directory and set
`SPIKE_SHOT_EVERY=301` to sample odd draw ticks. Exclude capture runs from
timing. On builds with GPU depth packing, `SPIKE_PBO_DEPTH=1` selects the
original depth readback for comparison.

### Ultra Sun outdoor walk on the Plus

Start a separate game and save facing the front door from the road beside the
fence. Use the same unmodified in-game `main` file in both private profiles.
Keep the game's archive settings intact. In the Tanuki test profile the
`.formatinfo` fields were one file, one directory and duplication enabled.
They correspond to the Peel save's archive metadata. Never copy these files
over a player's existing save.

Generate both scripts from a single sequence. Tanuki's `SL`, `SR`, `SU` and
`SD` inputs move the Circle Pad at full deflection. Its existing `CLEFT` and
related inputs still address the C-stick.

```sh
python3 tools/tanuki3ds/ultra_sun_route.py /tmp/sun-walk
# Tanuki environment in the private profile
export SPIKE_INPUT=/tmp/sun-walk/tanuki.keys SDL_AUDIO_DRIVER=dummy
# Peel environment in its own profile
export PEEL_KEYS=@/tmp/sun-walk/peel.keys PEEL_NOAUDIO=1 PEEL_FRAMES=9600 PEEL_SEG=60
python3 tools/tanuki3ds/benchmark.py --frames 2220 9420 peel.log tanuki2.log tanuki3.log
```

Run one engine at a time with exclusive access to both displays. Stop Tanuki
through the control channel after 9,600 ticks. Keep automatic skipping on,
use the regular dual-panel path and verify both scenes. Frame-counter timing
can move the character a little between engines. Checkpoints near 2,250,
2,550, 4,620, 7,650 and 9,220 should show a moving character outside the house.
Exclude load screens, dialogue and menus. The last two minutes of guest time
are rounded to whole windows by the parser. The percentage below 30 counts
elapsed time in reporting windows averaging fewer than 30 completed pairs/s.
It cannot verify unique frames or individual frame times.

### Repeated live resolution changes

The normal presentation path has one pair in use, one queued and one being
written. The exchange benchmark can pin two independent textures per pair
and needs five slots. Save the most recent images across a resize and skip
copies of scratch slots. The depth fallback allocates pixel buffer storage
on first use. Rebuild the bundled Mesa with `build-mesa.sh` as well. Its
Panfrost idle buffer cache limits each size bucket at or above 512 KiB to
12 MiB. An age limit alone kept several resolutions resident.

Use a private copy of the Mario Kart 7 state with the launcher running, the
shared-exchange benchmark and dummy audio. Start at 2× and apply 1.25×, 1.5×,
1.75×, 2×, 2.25×, 2.5×, 2.75×, 3×, 1× and 2.5×. Allow 300 ms after each
acknowledgement. Repeat with Mesa threading on and off for 1,120 measured
ticks each. Require ten acknowledgements per run, a clean exit and at least
105,000 KiB of MemAvailable at each half-second sample.

### Matching gameplay inputs on the original RG DS

For Donkey Kong Country Returns 3D (Europe), use
`python3 tools/tanuki3ds/mario_route.py dkcr dk-inputs`. Restore a private
copy of the same `slot0.dat` at Jungle Hijinxs before every run. The
script selects the level, taps X to leave the hut and alternates movement
and jumps near the first tutorial. Check both panels after tick 4800.
Compare opening ticks 600–1680 separately from gameplay ticks 3060–4560
with `compare_scanout.py --frames`. Verify that the HUD, scenery and
motion match before comparing speeds. The earlier A-only survey used
empty saves and reached a different scene.

For Mario Kart 7, generate the inputs with
`python3 tools/tanuki3ds/mario_route.py mk7 kart-inputs`. Use private
profiles and hold A through the race. Capture both panels at 4850, quit
after 4910 and compare ticks 1200–4800 for the route and 3600–4800 for
the race. Use the same automatic frame skipping for both Tanuki runs.
A full-stereo control can skip images so check the overlap of the
sequences before interpreting a different hash at a single tick.

For 3D Land and NSMB2, start each engine with a private copy of the same save. The routes assume
the first save slot opens World 1 and the NSMB2 map starts near the castle.
Verify both end captures show World 1-1. Set `SPIKE_INPUT` to the absolute
path of `tanuki.keys`, and `PEEL_KEYS` to `@` followed by the absolute path
of `peel.keys`. Run past tick 3300 for Land and 6660 for NSMB2. Disable
overlays and use 2× with both 640×480 displays. Follow the GPU path below
with Peel 0.2.11 and the patched Tanuki engine. The sampler reads 200×120
points from the centered 640×384 game area on the original model.

```sh
python3 tools/tanuki3ds/mario_route.py land land-inputs
python3 tools/tanuki3ds/mario_route.py nsmb2 nsmb2-inputs
python3 tools/tanuki3ds/compare_scanout.py --frames 1800 3120 land/{peel,tanuki}/trace
python3 tools/tanuki3ds/compare_scanout.py --frames 3600 4560 nsmb2/{peel,tanuki}/trace
python3 tools/tanuki3ds/compare_scanout.py --frames 5520 6480 nsmb2/{peel,tanuki}/trace
```

To check the mono path, record a separate control trace with
`RGDS_KEEP_RIGHT_EYE=1`, `SPIKE_SKIP=7` and `SPIKE_NOCADENCE=1`. This
keeps all the draws in the measured 3D Land section, even when the game
slows down. Allow extra ticks for the presentation queue to drain. Require
a contiguous sequence of matching hashes, including repeats, in that
control. Also compare both full-panel captures at tick 3300 against a
normal run with the right eye enabled.

```sh
python3 tools/tanuki3ds/compare_scanout.py --frames 1800 3120 --reference control/trace mono/trace
```

### Counting distinct images on the Plus

Use [the same outdoor walk](#ultra-sun-outdoor-walk-on-the-plus). These
patches are for private diagnostic builds only. Run each in a fresh directory
with one exclusive display owner. The sampler assumes a single game launch,
a fixed linear XRGB scanout pool, the default fit and 1024×768 panels. It
keeps read-only mappings until the diagnostic process exits. Do not ship
the test SDL library or reuse the process across games or display changes.

- For Peel 0.2.0 set `PEEL_TRACE` to an absolute output filename and
  `PEEL_CONTENT_TRACE=2` for scanout hashes. Mode 1 reads a render target
  before display and cannot be used for this comparison. Verify 800×960
  geometry, fixed 2× and no FPS overlay.
- For the Plus hardware scaler, start with the patched SDL and matching engine
  above. In private copies apply [scaled-sdl.patch](scanout/scaled-sdl.patch)
  and [scaled-trace.patch](scanout/scaled-trace.patch) respectively. Set
  `RGDS_PANEL_SCALE=1`, Smooth fill, normal lower screen, no frame, shader
  or overlay. Check both plane test messages and read the active source
  and destination rectangles. The hash samples the source crop before
  display filtering. The diagnostic library and core stay out of bundles.
- For the original GPU path only, in a separate SDL 3.2.24 source tree apply [sdl.patch](scanout/sdl.patch).
  Build the KMSDRM shared library. Apply [trace.patch](scanout/trace.patch)
  in a private Tanuki tree to mark the top window and count scripted inputs.
  In the updated fork set `SPIKE_PANEL_EXCHANGE=1` for the experimental
  texture handoff. Unset it for the copy control. The new path still writes
  private screen textures and exchanges complete texture/FBO pairs at
  handoff. The presenter uses its own sampler for filter changes. This is
  separate from direct transfers, which stay disabled on physical panels.
- Load the diagnostic SDL only for the test process. Set `TRACE_TOP=1` and
  `RGDS_FPS=0`. Confirm the mapped library and inspect the output file
  `trace` for alternating H and F records. Do not enable direct presentation.
- Use one trace per run. Keep the five route checkpoints and verify movement.
  The sample excludes the starting tick and includes the end tick.

```sh
python3 tools/tanuki3ds/compare_scanout.py --frames 2220 9420 peel/trace tanuki/trace
```

Peel samples the 800×480 top image every fourth pixel on each axis from
its flip callback. SDL reads the previous confirmed front buffer before
the next swap, sampling 200×120 points from the 1024×614 game rectangle.
An F record carries a timestamp and the associated guest tick. SDL uses
a zero placeholder for the sequence number. Both hash RGB in row order
using 64-bit FNV-1a, one packed pixel per step. Compare fingerprints
within each run only. Neither hashes nor absolute timestamps are comparable
across the two output sizes. A pixel change between sample points can be
missed. The measurement itself costs several milliseconds per flip.

`distinct_hz` counts different fingerprints over the window. In looping
or static scenes use `change_hz` as well. A return to a previously seen
image counts as a change. Timing runs without this probe remain useful for
checking observer overhead.

### Stencil-only texture reads on the Plus

For the Ultra Sun outdoor comparison, enable `SPIKE_PANEL_EXCHANGE=1`
and `SPIKE_STENCIL_ONLY=1` alongside the scanout probe above. Keep
`SPIKE_PRESENT_DIRECT` unset. The test counts compact conversions in
the log starting at `Stencil-only pass 1`, then once every 500 passes.

When a full current D24S8 surface is reinterpreted as RGBA8, red holds
stencil. With fragment lighting disabled and all texture operands selecting
red or its complement, Tanuki can draw the stencil aspect directly to R8.
It must rebuild the full packed texture if another draw needs depth bytes.
The screen presenter waits on the producer fences on the first panel, since
both panel draws run consecutively on one GL context. The completion fence
for reuse still follows both draws.

The outdoor test exercises only one game and scene. Before enabling the
compact path by default, check mixed-channel reads of the same surface,
lighting changes, texture eviction and save-state restoration against the
full conversion path. Compare identical guest frames for pixel correctness.

### Framebuffer sampling and fullscreen effects

Start from the stencil configuration above. Enable `SPIKE_SAMPLE_COLOR=1`
to sample a dirty color attachment directly when it matches the entire
requested texture and is separate from the draw target. The source stays
dirty so a later read that needs a snapshot can take one. Shadow and
depth reads, subrectangles and feedback to the active target use the
existing paths. Look for `Borrowed color` in the renderer log.

Enable `SPIKE_SIMPLE_STATE=1` to bypass identity blending, copy logic
operations and depth tests that always pass with no writes or stencil
test. The three fullscreen filter draws in the Ultra Sun walk still run.
Both flags are experimental. Test feedback, sampler changes and repeated
resolution switches before enabling them generally.

Keep the normal `SPIKE_SKIP=3` for the initial comparison. The separate
2× scheduling experiment sets `SPIKE_SKIP=4` in a **private copy** of
the engine launch script. It sets this variable internally, so exporting
it before launch alone has no effect. An extra pending guest tick may
increase input latency. Leave direct presentation disabled on the Plus.

### Geometry shaders

[rgds-gsh.patch](rgds-gsh.patch) compiles geometry shaders to ARM64
(`src/video/shaderjit/gshjit.c`). They ran in the interpreter before. The vertex
compiler is unchanged. The new one keeps the interpreter's arithmetic order and
exact reciprocals, and carries registers between primitives. Programs with EX2,
LG2, BREAK or an unusual jump stay interpreted and log `is interpreted`.
`SPIKE_NOGSHJIT=1` interprets everything for a control run. Vertices are also
unpacked with one lookup of the output map per draw. The patch corrects the
interpreter's MAX, which returned minus infinity whenever its second operand was.

```sh
sh tools/tanuki3ds/test_gsh.sh PATCHED_CHECKOUT
```

This runs 6,000 random programs through both and compares outputs, registers and
triangles, then times a particle quad. On an Apple silicon Mac and in the Linux VM
all programs compiled and 299,982 triangles matched. The quad took 237 ns
interpreted and 76 ns compiled on the Mac. These draws still run their vertex shader
on the CPU.

In the VM, the opening of Fire Emblem Awakening ran 12,000 primitives through both
paths with no difference. They took about 650 ns interpreted and 340 ns compiled on
Apple cores, and 21 captured frames were identical to the interpreter and to the
engine without the patch. That is about 8 ms of interpreter time over the whole
opening, so expect no visible gain there. Super Mario 3D Land, New Super Mario
Bros. 2 and Ridge Racer 3D also contain geometry shaders, but their openings did not
use them.

On the original RG DS (21 December 2026) the same 6,000 programs match and the quad
takes 1829 ns interpreted and 449 ns compiled. Booting Fire Emblem ran 11,000
primitives with no difference, at 2025 and 740 ns each. The frame rate does not
change: offscreen at 1×, 1,200 ticks and three runs each, 145.1 ticks per second
compiled and 144.5 interpreted, within the spread between runs. Mario Kart 7 is the
same as the 0.9.4.2 engine (97.2 and 97.5). Saved scenes in Super Mario 3D Land,
Ridge Racer 3D, New Super Mario Bros. 2, Mario Kart 7, Super Smash Bros. and Ocarina
of Time used no geometry shaders. A scene that leans on them is still to be found.
The Plus has not been measured.

Mario Kart 7 crashes while loading in the VM's Mesa (`glTexImage2D` in
`load_texture`) with and without this patch.

### Local wireless tests

Run `CFLAGS="-fsanitize=address,undefined" sh tools/tanuki3ds/test_wireless.sh`.
The fixture runs the patched IPC handlers with simulated guest memory and kernel
events. Linux uses two connected UDP sockets on loopback. macOS uses a local
datagram socket pair. The [game checks](../../docs/3DS.md#two-player-local-wireless-preview)
cover a separate path that boots the actual titles.

An accepted Nearby invitation supplies `RGDS_CTR_WIRELESS` and Play Link sets
up the two addresses on wlan0. The engine polls one nonblocking socket per
emulated frame. It sends a heartbeat after 100 ms of silence and drops a peer
after five seconds. The transport is specific to this engine. A matching peer
can send game packets during the session, so play with a trusted friend.
The ARM build requires OpenSSL 3 headers and libcrypto.so.3. The launcher starts the
radio before the guest opens its lobby because Mario Kart 7 wraps a player record
during boot. The first wrap can wait up to ten seconds for the other endpoint.
The virtual consoles use OpenSSL to agree on an ephemeral APT key for that run.
The fixture checks the 96-byte player record round trip and rejection of a
modified record. On macOS install Homebrew openssl@3 or set OPENSSL_PREFIX.
For IPC layouts see
[3dbrew NWM](https://www.3dbrew.org/wiki/NWM_Services),
[3dbrew DLP](https://www.3dbrew.org/wiki/DLP_Services) and
[libctru UDS](https://github.com/devkitPro/libctru/blob/master/libctru/source/services/uds.c).

### Shader constants

A generated fragment shader used to read its light colors and combiner
constants from a uniform block. On the Mali-G52 each read was a load for
every pixel. Mesa's `BIFROST_MESA_DEBUG=shaderdb` put New Super Mario
Bros. 2's lit shaders at 9 to 10 load cycles, 4 arithmetic and 1.5 texture.
[rgds-fsconst.patch](rgds-fsconst.patch) rewrites the text as it is compiled,
so each shader gets only the constants it uses in one plain `fsc` array.
The driver keeps those in registers, and the load cycles drop to zero.

The saved program lists keep the original text, so older engines can still
read them. The stand-in (uber) shader stays on the block. Set
`SPIKE_NOFSCONST=1` to compare. Results differ from the block only by
rounding in the shader compiler.

```sh
sh tools/tanuki3ds/test_fsconst.sh PATCHED_CHECKOUT
```

### Surface width in Super Smash Bros.

Smash draws its top screen into a 512×400 surface, uses 480 of the 512 and
has the display transfer average them to 240. That is the console's own
antialiasing. At 2× it made 960 lines for the 384 an original RG DS shows.
[rgds-smash.patch](rgds-smash.patch) renders that side at half the scale when
the setting is 2× or more, so 480 lines remain. It applies to this title on
640×480 panels only. The Plus shows 614 lines and keeps the full width.

The size alone selects the surface, through `fb_xscale`. Any new code that
turns a framebuffer width into pixels must use it. States still store the full
width, so older engines read them. Set `RGDS_FULL_WIDTH=1` to compare.

### Taller 3D view

The top screen is 5:3 and the panels are 4:3. Unless a game's `ctr.ini` has
`tall=0` ([rgds-tall.patch](rgds-tall.patch), on by default since
[rgds-fill.patch](rgds-fill.patch)), 3D scenes are drawn a quarter
taller and fill the panel. Scene vertices are squeezed to 4/5 of their height
before clipping, and `rgds_bridge_layout` stretches the picture back.

- The factor is added to the vertex shaders as they are compiled, and only
  when the game starts with the setting on. The saved program lists keep the
  original text, and with the setting off nothing changes.
- `tall_draw` picks the draws: into the surface the top screen is copied from,
  over all of it, with a projection of exactly 400:240 (`tall_projection`).
  A camera looking straight on from the middle is a flat layer, and so is a
  draw without depth that has no culling or fewer than 60 vertices.
- `tall_frame` turns the view on after four frames with a scene and off after
  45 without one. The panel then goes back to 5:3.
- The direct KMS plane is not used while the setting is on, so by default it is
  not used at all.

Mistakes show up as a squeezed or stretched part of the picture: log
the projection, depth test, culling and vertex count of that draw first.

### Wait loops and generated code

A game thread that waits for another one often does so in a loop, without a
system call. Donkey Kong Country Returns 3D spent half of the emulation thread
in one. [rgds-spin.patch](rgds-spin.patch) finds such loops when they are one
block long (`optimize_spin`): no pass changes a register it also reads, and a
check while running shows that the last pass changed no memory. Every further
pass must then be the same, so the rest of the time slice is charged in whole
passes without running them. Game timing stays exactly as it was.
`RGDS_NO_SPIN=1` turns it off.

[rgds-jit.patch](rgds-jit.patch) shortens the code itself:

- All four flags of an addition or subtraction are saved with one `mrs`. Where
  C and V are known beforehand this is slower on a Cortex-A55 and is not used.
  `RGDS_NO_FLAGS=1` turns it off.
- x25 holds the cycles left and x26 the inline cache, so `SAVEDREGS_COUNT` is 6.
  An indirect branch takes 10 instructions instead of 22.
- The byte instructions (`uadd8`, `usub8`, `ssub8`, `sel`) no longer call C.
  V7 holds their GE flags as byte masks. The flags are not stored if
  they are set again first (`ge_dead`), which must stop where a skipped path
  joins: missing that broke 1 in 4000 random programs.
- Flags are not stored when every way out of the block leads to code that sets
  all four before reading them (`optimize_deadflags`). It never looks past the
  first branch. `RGDS_NO_DEADFLAGS=1` turns it off.
- YUV to RGB conversion of films does eight pixels at a time.

`test_film.sh TREE` in the VM proves all of it against plain C and the
interpreter, 20000 random programs included. Run it after any change to
the code generator. It takes about 30 seconds. A new optimizer pass needs a
switch, used for the reference run too, since the interpreter runs the
optimized code. Break the pass on purpose once and see the test fail.

[rgds-panels.patch](rgds-panels.patch) skips the hidden right eye on the
Plus's 1024×768 panels too, not only at 640×480. `SPIKE_BENCH_STACKED` draws
800×960, so without `SPIKE_AS_PANEL=1` it measures both eyes and is no measure of
speed on the handheld.

### Shrinking while copying, and Smash's top surface

[rgds-shrink.patch](rgds-shrink.patch) saves graphics time at high resolution.

- A display transfer used to copy the screen at full size, and the panel's
  draw then shrank it. When the screen has more pixels than its panel shows,
  the transfer now shrinks it with the same filter (`screen_shrink`), so the
  pixels shown do not change. Whole pixels, screen looks from number 2 up and
  the Plus's plane output keep the full size. `RGDS_NO_SHRINK=1` turns it off.
- Smash and many other games never clear the surface they draw a screen in,
  and the Mali loads the last picture's color and depth back first.
  `surface_restart` clears it before the first draw after it was shown, when
  nothing in it can be seen again. Either that draw replaces color, depth and
  stencil over the whole visible area without reading them, or it is for the
  other screen, in games that draw both in one surface. The size of the draw
  comes from the viewport and scissor, not from its triangles. A texture copy
  into the surface keeps it. [rgds-restart.patch](rgds-restart.patch) made
  this a rule for every game: Mario Kart 7 at 3× went from 65 to 88 ticks/s
  and New Super Mario Bros. 2 from 65 to 70, offscreen on the RG DS.
  `RGDS_NO_RESTART=1` turns it off.

The first only runs with exchanged textures, as on the panels. To test it use
`SPIKE_BENCH_PANELS=exchange`, and `SPIKE_BENCH_SIZE=640` for the original
RG DS's panels. On that handheld preload a 640×480 window surface.

### Smash's Group menu, and the end of a match

Smash waits for the internet connection to close before it opens **Group**.
The `ac:u` stub never signalled that event, so the game froze.
[rgds-offline.patch](rgds-offline.patch) signals it for ConnectAsync and
CloseAsync, and reports that there is no connection.

Smash also swaps code modules (CROs) between its menus and a match. A module
loaded with a fix level gives its unneeded tables back to the game, which
loads the next module over them. We reported the full size and cleared those
tables on unload, which damaged the next module and crashed every match at its
end. [rgds-cro.patch](rgds-cro.patch) returns the kept size, marks the module
`FIXD` and leaves the dropped tables alone. Unloading must still make the
header's addresses relative again, because the game reads them afterwards.

### Copied textures with smaller levels, and cube maps

Fire Emblem Awakening copies its finished 3D scene into a texture, then
shrinks that copy into the texture's smaller levels with display transfers.
Those transfers find no framebuffer to read, so the levels kept their old
contents and the scene was pasted back black.
[rgds-cube.patch](rgds-cube.patch) makes the levels from the copy instead
(`gpu_gl_texture_copy`). It does this for every copy from a framebuffer
that covers a texture with more than one level.

The same patch adds cube maps on texture unit 0, which were drawn plain white.
`load_cube` keeps up to 16, apart from the texture cache, and compares their
contents once a frame. Faces the GPU itself drew are not read back, and
shadow cube maps are still white. A cube map shader is saved under its own
type (`TEX0_CUBE`), because older program lists hold white shaders under the
register's value.

### Updates, cheats, friends, the bridge and automatic resolution

Seven patches, applied in this order after `rgds-cro.patch`. **None has run on a handheld yet, and no real update or
extra content file has been tried.** For the player's side see [Nintendo 3DS](../../docs/3DS.md#updates-extra-content-and-mods).

| Patch | Holds |
| --- | --- |
| `rgds-content.patch` | CIA files, updates, extra content and mods read in place, and what that means for states |
| `rgds-cheats.patch` | The code machine, its files and the database reader |
| `rgds-friends.patch` | Local wireless for every game, and a goodbye when a player leaves |
| `rgds-bridge.patch` | One answer to every menu command, the cheat and session lists, safer saving |
| `rgds-autoscale.patch` | Automatic resolution, and smoother resizing |
| `rgds-restart.patch` | [Clears a surface](#shrinking-while-copying-and-smashs-top-surface) before a draw that covers it, in every game |
| `rgds-fill.patch` | [Fill screen](#taller-3d-view) on unless a game's `ctr.ini` turns it off |
| `rgds-keep.patch` | Leaving a game without waiting for the card: the new save point takes its place at once, `ctremu --rgds-keep` puts it on the card after the game is gone, and the last one stays as `.before` until then. The next start checks a save point that still has one and goes back if it is broken. Packing uses all four processors, which needs `build-tanuki.sh`'s own zstd |
| `rgds-keyboard.patch` | The software keyboard, from [mh-mazen's pull request](https://github.com/kleinrein/Tanuki3DS-rgds/pull/1): `rgds-launcher --game-keyboard` over the lower panel while the game waits. It starts with the game's own text, makes way for the game menu and comes back with what was typed. A save point made meanwhile still waits for the answer |
| `rgds-rows.patch` | Copies that start above their framebuffer. Since the resolution became a fraction, their negative first row turned into 2147483647: Tales of the Abyss had sound but no picture, and Metroid: Samus Returns a striped upper screen |
| `rgds-vectors.patch` | The ARM11's short vectors: with a length set in FPSCR, one VFP instruction works on several registers. Only the first was computed, which left out Tales of the Abyss's characters. A game that never sets a length gets the code it always got; the first time one is set, all code is made again and knows it from then on |
| `rgds-exclusive.patch` | `strex` fails after another thread had its turn, as on the console. It always succeeded, so a thread switch between `ldrex` and `strex` could lose a lock or a wake-up and leave a game waiting for ever. Making all code again during the opening film of Tales of the Abyss hit it every time: the film stopped |

`src/rgds_ext.h` holds the functions these parts call in each other. `test_content.sh`, `test_cheats.sh [cheats.db]`,
`test_wireless.sh`, `test_bridge.sh`, `test_autoscale.sh`, `test_keep.sh`, `test_keyboard.sh` and `test_vectors.sh` take the code out of the patches and run it on the Mac,
without a game.

#### Content

The runtime decides what a start uses and writes it to `session/ctr-content.tsv`, named in `RGDS_CTR_CONTENT`. Without
the variable the engine runs the plain game. It opens everything read-only. A mod's files are laid over the game's
RomFS by rebuilding its tables in memory. Code changes go in as `exheader.bin`, `code.bin`, then IPS or BPS. A mod that
cannot be applied in full stops the start with exit code 4 and one line, `rgds content: <reason>`.

A state made without such files is byte for byte the format it was. One made with them is **version 4**: it has a small
`CONT` chunk before the first memory chunk, and the content file itself after the compressed part, ending in
`T3DSCONT`. A state that does not fit is refused before the machine is touched and its file is left as it is. An engine
from before this sets a version 4 file aside by renaming it.

#### Cheats

`cheats.db` is built on the Mac from a local checkout of [Sharkive](https://github.com/FlagBrew/Sharkive) at
`aeab5fd3b001ed22c013efd1a02b092575d825ed`. Nothing is downloaded.

```sh
python3 tools/tanuki3ds/build_cheats.py SHARKIVE build/cheats.db    # also writes build/cheats.LICENSE
```

It holds 11,958 cheats for 636 games in 300 KB. The engine cannot run 25 of them. Copy both files to `~/3ds-spike` in the
VM before `bundle-tanuki.sh`, or beside `ctremu` in an engine folder. Without them only the player's own codes work.

| Variable | Meaning |
| --- | --- |
| `RGDS_CHEAT_DB` | The database |
| `RGDS_CHEAT_DIR` | The player's own codes, `<title ID>.on` with what is on, and `<title ID>.trying` with those on trial |
| `RGDS_CHEAT_SHARED` | The owner's folder, looked in last for another profile |
| `RGDS_CHEATS=0` | No cheats: a session, or a profile that may not use them. A code patch in a loaded state is still taken out |

Every access is checked against the mapped memory, all cheats together stop at 200,000 steps a frame, and a cheat with a
line the engine cannot run is left out as a whole.

#### Bridge

A command the engine does not know is now answered with `unknown`. It used to be `shader-failed`, so the menu could not
leave a wireless session. `quit-discard` ends the engine, `load-content` says that a state needs other files, and
`quick-save` and `quick-load` work as in the other engines. `<control file>.cheats` and `<control file>.net` hold the
lists the menu shows. A save needs free space for 1.5 times the last state, or 64 MiB, and its folder is synced after
the rename.

#### Friends

The Nearby ID is `CTR` and the low half of the title ID, with `-` and the update's version when one is on. The engine
takes both lengths. `RGDS_PLAYER_NAME` is the name the other player sees, at most ten characters. `.net` has `live=1`
for any session and `linked=<seconds>` for how long the other player was really connected. From 60 on the runtime
takes the game as played together.

#### Automatic resolution

`RGDS_3DS_AUTO=1` turns it on, and `RGDS_3DS_AUTO=log` only writes down what it would do. `RGDS_3DS_SCALE` is where it
starts and `RGDS_3DS_AUTO_FILE` keeps where it ended. `rgds_autoscale.c` decides from half-second samples without a
clock or files of its own, so it is tested on the Mac. Panfrost's cycle counters give the load. Without them it never
changes anything. The ladder is 1×, 1.5×, 2×, 2.5× and 3×, up to 1.5× when Battery saver caps the GPU clock. While
`RGDS_3DS_AUTO_FILE` does not exist yet it also climbs during play, after 10 calm seconds per step. It is the default
(`tanuki::default_scale` in `src/platform/tanuki_scale.hpp`), measured on the RG DS only.
