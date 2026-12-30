# RG DS Play core notes

Developer notes for the libretro cores in [RG DS Play](PLAY.md): what we force, patch and hook, and what not to retry. Core packages are `os/buildroot/package/libretro-*`; player-side settings are in `play/src/core/libretro_core.cpp`.

[Hooks](#hooks-and-saves) · [ZX and C64](#zx-spectrum-and-commodore-64) · [Input pages](#keyboards-and-keypads) · [Mega Drive](#mega-drive) · [Arcade](#arcade) · [Atari, VB, handhelds](#other-cores) · [ScummVM](#scummvm) · [DOS and pointer](#dos-and-the-touch-pad) · [Flash](#flash) · [EasyRPG](#easyrpg) · [PS2](#playstation-2) · [Dreamcast](#dreamcast) · [Saturn](#saturn)

`RGDS_PLAY_CORE_OPTIONS="key=value;key=value"` overrides core options without a rebuild; each override is logged.

## Hooks and saves

The player looks up these optional exports with `dlsym`:

| Hook | Core | Use |
| --- | --- | --- |
| `retro_rgds_keypad` | gearcoleco, freeintv, a5200 | 12-bit keypad mask |
| `retro_rgds_pico_pen`, `_page`, `_set_page` | picodrive | Pico pen and pages |
| `retro_rgds_vmu` | flycast | VMU picture |
| `retro_rgds_loading`, `_cancel_autorun` | cap32 | CPC autorun |
| `retro_rgds_flush_saves`, `_pointer`, `_wants_keyboard` | ruffle | saves, pointer position, text focus (not used yet) |
| `retro_rgds_overlay_visible` | scummvm | its own menu is up |

Core-specific save files, under `userdata/emulators/rgds-play/saves/`:

| System | Files |
| --- | --- |
| Neo Geo Pocket | `ngp/<game>.flash` |
| DOS | `dos/<game>.pure.zip` |
| ScummVM | `scummvm/<game folder>/` (a demo and the full game must not share one) |
| EasyRPG | `easyrpg/<game folder>/Save01.lsd` ... |
| Flash | `flash/<game>/<host>/...` `.sol`; `server/<host>/<service>.amf` |

## ZX Spectrum and Commodore 64

- Fuse runs a 48K; a 128K only for tapes named for it alone or whose TZX header needs it (`zx_machine.hpp`). Fuse's own choice picks 128K for any name with "128" and breaks Out Run.
- No border (256x192). Map only Kempston, Start and L2: games read digit keys as joysticks.
- Don't use Fuse's fast load: it breaks SpeedLock. The player runs 16 extra silent frames per frame while `loader_tape_loading` is true.
- Patch `libretro-fuse/0002` adds that flag (ten or more loader-like port FE reads in two frames) and stops a tape unread for three seconds, so multiload games find the next part.
- A tape game at BASIC's prompt (`zx_at_prompt`, 107F at ERR_SP) is never kept as resume state.
- `peek` uses `memory_map_read`, exported by `libretro-fuse/0001`.
- C64 is VICE's fast `x64`: autostart, warp while loading. A `.tap` in a `c64` folder is a C64 tape, and the launcher hides disks an `.m3u` lists.

## Keyboards and keypads

`play/src/companion/keyboard.cpp` and `keypad.cpp` need no profile and count as the alternative view.

| Core | Keys arrive via |
| --- | --- |
| Fuse | `RETRO_DEVICE_KEYBOARD`, port 3 |
| VICE | `SET_KEYBOARD_CALLBACK`, positional map (C64 `+` is `RETROK_MINUS`) |
| blueMSX | polled; GRAPH `RETROK_LALT`, STOP `RETROK_END`, SELECT `RETROK_PAGEUP` |
| PUAE | keyboard callback, US positional; HELP `RETROK_INSERT`, Amiga keys Page Up/Down |

- A tap holds a key at least four frames; `Core::set_key` takes libretro key codes.
- MSX: the image carries C-BIOS and databases (`/usr/share/libretro/bluemsx`), copied into the BIOS folder without replacing files (`SYSTEM_FILES`).
- Amiga keeps both sticks as sticks (`puae_analogmouse=right`).
- Keypads use `Core::set_keypad`, the Pico `set_pico_pen`/`set_pico_page`, the 2600 switches `set_panel_buttons` (Stella reads L/L2, R/R2, L3/R3).

## Mega Drive

QuackShot's Rev A cartridge maps its halves to 000000 and 100000. PicoDrive doesn't and hangs, so the player gives it a temporary copy laid out as the bus sees it.

## Arcade

`libretro_core()` picks by set name: FinalBurn Neo for everything except the `ARCADE_SETS`, which go to mame2003-plus.

- `assets/arcade/sets.tsv` is written by `tools/arcade_sets.py` from FBNeo's DAT at the pinned commit; bump both together. Flags: `b` BIOS, `v` vertical, `x` not working, `m` two monitors.
- FBNeo options: vertical mode off (the player turns), 32-bit colour, high scores on.
- A vertical game asks for `SET_ROTATION`; the player turns the frame as it converts it. A set with no profile gets `tall_profile()`. Swap and frames are not offered, as they would break the halves.
- mame2003-plus is cut to the two-monitor boards by `two_monitors.py` (a few MB). Options skip disclaimer and warnings.
- A test keeps `ARCADE_SETS`, the core's list, the `m` rows and profile codes in step.

Checked with zero-filled sets on a Mac only (`test_tall_screen`, `test_two_monitors`), not with real sets on the handheld.

## Other cores

| Core | Settings and notes |
| --- | --- |
| Beetle VB | `vb_3dmode=side-by-side`, no separation; `picture()` is the left eye, `other_eye()` the right; L2/R2 kept off |
| ProSystem (7800) | difficulty switches start at A |
| a5200 | `a5200_bios` official if `5200.rom` exists, else Altirra; L, L2, R2 kept off (core keypad) |
| Beetle WonderSwan | upright flag (footer bit) sets portrait; output at 60 Hz |
| Beetle NeoPop | English; patch 0001 writes flash half a second after the last write, atomically |
| gw-libretro | no states (`NO_CHECKPOINTS`); package patch 0001 keeps game keys beside its menu for old simulators |

Atari, WonderSwan and Neo Geo Pocket were checked with hand-made carts on a Mac, not with real games.

## ScummVM

- RG DS OS builds the stable engines supported by the software renderer and bundled dependencies (`LITE=0 NO_WIP=1`) and installs the full `scummvm.zip` data archive.
- The launcher lists game folders and passes a `.scummvm` hook if present.
- `scummvm_pointer_device=mouse`; a finger on the top screen homes the mouse (pushed into a corner for one frame, then to the finger). Don't use ScummVM's own pointer mode: it clicks only on lift.
- Patch 0001 tells the player its menu is up. Patch 0002 autosaves on leaving and loads at start, never over the player's own save in that slot.
- Mac build needs `USE_MAD=0 DEBUG_ALLOW_DIRTY_SUBMODULES=1` and hand fixes to its old zlib, libpng and FreeType.

## DOS and the touch pad

DOSBox Pure 1.0-preview7. The player passes zips unopened (`open()` skips `unpack_game`); `FOLDER_EXTENSIONS` lists `.zip` first so a game's `.cue` isn't taken for PlayStation.

Options: `dosbox_pure_mouse_input=virtual`, on-screen keyboard off, `savestate=on` (not Pure's own rewind mode), auto mapping on, cycles auto.

### Pointer feel

Shared by DOS, Flash and ScummVM (`keyboard.cpp`):

- A 0.75 px slack removes resting wobble, then a light 1 Euro filter (`OneEuro`, 8 Hz at rest) runs once a game frame, just before the core reads input (`View::before_frame`).
- Gain rises smoothly with speed: 1.0 slow, about 1.5 steady, up to 3.4 for a flick.
- The lift is not followed, but filtered motion still owed is delivered. A tap clicks where the finger landed.
- Flash and ScummVM scale by the drawn picture (`View::set_pointer_scale`); DOS keeps DOSBox Pure's speed.
- Touch glow and ripples are drawn over the canvas (`frontend/touch_marks.hpp`).
- Don't go back to a heavier filter (1.6 Hz felt laggy).

`test_touch_pad_feel` checks jitter, tap and scale.

## Flash

Ruffle 0.8.0 wrapped as a libretro core in `play/ruffle`. No network: every request is answered from the game's own files, under the game's web address so site locks pass.

### Build

`tools/build_ruffle.py` cross-builds on the host with zig as linker (Buildroot's Rust is too old); `own_os_build.py` runs it and `package/libretro-ruffle` installs the result.

```bash
cd play/ruffle && cargo build --release    # host build
python3 tools/build_ruffle.py              # build/ruffle/ruffle_libretro.so for the handheld
python3 tools/build_ruffle.py --headless   # build/ruffle/flash-headless, a no-display runner
```

Ruffle comes from `.cache/ruffle-src` with `play/ruffle/patches` applied; `ruffle_render_wgpu` and `wgpu-hal` are vendored. PGO data is in `play/ruffle/pgo` (`--no-pgo` leaves it out).

### Rendering

- Ruffle draws on the player's GLES 3 context (`SET_HW_RENDER`) into its own texture and blits to the player's framebuffer. Without a context it uses its own wgpu device and reads back (`RGDS_FLASH_SOFTWARE=1` forces it).
- Start on the top screen: a context shared with the bottom panel's fails, and reading back costs frames. PanVK is refused by wgpu; Vulkan through it is slower.
- The player draws the pointer (`retro_rgds_pointer`), so a moving finger sends no new picture.
- Unchanged frames are dupes. Frame skip leaves pictures out only while behind (`RGDS_FLASH_FRAMESKIP=0` off).

| Patch or change | Why | Switch off |
| --- | --- | --- |
| `0001` mouse pick once a tick | AVM1 pick ate three quarters of a tick | |
| `0002` AVM1 delete | swap-remove | |
| `0003` text as antialiased bitmaps | unantialiased glyph shapes lose strokes | `RGDS_FLASH_TEXT=shapes` |
| `0004` keep unchanged caches | re-placed frames redrew whole scenes | `RGDS_FLASH_PLACE=always` |
| `0005` dragged object redraws | custom cursors moved at movie rate | |
| `0006` cache complex shapes (100+ edges) | tiled GPU pays per thin triangle | `RGDS_FLASH_AUTOCACHE=0` |
| no anti-aliasing, renderer quality pinned | 4x MSAA doubles GPU time; `quality=best` uses tile-buffer MSAA | `RGDS_FLASH_FXAA=1`, `RGDS_FLASH_MSAA=1`, `RGDS_FLASH_TILE_MSAA=0` |
| no merged instanced draws | Panfrost showed only the first instance | `RGDS_FLASH_MERGE=1` |
| ring of 16 chunk buffers, per-pass filter buffers | Panfrost copies buffers on the CPU and stalls | `RGDS_FLASH_RING=1` |
| half/quarter-size wide blurs, kept texture pool | speed | `RGDS_FLASH_BLUR=full`, `RGDS_FLASH_POOL=frame` |
| fixed-function Multiply, no stencil write-back | speed | `RGDS_FLASH_MULTIPLY=shader`, `RGDS_FLASH_STENCIL=keep` |

Heavy ActionScript 3 games (HappyWheels) are CPU-bound at about 70-75% of full speed; faster clocks gain only about 5%.

### Measuring

`flash-headless` runs a game through the libretro calls with its own GLES context. Copy it and a game to `/tmp` on the handheld; it prints frames, pictures and ms per frame.

| Variable | Effect |
| --- | --- |
| `HEADLESS_TAPS="FRAME:X,Y;..."`, `HEADLESS_DRAGS="FROM-TO:X,Y>X2,Y2"` | touches, as fractions of the picture |
| `HEADLESS_HOLD="FRAME:ID"`, `HEADLESS_PAD`, `HEADLESS_POINTER=player` | buttons and pointer |
| `HEADLESS_WAIT=1` or `lag`, `HEADLESS_READ=1`, `HEADLESS_READ_UNTIL=N` | GPU sync and read-back |
| `HEADLESS_SHOT=FILE.ppm`, `HEADLESS_SHOTS=F1,F2`, `HEADLESS_TRACE` | output |
| `RGDS_FLASH_LOG` | log filter (`info,ruffle_libretro=debug` shows `trace` and timings) |
| `RGDS_FLASH_PIN=low`, `RGDS_FLASH_SHADOW=off`, `RGDS_FLASH_SKIP=render\|present`, `RGDS_FLASH_SKIPDRAW=...`, `RGDS_FLASH_RES`, `RGDS_FLASH_GPU=gl\|vulkan` | isolate costs |

An engine crash leaves `userdata/logs/<engine>-crash.log`, which the next launch keeps.

### Return home parks the game

Ruffle has no save states, so the player keeps the process (`runtime/held_game.py`).

1. The bridge sends `park`: saves are flushed, sound paused, panels released (`SDL_KMSDRM_PARK`, `patches/sdl2/0003`), logging sent to `/dev/null`.
2. The supervisor stops it outside the shared mixer and writes `session/held.json`.
3. The same game continues with `unpark:LOG`. `LOG` is a FIFO in `/run/rgds` (exFAT refuses FIFOs); without one the game resumes unlogged.
4. Another launch, restart, switcher or power off ends it, as does no answer to `park` within 3 s. `RGDS_NO_PARK=1` turns it off.

### Stand-in servers

`play/ruffle/src/standin.rs` answers calls to dead studio servers. A `Gateway` names address, service and handler; records are AMF0 files written atomically. Only Flash Remoting is understood; Sword and Sandals II is the first. Test with `cargo test --lib standin`.

## EasyRPG

EasyRPG Player 0.8.1.1 (GPL-3.0) with liblcf 0.8.1 (MIT, static, ICU on for Japanese, Chinese, Korean and Russian).

Package patch `0001-rgds-libretro-frontend.patch`:

- Advances one frame of game time and writes its sound in `retro_run` when the frontend takes neither callback (otherwise the screen stays black).
- Reads mouse, pointer and keyboard; Start is Cancel and Select is free.
- Writes saves to the player's save directory.

The system directory must be writable (`easyrpg-player/config.ini` and log). The core reads zips itself. MIDI is FmMidi only; Opus, MOD and lzh are off. There are no states (`retro_serialize_size` is 0).

Checked on a Mac with EasyRPG's TestGames; not yet run on a handheld.

## RPG Maker XP, VX and VX Ace prototype

Build the mkxp-z Libretro core from `white-axe/mkxp-z` at `cef67ec40cf3440a9fa6bb17c552f0f8d9a543e8` on Linux with the RG DS OS Buildroot SDK. The build needs WASI SDK 30, Binaryen, Ruby, Universal Ctags, Meson 1.4 or newer, CMake, Ninja, and the upstream Libretro build prerequisites. [mkxp-z build instructions](https://github.com/white-axe/mkxp-z/blob/cef67ec40cf3440a9fa6bb17c552f0f8d9a543e8/libretro/README.md)

```sh
bash tools/build_mkxpz.sh /path/to/mkxp-z /path/to/buildroot/output/host /path/to/wasi-sdk /path/to/wasm-opt
```

With a matching upstream stage-one artifact already extracted inside the mkxp-z source tree, set `MKXPZ_STAGE1` to its path relative to that source tree to reuse it.

On RG DS OS with the updated launcher and runtime, copy the resulting `mkxp-z_libretro.so` to `/data/rgds/engines/mkxp-z/` and put the games in `/data/roms/mkxpz`. Restart the launcher to register the shelf. Use one `.mkxpz` per game, made from a ZIP with `Game.ini` and the game files at its root. Store the files without compression to avoid slow seeks. Install any Run-Time Package the game needs under `/data/rgds/bios/mkxp-z/RTP`, for example `Standard` for XP or `RPGVXAce` for VX Ace. Use the game's own save menu. This build disables checkpoints and rewind.

RG DS Play requests up to OpenGL ES 3.1 for this core and renders directly to the panel texture when possible. KNight-Blade (XP) and Crysalis (VX Ace) passed on-device boot checks with the RG DS OS build at `cef67ec`. Longer runs with the maintainer's ARM64 CI binary at `21950fe` reached KNight-Blade's outdoor scene and confirmed movement on Crysalis's opening map. [Upstream CI build](https://github.com/white-axe/mkxp-z/actions/runs/49155249636)

## PlayStation 2

[Play!](https://github.com/jpd002/Play-/tree/fcca0c4ad8dc6cbc4f182194a067247a9c564f7c) uses its AArch64 JIT, high-level emulation of the BIOS and GLES 3. Buildroot installs `play_libretro.so`. Reconfigure an existing image build to pick up `BR2_PACKAGE_LIBRETRO_PLAY`.

- Keep the player at 1×. The frontend allocates color and depth at the core's advertised maximum. The patch uses 720×512 to cover the widest and tallest native CRT modes, down from 5120×3584. The player shares the panel texture on the starting screen.
- The IOP uses the EE's sparse block lookup. Each populated 64 KiB address range costs 128 KiB of pointers on AArch64. The original table allocated 32 MiB up front.
- Pass discs by path and skip the cartridge CRC. Leave the emulation and rendering threads free to use separate CPUs. Rewind, checkpoints and automatic states are disabled because a single serialized state needs 40 MiB plus temporary buffers. Both memory cards are per player and included in [save backups](SAVES.md).
- The non-threaded libretro graphics handler must return to the frontend even if the guest has issued no graphics commands since the last vblank. A failed boot logs the exception and requests shutdown.

### Repeat the smoke test

On macOS, create a small bootable disc and a standalone executable from the same homebrew loop. Use new output paths.

```sh
python3 os/device-bench/ps2_smoke.py build/ps2-disc
cp build/ps2-disc/TEST_001.00 build/ps2-test.elf
hdiutil makehybrid -iso -o build/ps2-test.iso build/ps2-disc
```

Run each file in `roms/ps2`. The loop issues GS register writes with a blank display. Check that Home still works. For an idle guest, generate a second fixture with `--idle`. For a bounded run, set `RGDS_PLAY_QUIT_AT=360` in the player's environment. Sample `VmHWM` in `/proc/<pid>/status` and `MemAvailable` in `/proc/meminfo` together because GPU allocations also use system RAM.

On a 1 GB RG DS Plus, RG DS Play ran the ISO for 360 frames with a sampled high-water mark of 176,728 KiB (173 MiB). This used the Mali-G52, a temporary offscreen SDL build, one virtual 1024×768 display and dummy audio. The final boot-error patch also passed shorter ISO and ELF runs and rejected a disc with a missing boot file. These runs cover startup, frame delivery and exit. Measure actual games on both physical panels before drawing conclusions about speed or peak memory.

### Vice City on the RG DS Plus

The US v4.00 disc (SLUS-20552) stalled during audio initialization. The game's IOP sound driver samples the SPU2 core 1 dry mix and compares it to the DMA cursor. Play! left the mix buffer empty and reported prefetched blocks early. The SPU2 patch implements noise voices, writes the stereo mix to the core 1 ring buffers and paces block transfers against playback. This is an approximation. Check other games for streaming audio regressions.

On a 1 GB Plus, an instrumented build reached Vice Beach, displayed the HUD and responded to run and attack inputs. Both physical panels used KMSDRM. SDL dummy audio kept emulation running with no speaker output. The gameplay process peaked around 360 MiB RSS. GPU allocations and temporary files also use RAM.

The following runs replayed a temporary checkpoint with identical input. Each interval spans guest vertical blanks 60 through 360, with a real-time target of about five seconds. The count of intervals with GS draws can include partial frames.

| Play! build | Emulated EE clock | Elapsed | Guest refreshes/s | Intervals with draws |
| --- | --- | ---: | ---: | ---: |
| SPU2 fix | 25% | 36.915 s | 8.13 | 224 |
| SPU2 and graphics cache fixes | 25% | 36.390 s | 8.24 | 224 |
| SPU2 and graphics cache fixes | 100% | 57.588 s | 5.21 | 153 |

The two quarter-clock runs had identical screenshots at six sample points and the same 16,094 draw calls. Treat the small timing difference as a single observation. The quarter clock changes simulation timing and stays out of the shipped configuration. At normal clock speed the game issued draws in about 2.7 intervals per wall-clock second. No run reached real time.

In a separate 22-second gameplay sample at quarter clock the emulation thread accounted for 4,911 of 6,658 CPU samples. About 54% of all samples were in anonymous executable memory, with 3,239 samples mapped to generated PS2 code. The EE and vector units dominated this work. The rendering thread also spent time uploading textures and scanning palette caches. The graphics patch reuses list nodes and page counts and skips inactive palette entries.

A further test added signed immediate comparisons (SLTI) to the EE idle-loop detector alongside SLTIU. A memory polling loop accounted for 4.8% of the control sample. With the new detection it dropped out of the top twelve blocks. At normal EE clock the same 300 refreshes took 55.836 s in the control and 53.551 s with the patch. Both runs drew in 153 intervals (2.74 and 2.86 per second respectively). The final position and HUD matched visually, though screenshots differed at the pixel level. The initial test used a temporary core. The later ARM64 image includes this change.

A half-clock run took 56.321 s for 300 refreshes and drew in 255 intervals. The clock reached 21:14 instead of 21:17 and the player ended up in a different position. Counting draws alone overstates the speed of gameplay.

#### ARM64 code generation and memory

A separate comparison used the same checkpoint and controls at normal EE speed with the sampler disabled. The three builds each issued 21,146 draw calls over 153 active intervals. The screen captures matched byte for byte at guest refreshes 120, 240 and 360.

| Cumulative change | Elapsed for 300 refreshes | Active intervals/s | Peak process RSS |
| --- | ---: | ---: | ---: |
| Signed wait detection | 52.333 s | 2.92 | 351.3 MiB |
| Pack small JIT blocks into 4 KiB pages | 43.701 s | 3.50 | 276.8 MiB |
| Use caller-saved registers for ARM64 leaf blocks | 42.730 s | 3.58 | 268.0 MiB |

These are single runs on the Plus with a diagnostic build that can load the benchmark checkpoint. The release build omits that diagnostic path. The combined change saved about 83 MiB of peak process memory. The smaller difference between the two optimized runs needs repeat measurements. Neither optimization changes the emulated clocks. The upstream ARM64 CodeGenTestSuite passed in the build VM.

With profiling enabled the first 300-refresh segment took 43.075 s and 42.940 s on separate runs. Extending the second run through refresh 960 gave 509 active intervals in 135.304 s for 900 refreshes (about 11% of real time). The character ended up facing a wall. This route does not represent driving or the whole game. In the final 600 refreshes the emulation thread accounted for roughly 66% of CPU samples. About 40% of samples mapped to generated blocks, with no single block over 1.4%. Texture uploads, palette lookup and GS memory writes were also prominent.

To check slot reuse, cloning and instruction cache updates on Linux ARM64, point `src` to the patched Play! source and run the following from the repository root. The harness executes short native functions on three threads and needs assertions enabled.

```sh
g++ -std=c++17 -O2 -pthread -D__clear_cache=__builtin___clear_cache \
  -I"$src/deps/Framework/include" -I"$src/deps/CodeGen/include" \
  os/device-bench/ps2_jit_test.cpp "$src/deps/CodeGen/src/MemoryFunction.cpp" \
  -o /tmp/ps2-jit-test && /tmp/ps2-jit-test
```

#### Repeated street run

The follow-up extended the route through refresh 600 using [these inputs](../os/device-bench/ps2_vice_city.input). The three variants ran in forward and reverse order. Each replay drew in 284 intervals with 47,671 calls over the timed 540 refreshes. The screenshots matched at all five sample points. The NTSC target is approximately nine seconds.

| Change from the ARM64 leaf build | Forward | Reverse |
| --- | ---: | ---: |
| Control | 76.832 s | 76.604 s |
| Avoid repeatedly locking weak JIT symbol references | 75.554 s | 75.687 s |
| Also index palettes and check texture ranges in slot order | 73.801 s | 74.206 s |

The last two patches are in the package source. This test used temporary builds. The installed slot A contained the first eight patches at the time of testing. Use [ps2_compare.py](../os/device-bench/ps2_compare.py) on diagnostic captures with front.log (state status, vb timestamps and gs counters), ram.log (second, available KiB, peak RSS KiB), and frames.txt (SHA-256 of shots/120.bmp through shots/600.bmp in steps of 120). Reject a comparison if any sampled screen or per-interval draw count differs.

#### Play! constant branches and direct memory trial

The [compiler fix](../os/buildroot/package/libretro-play/0011-codegen-unsigned-branch.patch)
handles the unsigned greater-than-or-equal jump generated by
`BeginIf(CONDITION_BL)` when both operands are constants. In release
mode the unhandled condition previously folded to a no-op. The
[regression test](../os/device-bench/ps2_play_branch.cpp) executes the
generated code for seven addresses. Five failed before the patch,
including 0x1000f000. All seven passed afterwards, along with the
upstream CodeGen suite on Linux ARM64.

To reproduce with a patched Play! source directory and a release build,
run on ARM64 Linux with matching library and compiler ABIs.

```sh
shared="$build/Source/ui_libretro/ui_shared"
g++ -O2 -DNDEBUG -std=c++17 -I"$src/deps/CodeGen/include" \
  -I"$src/deps/Framework/include" os/device-bench/ps2_play_branch.cpp \
  "$shared/Source/CodeGen/libCodeGen.a" "$shared/FrameworkHttp/Framework/libFramework.a" \
  -lpthread -ldl -o branch-check && ./branch-check
```

The [direct RAM experiment](../os/device-bench/ps2_play_direct.patch)
requires the compiler fix. It accesses the contiguous EE backing buffer
for low byte, half-word and word operations, retaining the page lookup
for other addresses. Without the fix the EE kept executing the interrupt
handler and the game drew no frames. With the fix all five captures
and per-interval draw counts matched the control on the muted Plus.
Both runs issued 47,671 draws across 284 active intervals.

| Play! build | Seconds for 540 refreshes | NTSC speed | Peak RSS |
| --- | ---: | ---: | ---: |
| Control through patch 0010 | 77.630 | 11.6% | 271.3 MiB |
| Compiler fix plus direct RAM | 78.787 | 11.4% | 277.3 MiB |

Keep the direct RAM experiment outside the OS package. The release core
was built through patch 0011 without the checkpoint instrumentation.
The pair did not measure the compiler fix in isolation.

### Alternative PS2 cores tested on the Plus

The Linux ARM64 tests used isolated saves, the same US Vice City disc and [OpenPS2BIOS 0.8](https://github.com/TamaribaEmu/OpenPS2BIOS/releases/tag/v0.8). This replacement still needs a firmware file. Play! was the only tested core to run without one.

| Core | Result on this OS |
| --- | --- |
| [ARMSX2](https://github.com/ARMSX2/ARMSX2) Linux ARM64 nightly 30f990c113 | All four recompilers enabled. Reached controllable street gameplay and ran past the car to the storefront. The EE interpreter gave only 0.91 reported FPS during boot. |
| [ParaLLEl PS2](https://github.com/libretro/parallel-ps2) Libretro Linux ARM64 nightly | With the SDL and Mesa settings below, reached controllable gameplay and exited normally after 7,500 callbacks. Used the unwrapped core with `pcsx2_renderer=OpenGL`, `pcsx2_upscale_multiplier=1` and `pcsx2_bios=OpenPS2BIOS-0.8.bin`. GLES 3.1 initialized at 640×512. Peak RSS was 465,044 KiB and minimum sampled MemAvailable was 310,724 KiB. |
| [PCEE2](https://docs.libretro.com/library/pcee2/) Libretro Linux ARM64 nightly | The OpenGL run selected OpenPS2BIOS and initialized GLES 3.1. A 1× setting still reserved a 2732×2048 frontend framebuffer. The driver reported allocation failures and the process crashed. A temporary adapter reduced this to 720×576. The run reached frame zero, fell to 59,096 KiB available and aborted without displaying gameplay. |

The [Play! tracker](https://github.com/jpd002/Play-Compatibility) had 1,305 playable, 991 in-game, 295 intro, 51 loadable and 2 nothing reports in a snapshot of open GitHub issues by state label. These are reports across platforms. Region variants can be separate issues. The [ARMSX2 database](https://github.com/ARMSX2/ARMSX2-compat/blob/main/compatibility.json) had 29 entries, all on Snapdragon 888, with no Vice City entry. Comparing these percentages would be misleading. [OpenPS2BIOS results](https://tamaribaemu.github.io/OpenPS2BIOS/) are also specific to the emulator, firmware version and game edition.

These results apply to the tested binaries and disc. They do not identify the cause of the crashes or predict results with retail firmware. None of these alternatives are bundled. [NetherSX2](https://github.com/Trixarian/NetherSX2-patch) targets Android, and [DobieStation](https://github.com/PSI-Rockin/DobieStation) has no verified ARM64 Linux libretro build in this comparison.

[Iris](https://github.com/allkern/iris) documents a BIOS dump option and warns of low frame rates while it works on an EE recompiler. The [AetherSX2 Linux setup](https://www.tomshardware.com/how-to/emulate-playstation-2-raspberry-pi) also uses an external BIOS. Neither was benchmarked on this handheld.

#### Reproducing the ARMSX2 test

Use a private test directory on the Plus with the Linux ARM64 nightly `armsx2_libretro.so`, its runtime dependencies, `system/pcsx2/resources`, `system/pcsx2/bios/OpenPS2BIOS-0.8.bin` and the nightly's generated `system/pcsx2/inis/armsx2-libretro.ini`. Build the [adapter](../os/device-bench/ps2_armgles.c) against that core and place `armgles.so` beside it. Copy [ps2_armsx2.sh](../os/device-bench/ps2_armsx2.sh) and `session_hold.sh` together.

```sh
# Host, from the repository root. CORE_DIR contains the actual Linux shared library.
zig cc -target aarch64-linux-gnu.2.17 -shared -fPIC -Iplay/src/core/libretro \
  os/device-bench/ps2_armgles.c os/device-bench/ps2_pace.c -Wl,--no-as-needed -L"$CORE_DIR" -l:armsx2_libretro.so -ldl -o armgles.so
# Plus, from the directory containing both scripts
RGDS_VICE_ROUTE=1 sh ps2_armsx2.sh "$TEST_DIRECTORY" "$PS2_ISO"
```

The adapter requests GLES 3.1 and caps the frontend target at 720×576 for native resolution. Set `SDL_NO_SIGNAL_HANDLERS=1` before SDL starts so the recompiler can handle memory faults. On this Mesa driver, hiding `GL_EXT_buffer_storage` for this process selects direct texture uploads. Verify the PBO message in the log. The trial used a muted dummy audio device, isolated cards, disabled readbacks and minimal blending. Check visual correctness separately. The guard requests shutdown below 170,000 KiB available or after 4,700 polling intervals of at least 100 ms each.

The 7,500-callback test used Cross for eight callbacks every 100 through 6,700, then Up + Cross from 6,850 to 7,100. The internal FPS overlay showed 5.78 beside the car, 7.57 running, then 11.72 and 9.95 facing the shop. These are samples. The last two 30-second PerfLog windows measured 14.6 and 14.8 emulated refreshes/s including the transition to gameplay. The game normally needs 59.94 NTSC refreshes/s for full speed. The session average includes loading. Peak RSS was 419,916 KiB and the lowest sampled MemAvailable was 336,536 KiB. The process exited with signal 11 during teardown after logging the save. The launcher returned. Keep this core experimental.

The original ARMSX2 adapter released the shared graphics context before the VM had stopped. The revised adapter defers that callback until the core unloads, while the frontend still holds the context current. In a 450-callback test this changed exit status 139 to 0. This ordering is specific to the bench frontend, which keeps a single GL context for the session.

For a rough cross-check of speed, use the on-screen game clock and elapsed time between captures. ARMSX2 advanced from 21:20 to 21:37 in 67 seconds. ParaLLEl advanced from 21:22 to 21:41 in 105 seconds. The samples cover a similar route but end with different camera angles. Neither frontend callback counts nor the time spent loading measure rendered gameplay FPS.

#### Texture preloading and GPU timing

The revised ARMSX2 adapter completed the full 7,500-callback run with exit status 0 and the launcher returned. With direct uploads still enabled, the default bench setting now uses full texture preloading (`RGDS_ARM_PRELOAD=2`). Set it to 0 to repeat the earlier low-memory configuration.

| Texture preload | Running past the car, sampled FPS | Game clock change over the street segment | Peak RSS | Minimum available |
| --- | ---: | --- | ---: | ---: |
| Off | 7.57 | 17 game minutes in 67 s | 410 MiB | 329 MiB |
| Full | 9.92 | 17 game minutes in 60 s | 384 MiB | 380 MiB |

The camera ended facing down the street with preloading and toward the shop in the earlier trial. The running sample improved more than the whole segment. These are separate boots with different cache histories. Full preloading is a candidate for this disc only. The final two 30-second windows measured 19.4 and 18.2 refreshes/s.

Run [ps2_panfrost.sh](../os/device-bench/ps2_panfrost.sh) on the Plus while the game is open. It temporarily enables the driver's profiling switch and reads a single resident Panfrost client. Use [ps2_panfrost.py](../os/device-bench/ps2_panfrost.py) on its log with `--start` and `--end` in device uptime seconds. Over the final 58.41 seconds of the full-preload trial the fragment engine accumulated 15.14 seconds (25.9%) and the vertex/tiler engine 1.16 seconds (2.0%). The counters can overlap. Neither measures CPU time in the graphics driver. The GS thread was busier than either engine, so measure submission and synchronization overhead before reducing resolution.

#### Short Vice City replays

Compile [ps2_armstate.c](../os/device-bench/ps2_armstate.c) alongside `ps2_armgles.c` and `ps2_pace.c` in the command above and name the resulting shared library `armstate.so`. Put it in the same private test directory as the core. Place [ps2_armroute.input](../os/device-bench/ps2_armroute.input) beside the two shell scripts. Only restore a trusted state made with the same build, firmware and disc. The checkpoint uses the length-prefixed compressed archive from this specific core. Saving refuses to overwrite an existing path.

```sh
# Plus. Choose an unused absolute path on the SD card.
RGDS_ARM_SAVE="$TEST_DIRECTORY/street.state" sh ps2_armsx2.sh "$TEST_DIRECTORY" "$PS2_ISO"
RGDS_ARM_LOAD="$TEST_DIRECTORY/street.state" sh ps2_armsx2.sh "$TEST_DIRECTORY" "$PS2_ISO"
# Host. Each directory should contain the front.log from one replay.
python3 os/device-bench/ps2_armroute.py "$REPLAY_DIRECTORY"
```

The capture saves at callback 6,650. Confirm the game has reached the alley before reusing a new capture. Replays load at 360, allow 60 callbacks to settle, then measure through 1,080. Input runs forward, pauses by the shop and turns back toward the road. Audio stays muted. The adapter counts stereo frames accepted from the SPU2 output at 48 kHz, including silence. Use this as a cross-check on the HUD clock. The script reports real-time progress and cannot measure distinct game pictures. Slow cores can time out waiting for a new frame, so identical input callback numbers can produce different final camera positions.

On the Plus the full-preload control produced 10.86 s of audio in 33.74 s (32.2%). The first part ran at 38.3% and the busier street at 28.4%. Disabling preloading fell to 28.7% overall. Nearest filtering with mipmapping off measured 32.4%, requesting no interlacing and turning off deinterlacing measured 32.0%, and hiding the FPS overlay measured 32.2%. Keep the default filtering and deinterlacing. A separate 75% EE cycle-rate trial reached the same HUD time as the controls with no wall-time gain.

#### Persistent buffer trial

The direct-upload run sampled with `rgds_prof.so` from seconds 14–40 put 19.2% of graphics-thread samples in libc's memcpy implementation called mainly from Mesa, and 18.7% in ioctl. These are samples, not measured wall-time shares. Disabling EXT_buffer_storage also affects vertex, index and uniform streams. To test persistent storage on the Plus with the same memory guard, set `RGDS_ARM_STORAGE=persistent` for the benchmark script. The default is `direct`.

| Street replay | Direct uploads | Persistent buffers |
| --- | ---: | ---: |
| Two whole-route trials | 32.2%, 31.5% | 39.9%, 39.9% |
| Alley | 38.3%, 37.5% | 44.1%, 44.3% |
| Return to the road | 28.4%, 27.6% | 36.9%, 36.8% |

A separate cold game launch with persistent buffers reached the alley, ran to the shop and exited cleanly. Between captures 6,300 and 7,500 the HUD advanced from 21:25 to 21:45 in 51 seconds. Sampled internal rates were 11.50 FPS standing, 13.50 running past the car and 11.30 at the shop. The final 30-second refresh rate was 24.3 Hz. The lowest sampled available memory was 174,428 KiB, only 4,428 KiB above the cutoff. Keep this mode opt-in. Peak process RSS excludes some driver memory.

#### Smaller persistent texture buffer

The [source patch](../os/device-bench/ps2_arm_pbo.patch) for ARMSX2 30f990c113 reduces the texture upload buffer from 128 MiB to 16 MiB and retains the other persistent streams. Source patch application was checked. The handheld trials used a separate copy of the same nightly with only the allocation size changed. [ps2_arm_pbo.py](../os/device-bench/ps2_arm_pbo.py) reproduces that copy, checks both SHA-256 digests and rejects any other build or an existing output path. The stock core stays in its original directory. These files are for private tests on the Plus.

```sh
# Host. Copy the result to pbo16/armsx2_libretro.so inside the device test directory.
mkdir -p "$CORE_DIR/pbo16"
python3 os/device-bench/ps2_arm_pbo.py "$CORE_DIR/armsx2_libretro.so" "$CORE_DIR/pbo16/armsx2_libretro.so"
# Plus. Test a normal launch, then reuse only the cache from that run.
RGDS_ARM_STORAGE=pbo16 RGDS_VICE_ROUTE=1 sh ps2_armsx2.sh "$TEST_DIRECTORY" "$PS2_ISO"
RGDS_ARM_STORAGE=pbo16 RGDS_VICE_ROUTE=1 RGDS_ARM_CACHE="$FIRST_TRIAL/cache" \
  sh ps2_armsx2.sh "$TEST_DIRECTORY" "$PS2_ISO"
```

Driver-resident memory at the end of two replays went from 266 MiB to 153 MiB. The smaller-buffer trials completed at 39.8% and 39.4% speed, including 36.9% and 36.6% on the return to the street. The CPU was sampled at 1.608 GHz in both, compared with 1.8 GHz for most of the earlier persistent-buffer samples. A temporary request for the 1.992 GHz ceiling left all 18 samples at 1.608 GHz. The original ceiling was restored. Reducing EE timing to 75% yielded 39.1% and turning off guarded floating-point addition yielded 40.4%. Keep standard timing and precision.

The fresh-cache ISO boot reached gameplay and exited normally. The HUD advanced from 21:24 to 21:43 in 49 seconds. The overlay read 12.98 FPS running past the car and 11.61 FPS at the storefront. Available memory reached a low of 176,224 KiB during this launch. Inspect settings.log for the mapped core and cache path. Each invocation uses separate memory cards and saves.

Reusing only the first run's 7.4 MiB cache, the second ISO launch recorded 15 VU chunk hits and zero compiles, compared with 43 compiles on the fresh run. Peak process RSS fell from 474 MiB to 377 MiB. Minimum available memory rose from 172 MiB to 266 MiB. The running sample was 13.47 FPS, and the HUD advanced from 21:27 to 21:47 in 46 seconds. The camera finished facing the storefront, a lighter scene than the first launch. Both exited normally. Reuse the same private cache when testing the same core and disc. A cold start still needs the memory guard.

#### Vice City framebuffer copy test

For the US v4.00 disc on the Plus, the fastest tested configuration with standard graphics settings uses the smaller persistent buffer and framebuffer copies. Run from the device bench directory. Use an existing private cache directory inside the test directory, or omit `RGDS_ARM_CACHE` for a fresh one.

```sh
RGDS_ARM_STORAGE=pbo16 RGDS_ARM_COPY=framebuffer RGDS_ARM_VIDEO=basic \
  RGDS_ARM_CACHE="$FIRST_TRIAL/cache" RGDS_VICE_ROUTE=1 \
  sh ps2_armsx2.sh "$TEST_DIRECTORY" "$PS2_ISO"
```

This hides `GL_EXT_copy_image` for the test process. Verify `Using: Framebuffer Copy` in front.log. On the Plus with Mesa 25.0.7, the usual texture copy caused many CPU copies. In two profiled checkpoint replays from seconds 14–32, the GS thread had 685 of 1,845 samples returning to libgallium offset 0x7cf13c in the control and zero of 1,256 using the framebuffer path. The Panfrost fragment counter went from about 33% to 53% in separate timed route samples. This targets the particular driver and core tested. Play! uses its own renderer.

| 16 MiB upload buffer, same checkpoint | Speed relative to real time |
| --- | ---: |
| Default image copy, reduced graphics settings | 39.0% |
| Framebuffer copy, same settings | 43.7%, 43.3% |
| Framebuffer copy, accurate hardware downloads | 43.8% |
| Framebuffer copy, accurate downloads, Basic blending, Unscaled dithering and Automatic trilinear filtering | 43.7% |

Use `RGDS_ARM_COPY=auto` for the original image-copy behavior. The video settings `lean`, `accurate` and `basic` correspond to the last three rows. Only the last one restores standard blending, dithering and filtering. Preserve the original settings on untested games.

The full ISO launch at Basic settings exited normally. The HUD clock moved from 21:20 to 21:45 in 54 seconds. The overlay showed 15.46 FPS beside the car, 13.33 running past it and 11.77 facing the open street. Minimum available memory was 228,928 KiB. The EE thread reported 99% utilization in both final 30-second windows.

The CPU clock varies across launches. At 1.416 GHz, the checkpoint reached 37.3% of real time. A temporary request for the existing Balanced game ceiling **after** the launcher released the panels reached 1.992 GHz for all 16 readings in one short test. This reached 45.1%, with 15.19 FPS in the alley and 12.67 FPS running on the open street. The original ceiling was restored and no thermal trips were changed. Sustained speed at this clock has not been established. Testing the optional NEON reverb at 1.416 GHz gave 37.4% twice against a 37.2% control.

In separate tests of the in-game Display menu, the Trails effect measured 45.6% enabled and 44.8% disabled. The last clock sample was lower in the second trial. Keep the original effect. To analyze the menu trials use `ps2_armroute.py --display-menu` only on extended runs that resume at callback 900 and shift all four movement events by 540 callbacks. Verify the toggle in the callback 840 capture. The analyzer excludes pause time and measures 960 through 1,620.

#### Vice City CPU timing trials

Use `RGDS_ARM_EE_RATE=60` with the PBO16, framebuffer copy and basic video options to repeat the guest CPU underclock. The benchmark accepts 50, 60, 75 or 100 percent and defaults to 100. This changes emulated EE timing only. The handheld manages its own clock. When `counters.log` is present, `ps2_armroute.py` reports clock samples and peak sampled temperature inside the measured route.

The four runs below sampled 1.992 GHz throughout callbacks 420–1080. The two street FPS columns are the core's [P] overlay near callbacks 900 and 1080. Each pair of captures showed Tommy running alongside the shops at 21:39 and recovering in the road at 21:42. Positions and pedestrians varied slightly.

| EE setting | Wall time for ~11 emulated seconds | Real time | Sidewalk FPS | Road FPS |
| --- | ---: | ---: | ---: | ---: |
| 100% | 24.46 s | 45.0% | 11.83 | 13.44 |
| 100% with mild cycle skipping | 24.69 s | 44.6% | 13.37 | 13.12 |
| 60% | 22.90 s | 48.1% | 11.94 | 11.89 |
| 50% | 20.55 s | 53.6% | 11.58 | 11.21 |

A repeat at 60% reached 47.8% with ten samples at 1.992 GHz and two at 1.8 GHz. A second control reached 43.5% at 1.416–1.8 GHz. At 60% the core reported 99% EE, 61% GS and 12% GPU load in the first trial. The 50% run retained at least 240,672 KiB available in the one-second samples. Lowering the EE rate moved the simulation along faster but reduced rendered frames per game second. Keep it opt-in. No underclock was tested through a full ISO boot in this series.

With VU1 threading disabled at 1.8 GHz, the replay reached 35.8% and ended at 21:42 with Tommy nearer the curb. Disabling Instant VU1 as well yielded only 9.02 seconds of audio over the same callback range, 24.7% speed and a 21:40 finish at 6.55 FPS. Exclude that shorter route from direct comparisons. The analyzer warns when audio differs by more than 0.1 seconds from the expected NTSC duration for a window. Keep VU1 threading on Auto.

#### Vice City frame target

The US v4.00 main loop at 0x277B88 waits until a vblank counter reaches 2,
which caps the game at 30 fps. CTimer::Update at 0x2A3870 measures elapsed
time and scales the simulation by it, limited to 60 ms per step. Raising the
count draws fewer pictures per game second at the same game speed. This
differs from the EE underclock, which leaves the 30 fps target in place.

`RGDS_VICE_PACE=3` targets 20 fps and `4` targets 15 fps. `2` keeps 30 fps and
only makes the wait skippable. [ps2_vice_pace.sh](../os/device-bench/ps2_vice_pace.sh)
writes the patch for that disc and the runner enables cheats for the trial. No
core change is needed. At 15 fps the patch also raises the step limit to 70 ms.

Measured on the Plus on 2026-12-21, standing still in the alley checkpoint,
callbacks 420 to 1080, `io4all` build, `RGDS_PLAY_FRAME_LIMIT=0`, muted:

| Target | Frames queued to GS | Game speed | Pictures per real second |
| --- | ---: | ---: | ---: |
| 30 fps | 1 | 44.0% | about 13 |
| 30 fps | 3 | 44.8% | about 13 |
| 20 fps | 3 | 56.9% | about 11 |
| 15 fps | 1 | 54.7% | about 8 |
| 15 fps | 2 | 62.1% | about 9 |
| 15 fps | 3 | 66.7%, 67.0% | about 10 |

Those runs used the default image copy. Adding `RGDS_ARM_COPY=framebuffer`
halved the GS thread's CPU time and gave the best results so far:

| Setup with framebuffer copy | Standing | Running route |
| --- | ---: | ---: |
| 30 fps, queue 1 | 53.0% | 48.2% |
| 20 fps, queue 3 | 72.6% | not run |
| 15 fps, queue 3 | 86.2% | not run |
| 15 fps, queue 3, `RGDS_ARM_FAST_ADD=1` | 87.2%, 78.1% | 77.0% |

The 78.1% repeat came late in a long series and used 13.2 s of EE time against
11.1 s, so heat or clock changes are the likely cause. The clock was not logged
in that run. The two running routes ended in the same street with different
camera directions. A 60% EE rate dropped the standing result to 65.3%. Raising
the clock ceiling from 1.608 to 1.992 GHz gave 86.7% and did not reduce EE time.

The occasional startup crash ("save not written: write failed: Bad address",
then a segmentation fault) was a race in the player, not in the core.
`SaveWriter` started its thread before its later members were initialised, so
the thread could act on leftover memory. The thread is now the last member. On
the Plus the installed player crashed in 10 of 400 starts and the fixed one in
0 of 400. `play-tests` covers it. Use `RGDS_ARM_PLAYER` to bench a test build
of the player.

`RGDS_VICE_DRAW` (100, 80, 60, 50 or 40) sets the game's detail distance as a
percentage of 70 / FOV by replacing the scale at 0x248800. It needs
`RGDS_VICE_PACE`. On the running route at 20 fps, queue 3:

| Detail distance | Speed |
| --- | ---: |
| Game's own | 60.3% |
| 80 | 64.3%, 65.1%, 64.7% |
| 50 | 64.4% |

These runs do not prove a gain: views drift apart on the running route, so the
scenes differ. Compare settings standing still.

Standing still at 20 fps, alternated, on a Plus already warm from earlier runs:

| Setup | Speed |
| --- | ---: |
| source-lag, detail 80 | 66.3%, 66.3% |
| same, no stream lag rule (`RGDS_LAG_MASK=3`) | 65.8%, 66.0% |
| same, plus `RGDS_IOP_WATCH_US=30` | 65.8%, 65.6% |
| same, plus `RGDS_IOP_SLICE=16384` | 66.0%, 66.4% |
| no stream lag rule, game's own detail | 64.2%, 64.1% |
| io4all, detail 80 | 66.2%, 65.6%, 59.4% |
| io4all, game's own detail | 61.5% |

The lag rule and IOP settings give nothing. Shorter detail distance gives about
2 points on source-lag.

Those runs had a wrong CPU ceiling. Closing the launcher, which every held-panel
bench does, restored a `scaling_max_freq` it had first read while the kernel was
throttling: 1.416 GHz, later 1.104 GHz, instead of Balanced's 1.608 GHz. Games
started from the menu keep the launcher running and are not affected. The journal
now keeps the clock's top step (`Hardware::original`, `supervisor_hw.hpp`), and
`ps2_armsx2.sh` sets 1.608 GHz after taking the panels. With io4all at the right
ceiling, standing still, in run order from cool to warm:

| Frame target | Detail | Speed | Pictures/s | Heat limit |
| --- | --- | ---: | ---: | --- |
| 20 fps | 80 | 76.5% | 15.3 | never |
| 30 fps | 80 | 58.5% | 17.5 | 2 of 54 s |
| 15 fps | 80 | 89.7% | 13.5 | never |
| 20 fps | game's own | 73.3% | 14.7 | 13 of 47 s |
| 20 fps (`source-lag`, mask 3) | 80 | 72.7% | 14.5 | 9 of 46 s |
| 20 fps, repeat | 80 | 70.4% | 14.1 | 14 of 48 s |

Pictures/s is speed times the target. Single runs. The repeat shows the cost of
heat after about five minutes: Balanced throttles from 70 C.

Performance mode's clocks and trips (`RGDS_ARM_PERFORMANCE=1`, 1.992 GHz, 80 C),
same setup, detail 80:

| Frame target | Performance | Balanced |
| --- | --- | --- |
| 30 fps | 59.9%, 59.8% | 58.5% |
| 20 fps | 78.3%, 78.5% (warm, 76 C) | 76.5% cool, 72.4% and 70.4% warm |
| 15 fps | 89.6% | 89.7% |

It gains about 2 points cool and 6 to 8 warm, where Balanced throttles. The
clock labels mislead: `os/device-bench/cpu_real_clock.c` timed dependent adds at
about 1.29, 1.64, 1.88, 2.01 and 2.02 GHz for the 1.104, 1.416, 1.608, 1.8 and
1.992 GHz settings. Performance is about 7% faster than Balanced, not 24%.
Memory hardly changes: about 185 ns latency and 2.7 GB/s at both.

`RGDS_ARM_DEFER_SIF=1` was slower in both tries (60.5% and 61.7%, against 65.1%
and 64.7%). Leave it off.

A source-profile run of that route put 12.0% of EE thread samples in LagSpin,
5.4% in shared event tests and 3.1% in AcquireHold. Symbols came from a rebuild
whose text section starts 384 bytes earlier, corrected for in the lookup.

The patch trades pictures for game speed. Picture rates are the target times
the speed, not a panel count. `RGDS_ARM_VSYNC_QUEUE` sets the queue. A longer
queue should add input delay, which is unmeasured. The closing pictures at 30
and 15 fps matched, including the game clock. Skipping repeated swaps, a frame
limit of 0 and `RGDS_PLAY_PACED=0` changed the speed by under one point at a
queue of 1. One threaded run crashed at startup and passed on retry. Driving
and missions are untested.

The earlier profile build ran in the ARM64 build VM
(Apple M1, llvmpipe) from a street checkpoint, with Tommy standing still so all
runs drew the same view. Samples in known wait functions are excluded.

| Target | EE work per game second | VU1 | GS |
| --- | ---: | ---: | ---: |
| 30 fps | 130 ms | 44 ms | 136 ms |
| 20 fps | 107 ms | 33 ms | 123 ms |
| 15 fps | 64 ms | 27 ms | 86 ms |

These are single runs. The closing 30 fps control timed out while the Mac was
short of memory. Raw thread CPU time, waits included, fell only 15% and 25%
in an earlier set. Use the table for direction, not as a speed prediction.

Compare with `RGDS_ARM_INPUT=ps2_vice_still.input`. On the running route the
15 fps trial steered into a garage door, a cheaper view, and appeared to save
48%. Physics, missions and driving at 15 and 20 fps are untested.

#### ARMSX2 in the menu

`rgds-run` uses ARMSX2 for `.iso`, `.cso`, `.chd` and `.elf` PS2 games when
`/data/rgds/engines/armsx2` or `/usr/share/rgds/engines/armsx2` is complete
([ps2_engine.hpp](../src/runtime/ps2_engine.hpp)). Without the folder, and for
other formats, PS2 games use Play!.

The image carries the engine: `tools/own_os_build.py` takes it from
`build/engines/armsx2` and stops without it (`--no-ps2` leaves it out).
[stage_engine.py](../tools/armsx2/stage_engine.py) fills that folder from an
engine folder copied off a handheld, ARMSX2's source without our patches and the
tuned build's recording. It adds the licences and the source archive the
release publishes, and leaves out the Namco arcade card. In the image the engine
is read-only, so changes a game makes to the console's own settings (its clock
and language) are not kept. Memory cards are.

```sh
python3 tools/armsx2/stage_engine.py build/ps2/plus-engine/x \
  --upstream build/ps2/trees/up --profile build/ps2/tuned/ps2.profdata
```

Assemble the folder on the Plus from the benchmark directory, then lay the new
`rgds-run` and `rgds-play` over the installed ones until the next restart:

```sh
sh ps2_engine.sh "$TEST_DIRECTORY" core.so
sh ps2_trial.sh on /data/rgds/dev/ps2-trial
```

It uses the tuned core below (io4all when that is missing), framebuffer copies, a queue of three frames, guarded FPU
adds and no readbacks for every game. The cheats folder holds one patch file,
named after the US v4.00 Vice City disc: the automatic frame target below and
at most detail distance 40, which Graphics > Detail distance changes.
Memory cards are the player's own, in `emulators/rgds-play/armsx2/memcards`, and
are in the save history. They are separate from Play!'s, so saves do not carry
over. There are no save states or rewind.

`RGDS_PLAY_FRAME_LIMIT=2` lets light frames make up for heavy ones, up to six
behind. Vice City draws every third frame. The normal limiter held the two light
frames to a full refresh each. Launched from the menu on the Plus, the same drive
went from 38-43 to 44-53 fields a second, out of 60. Standing still gave 42, and
a longer drive that ended in a car fire fell to 27.

#### Tuned core with a picture queue

The `pgo` variant of [ps2_arm_build.sh](../os/device-bench/ps2_arm_build.sh) is
built for the Cortex-A55 from a recording of real play, with link-time
optimisation. It needs `ps2.profdata` in the build folder. Three changes were
measured in Vice City on the Plus at the 20 fps target and detail distance 80,
one run each unless noted. Percentages are game speed.

| Core and setting | Standing | Alley to street drive |
| --- | ---: | ---: |
| io4all | about 75% | 55-60% (several) |
| Tuned, `RGDS_PS2_HANDOFF=1` (old hand-over) | | 61.4% |
| Tuned, `RGDS_PS2_HANDOFF=2` | | 75.6% |
| Tuned, `RGDS_PS2_HANDOFF=3` (default) | 84.0% | 78.3% |
| and Performance clocks | | 79.9% |
| RAM reads added, always holding (`RGDS_PS2_RAM_SLACK=-1`) | 87.1% | |
| RAM reads added, defaults | 85.9% | 70.6% |
| and `RGDS_PS2_TIGHT=98304` | | 71.3% |
| and `RGDS_PS2_TIGHT=196608` | 91.4% | |
| and `RGDS_PS2_TIGHT=1228800` | 83.0% | |
| `RGDS_PS2_TIGHT=196608`, limit 2, old player | 90.1-92.4% | 74.3% |
| the same with the new player | 98.3% | 87.3-91.6% (2 runs) |
| New player, limit 2, default bound | | 87.0% |

- [ps2_arm_handoff.patch](../os/device-bench/ps2_arm_handoff.patch): the GS
  thread waited until the player had taken each vsync, and the player spent 11.5
  of 19.5 seconds inside swaps. It may now be two vsyncs ahead. The input delay
  this adds is unmeasured.
- [ps2_arm_ramread.patch](../os/device-bench/ps2_arm_ramread.patch): the EE
  reads IOP RAM without stopping the IOP thread. On its own this gained nothing,
  and the drives with it were slower than the one before. Those started 6 to
  13 degrees warmer, so the cause is open. A tight bound of 196608 helped
  standing still but made no difference on the drive with the new player, so the
  default stays.
- The player skips drawing both screens when nothing on them changed, at most
  three passes in a row, with `RGDS_PLAY_FRAME_LIMIT=2`. On the drive that was
  220 swaps a screen instead of 660, with all 220 new pictures shown.


Drive results vary by run: the second half is sometimes much slower. Compare
several runs from a similar temperature.

#### 30 pictures a second in Vice City

With the tuned core, the new player and a fixed 30 fps target, the EE thread is
the limit: 95% busy at 69% speed standing and 55-58% on the drive. In the drive,
52% of its time was the game's own translated code and 12% waiting for the IOP
thread. The rest is other emulator work, spread thin. A picture costs about 47 ms
standing and 55-60 ms driving, where 30 fps allows 33.

`ps2_vice_pace.sh auto` with [ps2_pace.c](../os/device-bench/ps2_pace.c) aims for
30 and gives a picture 50 ms when the game falls behind the clock. The game loop
reads its target from a word in unused padding, so nothing is recompiled when it
changes. One run each, new pictures per real second:

| Settings | Standing | Drive |
| --- | ---: | ---: |
| Fixed 30, detail 80 | 69% | 55-58% |
| Fixed 30, detail 40, tight 196608, Performance clocks | 90% | 75% |
| Automatic, detail 40, tight 196608, Performance clocks | 98%, 27 pictures | 92%, 20 pictures |
| Automatic, detail 50, tight 196608 | 96%, 22 pictures | 89%, 19 pictures |

The last row ran at 66-68 degrees and was heat limited for part of the time.

#### Less waiting for the IOP

[ps2_arm_ramwrite.patch](../os/device-bench/ps2_arm_ramwrite.patch) lets the EE
store into IOP RAM without stopping the IOP thread, where no translated IOP code
lies and while the IOP is not translating. Full stops fell from about 430 a field
to 7. `RGDS_PS2_RAM_WRITES=0` turns it off. The adapter also sets
`RGDS_PS2_TIGHT` for an uncompressed Vice City US v4.00 image only: 65536 since
2026-12-23, 196608 before (see "The empty city").

Drive, fixed 30 fps target, detail 80, Balanced clocks, one line per setting:

| Core and setting | Speed |
| --- | ---: |
| Before | 54-59% (6 runs, 4 of them while profiling) |
| Tight 196608 | 59.3%, 64.5% |
| Tight 196608, new core with direct writes off | 60.0%, 59.9% |
| Tight 196608, direct writes on | 62.2%, 65.2% |
| `RGDS_PS2_EVENT_CYCLES=12288`, default tight | 58.8% |
| The same, tight 196608 | 62.5% |

[ps2_arm_events.patch](../os/device-bench/ps2_arm_events.patch) adds that last
setting. It gave nothing, so the default stays.

With the automatic target and the new core, one run each unless noted:

| Settings | Standing | Drive |
| --- | ---: | ---: |
| Detail 80 (the menu trial at the time) | 94%, 20 pictures | 86-88%, 18 pictures (2 runs) |
| Detail 40, Performance clocks | 98%, 27 pictures | 95%, 21 pictures |

The drive is replayed input, so runs at different speeds end in different streets.
Treat differences of a few points as noise.

#### Where the EE thread's time goes

2026-12-22, new core, drive at a fixed 30 fps target, tight 196608. The EE thread
uses about 1.5 s of CPU time for each second of game time, so a steady 30 at
detail 80 needs about a third less. Its share by kind of work:

| Work | EE time |
| --- | ---: |
| The game's own translated code, 1,264 functions, none above 3% | 39-40% |
| Translated VU0 programs and their entry code | 6-7% |
| VIF and GIF DMA work (sized on the core before this one) | about 11% |
| Waiting for the IOP | about 5% |
| `memcpy` and the rest of libc | 6-7% |

The EE thread runs 0.45 instructions a cycle. The counters show 31% of its cycles
stalled on instructions and 36% on data, with 10 L1 instruction cache refills and
about 4 trips past the last cache per 1,000 instructions. The cost is memory, not
one slow routine.

Looked at and not worth doing:

- **VIF and GIF DMA work on the VU1 thread.** The guest data still has to be copied
  on the EE, because the game reuses its buffers. Estimated gain 6-9%, against a
  risk to the order of GS packets. Not built.
- **Translator patterns.** Address sums take 3.3% of EE time, sign extensions 1.6%,
  and a 16-byte load right after an 8-byte store of the same register 0.2%.
- **Huge pages for guest memory.** `/dev/shm` remounted with `huge=always`: 60.8% and
  61.6% against 61.5%. With the fastmem area also aligned to 2 MiB: 64.4% against
  64.0%. The TLB counters did not move, and fastmem never got a huge mapping. The
  code cache already has huge pages.
- **Huge pages for malloc** (`glibc.malloc.hugetlb=1`): 62.4% and 62.2% against 64.9%.
- **`RGDS_ARM_PRELOAD=0`:** 28-32%. With 1, the memory guard stopped both runs.

Automatic target with the new core at Balanced clocks:

| Detail | Standing | Drive |
| --- | ---: | ---: |
| 60 | | 84%, 17 pictures; 66%, 14 pictures (heat limited for 21 of 35 s) |
| 40 | 96%, 25 pictures (partly heat limited) | 95%, 22 pictures; 91%, 19 pictures (heat limited for 19 of 29 s) |

The menu trial uses detail 40 since 2026-12-22 (the owner chose it); `ps2_engine.sh`
writes the same. The owner can change it in the game menu: Graphics > Detail
distance (40, 50, 60, 80 or 100%, only shown for the US Vice City disc). The
choice is `vice-city.ini` beside the game's other settings and is used from the
next start (`src/platform/vice_city.hpp`).

### Collision tests without the VU0 program (2026-12-22)

The game calls a small VU0 program once per triangle (`0x3a0` for a sphere, `0x20`
for a line; 16 call sites around `0x13d600`-`0x141300`), about 3.8 million times in
the 33 s drive, and on a miss uses only the hit flag. `ps2_arm_vu0miss.patch`
answers a certain miss (outside the triangle's box, or clear of its plane) without
the program; anything within the margins still runs it. The program is recognised
by the hash of its code, so other games are untouched. `RGDS_PS2_VU0_MISS=0` turns
it off, `check` runs both and counts disagreements.

- Check run, drive: 3,801,088 calls, 98% answered (box 97%, plane 1%), 0 wrong.
- Same core, off -> on, fixed 30, detail 40, tight 196608: drive 70% -> 79-80%,
  standing 91% -> 98%.
- Automatic target, on: drive 96%, 23 pictures a second; standing 99%, 29.
- Core `build/ps2/tuned/v5.so` (sha 6e584462). In the menu trial; the core before
  it is in `ps2-trial/previous4`.
- Next: the loops around the calls still run per triangle as game code.

### After the collision shortcut: memory is the limit (2026-12-22)

Core v5, drive, fixed 30 fps target, detail 40, Balanced clocks. A normal run gives 79-81%, with an occasional
outlier at 72-75%, so differences under two points mean nothing.

| Tried | Drive |
| --- | --- |
| `RGDS_PS2_TIGHT` 196608 / 393216 / 786432, two runs each | 79.4, 80.0 / 78.4, 81.2 / 81.0, 80.7% |
| `RGDS_PS2_TIGHT` 2457600 / 4915200 (one field) | 80.7 / 83.1%, but 318 of 330 pictures: no more pictures a second |
| `RGDS_PS2_EVENT_CYCLES=12288` | 81.3%, against 80.1% |
| CPU up to 1992 MHz, Balanced trips (`RGDS_ARM_BOOST=cpu`) | 82.7, 82.1, 74.2%, against 80.6% |
| The same with the GPU held at 800 MHz (`both`) | 80.3% |

- 24% more CPU clock gave 2 points and reached 70 degrees in about 30 s, so PS2 games do not get the DS game boost.
- The EE thread is stalled 68% of its cycles, half on data and half on instructions, with 3.5 million last-level read
  misses a second. About 5,600 translated blocks run in 13 s, at 139 bytes each about 780 KB, and the four threads
  share 512 KB of cache. The 50 hottest blocks are 11% of the time.
- The game's collision routine at `0x13da20` is down to 3.5%, its triangle loop to about 2.5%. Native loops are not
  worth building.
- `recEventTest` is 22% including 6.8% of waiting for the IOP. The waits move elsewhere when the bound is wider.
- Not tried: prefetching DMA sources before the copies to the VU1 thread. `memcpy` is 6% of the time and 13% of the
  misses, so expect 1-3%.

### Live detail distance and sound without gaps (2026-12-23)

Drive, fixed 30 fps target, core v5, only the detail distance changed:

| Detail distance | Speed |
| --- | --- |
| 40 | 79.9, 80.5, 83.4% |
| 20 | 95.2, 94.0, 99.0% |
| 10 | 100.5, 100.6% |
| 5 | 100.6, 100.8% (whole buildings beside the road are gone) |

So [ps2_pace.c](../os/device-bench/ps2_pace.c) now steers the detail distance as well as the frame target. The game
reads it from a second word in the padding (`0x4B9E64`), and `ps2_vice_pace.sh auto DETAIL` gives the most it may be.
The core works a few fields ahead of the player: while it keeps up, `retro_run` returns in under 1 ms, and when it
does not each field is waited for 10-20 ms. That wait lowers the detail, by half in half a second and to 10 at the
least. Spare time on the EE thread brings it back. The game falls to 20 pictures only when the least detail is not
enough. The first drives with it, automatic target:

| Run | Speed | Fields at the 30 target, after the load settled | Detail |
| --- | --- | --- | --- |
| Drive | 100.7, 100.9, 100.9% | 100% | 10-23 |
| Drive, two short display stalls | 98.1, 98.5% | 42-100% per second | 10-19 |
| Standing | 100.6% | 100% | 19 and up |

A stall that is not the core's no longer counts as falling behind; with that change five drives gave 98.5-101.0% and two standing runs 101.1%.

Sound: a core that paces itself got its sound played as it came, so any second below full speed ran the queue dry.
`RGDS_PLAY_STRETCH=1` (set for PS2 games) plays it as slowly as the game runs, at the right pitch
([time_stretch.hpp](../play/src/frontend/time_stretch.hpp)). At full speed the samples are unchanged. The same drive
at about 95% speed had 139 passes with nothing left to play before, and 3 after. `RGDS_PLAY_DEBUG=1` logs each one.

### The empty city (2026-12-23)

With `RGDS_PS2_TIGHT=196608` Vice City never made a car or a person: the models
were never loaded from the disc. **Every speed above this section measured with
that value is from an empty city.** People made 10 seconds after the same
checkpoint, on the pavement outside the Ocean View hotel, 09:25:

| Setting | People |
| --- | ---: |
| Core without our later patches | 9-12 |
| Tuned core, 196608 | 0 |
| Tuned core, 8192 / 16384 / 32768 | 15 / 15 / 13 |
| Tuned core, 49152 / 65536 / 98304 / 131072 | 9 / 9 / 13 / 13 |

One run each. The adapter now sets 65536. Turning off the VU0, IOP RAM, handoff
and preload changes made no difference. The bench reaches free play with
checkpoints; the count is the EE word at 0x4BA1F0.

### Sound gaps and density in traffic (2026-12-23)

The player kept about 100 ms of PS2 sound ready. In traffic a slow frame takes 60 to 75 ms, so two in a row emptied the
queue. It now keeps 160 ms (`SoundPace`, `play/src/frontend/main.cpp`). That adds about 60 ms of sound delay. 16 drives
through traffic on Ocean Drive had no gap except the one the bench causes by saving a state. Before, about half the drives
had one or more.

Same drive, Performance clocks, share of the time at the 30 fps target. People are counted, since an emptier street is
faster:

| Setting | Drives | At 30 | People nearby |
| --- | --- | --- | --- |
| Full density | 4 | 75-91% | 10-17 |
| Cars and people fixed at 60% | 4 | 94-98% | 6-13 |
| `RGDS_PS2_CROWD=60`, all taken away after 1 s at 20 fps | 4 | 90-98% | 5-13 |
| `RGDS_PS2_CROWD=60`, after 3 s (as in `ps2_pace.c`) | 4 | 78-96% | 7-15 |

`RGDS_PS2_CROWD` is off by default. More lag for the EE (98304), staying at 20 fps longer after a dip, and mixing silent
SPU2 voices in batches gave no gain.

Other places, installed core, about 13 s each: walking and standing on the beach side stays at 30 (up to 25 people), a
second drive 87-100%, and the hotel lobby in daytime 46-60% once people are there. None of these eight runs had a sound gap.
In the lobby the MTVU, GS and IOP threads are all busier than on the road.

Lobby, more lag for the EE (1200000 cycles) except in the case named. Each figure is one run:

| More lag except | At 30 | People |
| --- | --- | --- |
| Installed (never more) | 51%, 48% | 2-6 |
| never held back | 96%, 93% | 0 |
| while the EE is idle | 46%, 46% | 2-7 |
| while the EE is idle and the disc was read in the last 4.9M cycles | 71%, 89% | 0-3 |

The faster rows are faster because the people are missing, so none is used. The last row also had one sound gap.

### Programs made ready while the game starts (2026-12-23)

The stalls that were left (0.1 to 0.5 s, more often after dropping the page cache) looked like the disc and were not: with
every thread's wait sampled during one, the card had nothing in flight and all of them waited for the GS thread, which
was building a GL program at the draw that first needed it. That costs 5 to 100 ms each on a Cortex-A55, also when the
binary is in the core's own pack.

`ps2_arm_preload.patch` remembers the selector of every program a game draws with, in the same pack, and builds them all
when the game is identified: 47 take 0.13 s from the pack and 0.6 s on a new profile. A new profile knows them from
`resources/gl_programs/SERIAL.txt`, which `stage_engine.py` copies from [gl_programs](../tools/armsx2/gl_programs).
`RGDS_PS2_PROGRAMS_OUT=FILE` writes such a list when the game closes, `RGDS_PS2_PRELOAD=0` turns it off. The list has the
opening drive only: other parts of the city need more, each once per device.

| Core, cold page cache | Drives | Stalls over 60 ms inside the core | Drives with silence |
| --- | --- | --- | --- |
| v5, logs on the card and in memory | 10 | 17, in 5 drives | 4 |
| v6, programs known | 6 | 1 (64 ms) | 2, one pass each |

Speed with v6: 98.6-101.6%. Started from the installed `rgds-run`, with real sound, the opening videos run at 34-37 of
60 fields a second, as with the old core and player (not looked into).

### Next route, not measurable yet

- **Traffic and crowds.** `0x4B4610` is the game's own car density multiplier
  (script command 01EB; 1.0 = normal) and `0x4B4578` is probably the pedestrian
  one. `RGDS_VICE_WORDS="4B4610=3F000000,4B4578=3F000000"` halves both in
  `ps2_armsx2.sh`. This changes the game, so it is the owner's choice.
  Tried on the drive at a fixed 30 (detail 40, tight 196608): normal 71%, none
  70%, four times 74%, all within the spread. The checkpoint is the opening
  mission, which has no traffic at all, so this says nothing about a busy street.
  It needs a checkpoint from free play.

After about ten minutes of back-to-back runs the 70 C limit decides the speed.
`RGDS_PROF=PREFIX` makes the tuned core write its map of generated code.

#### The Simpsons: Hit & Run

The European disc (SLES-51897, CRC 73E68475) boots in the stock ARMSX2
nightly with OpenPS2BIOS 0.8. In the ARM64 build VM it passed the intro,
menus and opening cutscene and reached the first level. Walking, traffic,
map and pause menu worked. Driving was not reached.

On the Plus the same street checkpoint, standing still with framebuffer copy,
ran at 29.7% (`io4all`, GS queue 3) and 23.4% (`pbo16`, queue 1). The EE thread
was busy 96% and 98% of the time. Free memory stayed above 300 MiB.

The game runs at 50 Hz and showed 95 distinct pictures in 105 refreshes on
the street. Whether deinterlacing accounts for some of them is unchecked.

| VM, standing in the street | EE per game second | VU1 | GS |
| --- | ---: | ---: | ---: |
| Hit & Run, excluding the main wait address | about 560 ms | 130 ms | 680 ms |
| Vice City, excluding waits (see above) | 130 ms | 44 ms | 136 ms |

Treat the ratio as rough. Hit & Run used the stock core, whose waits can only
be identified by address, while Vice City used the symbol build. The Mac was
also busy with other work, and the GS thread includes the VM's software GL.
The direction is clear: this game is heavier than Vice City, which already
runs at half speed on the Plus.

#### Experimental four-core IOP worker

ARMSX2 revision `30f990c113a763b4582468be832161604edb57e8` budgets one CPU each for the EE, GS, IOP and threaded VU1, then reserves two more for other tasks. The Plus has four. The [IOP experiment](../os/device-bench/ps2_arm_iop4.patch) removes that reserve in a separate benchmark build. Apply it together with the PBO patch. It preserves the architecture, VM, debugger and performance-tier checks. Keep this build out of the default launcher.

For private reproduction against the exact stock nightly, use `ps2_arm_pbo.py --iop4 STOCK.so TEST_DIRECTORY/io4all/armsx2_libretro.so` after creating the io4all directory. The generator verifies the input and output and changes all six compiled copies of the core-count expression, including five inlined copies. An earlier trial that changed just the standalone function left the worker off. The tested library came from the pinned binary. The source builds below use the same two changes.

Use `RGDS_ARM_STORAGE=io4all RGDS_ARM_COPY=framebuffer RGDS_ARM_VIDEO=basic` with the same test script and the stock EE clock. The script selects IOPThreadChoice 1 in a private settings file. Use `ps2_armroute.py --require-iop` on checkpoint runs to verify worker activity. At 1.8 GHz the control measured 44.7% speed and the first threaded run measured 51.5% (15.52 FPS sidewalk and 14.76 FPS road). Pinning the EE, GS and VU threads on the unmodified scheduler build separately reached 45.7% with one clock sample at 1.608 GHz.

Starting from the ISO with a warm shader cache took 189.9 seconds through callback 7500. The HUD advanced from 21:21 to 21:41. Captures at 6300, 6900 and 7500 showed 17.54 FPS by the car, 13.52 running and 11.07 by the shops. At least 222,900 KiB remained available. In the last 25 readings, 14 were at 1.608 GHz and 11 at 1.416 GHz. The longer test did not establish a sustained improvement.

In seconds 25–41 of the separate gameplay profile, 69.4% of 2,612 IOP samples landed just after the ARM wait-for-event instruction in WaitForLineChange. A high IOP thread percentage includes waiting. The EE still spent 52.5% of 2,348 samples in anonymous memory, including generated code. These samples do not imply that eliminating the worker wait would speed the EE up by the same amount.

With `iopThreadDeferSif = true` in the trial INI, a repeat reached 50.4% at 1.608 GHz (15.23 and 13.77 FPS). The following run with normal transfers reached 47.3% (13.77 and 13.57 FPS), including one 1.416 GHz reading among eleven at 1.608 GHz. Both HUDs reached 21:42. This pair alone gives little evidence of a sustained road FPS gain. Keep normal transfers for the baseline.

#### Vice City EE instruction sampling and poll experiment

With the four-core worker active, guest EE rates 100%, 75% and 60% reached 50.4%, 49.7% and 49.6% of real time. The handheld clock fell during the latter two runs, down to 1.104 GHz in the last one. These runs give no reason to change the default EE rate.

Compile `rgds_prof.c` with `-DRGDS_PROF_ARM_EE` only for the pinned Plus build with the readable, executable mapping 0x111d00000–0x117d00000. The optional .ee file records the instruction at the sampled PC and the preceding word on the same page. Verify the generated block address for each run. The range here is specific to the private checkpoint loaded at callback 360. Use LLVM's llvm-mc on the host. Times are seconds since profiler startup.

```sh
python3 os/device-bench/ps2_ee_samples.py RUN/perf --start 26 --end 41 \
  --region 0x111d006d4 0x111d006fc --llvm-mc /opt/homebrew/opt/llvm/bin/llvm-mc
```

At guest PC 0x00277B88, the US v4.00 game loads a gp-relative word and compares it with 2 until the condition changes. The generic detector treats the in-place signed comparison as a dependency between iterations. The [experimental source patch](../os/device-bench/ps2_arm_vc_wait.patch) recognizes this single loop by CRC, address, target, length and all seven instructions. A standalone detector check rejected every single-bit variation. It has not been built into a full core.

The device experiment changed only the matching generated loop in a temporary process. It advanced a negative cycle delta to zero and used the existing event exit, which returns to the poll. Unlike a source build, it did not set the core's WaitLoop fast-forward marker. The first test process exited with status 132 after checkpoint load. Two subsequent runs with explicit instruction-cache synchronization finished normally.

At 1.608 GHz throughout both measured routes, the instrumented control reached 50.3% and 13.91 road FPS. The event-exit trial reached 49.9% and 13.89 road FPS. Both reached 21:42. Poll samples during seconds 26–41 fell from 107/945 to 1/855 of the sampled EE cache instructions. CPU thread samples on the core page containing the IOP lag spin rose from 144/2129 to 243/2153. This is consistent with shifting work into synchronization. The change did not improve measured gameplay and remains outside the standard test build.

#### Thread timing and memory on the Plus

The libretro frontend owns pacing in these NTSC runs. With `DynamicEECycleRateTrace` set and the dynamic governor off, the shadow trace recorded zero windows. The VM's frame limiter calls `OnFrameNotThrottled` in that mode. The Plus kernel also lacks per-thread schedstat.

For checkpoint runs, rebuild the adapter with `ps2_armstate.c` and set `RGDS_ARM_THREAD_STATS=1`. The adapter logs the tick frequency and per-thread user plus system ticks from Linux at each marker. The route analyzer matches thread IDs and computes the delta for the alley, street and combined route. A thread using one core continuously measures 100%. This includes busy waits and time attributed to wait-for-event instructions. In the 1.608 GHz control the EE used 95.6% in the alley and 95.5% on the street. The IOP used 93.9% and 94.3%, GS used 56.2% and 66.0%, and VU1 used 37.4% and 40.0%.

| Configured IOP lag bound (EE cycles) | Route speed | Road FPS |
| ---: | ---: | ---: |
| 4,915,200 (default) | 50.3% | 13.74 |
| 9,830,400 | 50.4% | 13.57 |
| 24,576 | 50.5% | 13.84 |

The default run included one lower CPU clock sample. The core can tighten the effective bound for audio streaming, memory card access or transfers. Retain the default.

The opt-in benchmark flag `RGDS_ARM_FAST_ADD=1` disables the extra guard-bit emulation for EE single-precision ADD/SUB in the temporary INI. Two comparisons at 1.608 GHz reached 51.6% versus 50.6%, then 51.2% versus 50.2%. Both reached the road at 21:42. This changes floating-point results and a short route cannot establish correctness elsewhere. The default keeps the original arithmetic. Disabling overflow clamping too reached only 50.4% with two lower clock readings.

Each run creates a unique temporary HOME. Mesa's default shader cache accumulated about 1.7 MiB per run there. The script now shares a separate `TEST_DIRECTORY/mesa-cache` on the SD card even when the emulator's own cache is fresh. Record whether the driver cache is warm when comparing boot times.

Moving 77 old test caches out of tmpfs freed 132.5 MiB. With the shared cache, the 500 µs IOP idle-watch control retained 328,408 KiB available at the lowest sample. The 50 µs run reached 48.8% versus the control's 49.7%. An earlier 50 µs run at 51.8% turned onto another street and is excluded. The 10 µs run used less IOP CPU time but reached only 48.0%. Retain the 500 µs default.

#### Pixel cost and driver threading

The libretro option clamps the internal resolution to whole multiples
of native. For diagnostics only, the rebuilt adapter can leave the
private INI multiplier in place with `RGDS_ARM_TEST_SCALE=0.5` or `0.75`.
The core warns about rendering errors below native. Keep the default 1.
The following runs used guarded arithmetic, threaded IOP, fixed allocation
thresholds, default CPU placement and a post-route capture on the Plus.

| Internal scale | Fragment busy | Vertex/tiler busy | Route wall time | Real time | Upper submits with video/s |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0.5 | 25.9% | 2.9% | 21.664 s | 50.9% | 15.24 |
| 1 | 65.3% | 2.8% | 21.994 s | 50.1% | 14.99 |

Both produced 330 separate video submissions, reached 21:42 and used
97.3% of one CPU for the EE thread. The half-scale picture was softer.
Panfrost engine percentages use complete sample intervals inside callbacks
420–1080. Reducing pixel load substantially made little difference to game
speed in this scene. This comparison does not rule out CPU overhead in
the graphics driver or different behavior in other games.

Separate native runs with `mesa_glthread=false` and `true` measured 49.8%
and 50.9% respectively. Mesa acknowledged the override but the thread
snapshots did not establish that a new worker ran. Leave it unset.
The pinned nightly predates upstream's [draw-row coalescing change](https://github.com/ARMSX2/ARMSX2/commit/1563ae0).
The test INI has `CoalesceRenderPasses` disabled.

#### Plus worker placement and measurement stalls

With `RGDS_ARM_THREAD_STATS=1`, the checkpoint adapter samples Linux
thread masks, migrations and involuntary context switches alongside
CPU ticks. On this four-core Plus, mask 0xf permits all CPUs and 0x8
means CPU 3. `RGDS_ARM_PIN_EE=1` pins the main EE worker after a
successful checkpoint load. `RGDS_ARM_PIN_EE=separate` also excludes CPU
3 from other existing emulator threads where possible. Both settings
apply only to the replay process. The runner checks worker masks at
every timing marker. Leave placement at 0 for normal use.

These muted runs used the threaded IOP, original arithmetic, 128 KiB
allocation thresholds and a capture every 180 callbacks. All 330 video
updates reached separate SDL submissions in every run.

| Placement in run order | EE migrations | EE involuntary switches | Real time | Upper submits with video/s |
| --- | ---: | ---: | ---: | ---: |
| Default | 171 | 3029 | 49.3% | 14.72 |
| Pin EE alone | 0 | 6257 | 49.5% | 14.77 |
| Separate | 0 | 1165 | 50.2% | 14.97 |
| Separate | 0 | 1512 | 49.8% | 14.87 |
| Default | 155 | 3269 | 49.6% | 14.79 |

Each pair favored separating the EE slightly. Pinning alone increased
involuntary switches. Neither change explains the factor of two needed.

For a timing pass after verifying the route with regular screenshots,
set `RGDS_ARM_POST_SHOT=1` and point `RGDS_PLAY_SHOTS` at a fresh folder.
The adapter measures callbacks 420–1080, then the frontend captures both
panels at 1082 and exits at 1140. This keeps the panel readbacks and BMP
writes outside the timed interval. In the first default and separate
runs, all seven upper-panel gaps over 100 ms straddled screenshot steps.
The gap metric uses the return times of consecutive SDL presents with
new video, so it cannot establish physical scanout timing.

With a post-route screenshot only, default scheduling reached 49.8%
and 14.88 submissions with video/s (329 callbacks). Separation reached
50.2% and 15.04/s (330 callbacks). Both reached 21:42. The upper-panel
95th percentile gap measured 82.4 and 79.1 ms respectively. One default
gap exceeded 100 ms and none did with separation. EE involuntary switches
increased from 5,418 to 16,957 in this pair, reversing the earlier trend.
The callback mismatch and variable switch counts limit the comparison.
Keep separation experimental. The 13.39 FPS overlay at step 1082 in the
separated run is an instantaneous street reading.

#### Process memory on 1 GiB devices

Set `RGDS_ARM_MEMORY_STATS=1` to sample the game process's Linux
`smaps_rollup` about every five seconds. The optional `memory.log` columns
are uptime in seconds, system available memory, RSS, proportional set size,
anonymous memory and anonymous huge pages. Memory columns use KiB.
`ps2_armroute.py` reports only samples inside the gameplay window. Use
`ram.log` for the more frequent system memory and process high-water readings.

`RGDS_ARM_TRIM=1` fixes glibc's mapping and heap trimming thresholds at
128 KiB for the frontend process. This keeps the two-arena limit and the
original memory guard. The default uses the runtime's adaptive thresholds.
On the Plus, matched Vice City replays with guarded arithmetic, threaded
IOP and Balanced clocks gave these results. The RSS readings are snapshots
after the indicated callback marker, not process peaks.

| Thresholds | RSS at 540 | RSS at 720 | RSS at 1020 | Peak recorded VmHWM | Route speed |
| --- | ---: | ---: | ---: | ---: | ---: |
| Adaptive | 336.4 MiB | 345.4 MiB | 349.7 MiB | 350.1 MiB | 49.5% |
| Fixed | 319.6 MiB | 328.4 MiB | 332.0 MiB | 342.1 MiB | 49.2% |

Both runs delivered 330 video callbacks separately and reached 21:42.
The fixed thresholds saved about 17 MiB during the route. Keep this
opt-in pending tests of allocation-heavy scenes in other games.

The core already hints for transparent huge pages on generated code.
Extending hints to heap allocations via `glibc.malloc.hugetlb=1` raised
anonymous huge page use at marker 720 from 10 to 24 MiB. Speed measured
49.1% versus 49.8% without heap hints. Leave the kernel policy alone.

#### IOP slice size and stall counters

The default worker starts whenever it has budget. For a private comparison use
`ps2_arm_pbo.py --iop4 --min-slice 2048 ORIGINAL OUTPUT` or 8192. For a source
build set the initial `s_min_slice` in `pcsx2/IopThread/IopThreadVm.cpp` to the
same number of EE cycles. Pending events, due transfers and EE spin waits can
still trigger smaller slices. Keep the default of zero outside these trials.

Rebuild the state adapter with `ps2_armstate.c` and enable `RGDS_ARM_IOP_STATS=1`
on the threaded checkpoint route. The read-only probe requires the Linux ARM64
nightly with build ID `d2555e51e1176327` and its original layout. It reads
relaxed atomic counters at the time markers. Use `ps2_armroute.py --require-iop`.
The IOP idle interval includes time watching for work and can overlap EE work.

| Minimum cycles | Route speed | Upper submits with video/s | Slices | IOP idle | EE lag wait | EE hold wait |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 2048 | 48.1% | 14.36 | — | — | — | — |
| 0 | 48.7% | 14.54 | — | — | — | — |
| 8192 | 47.5% | 14.19 | — | — | — | — |
| 8192 | 47.9% | 14.31 | 845,392 | 17.724 s | 0.779 s | 1.434 s |
| 0 | 48.6% | 14.51 | 3,407,242 | 16.366 s | 0.733 s | 0.983 s |

All five muted runs used fast addition and one step per pass. The route
reached the same street at 21:42 with 330 separate video submissions and
1.608 GHz CPU samples. Minimum available RAM was 317,756 KiB. The last two
runs recorded zero near-bound wait time and about 3.64 million EE event
tests each. Batching reduced slices by 75% but increased hold waits. The
default recorded 1.716 seconds of lag and hold waits over 22.669 seconds
for 11.013 seconds of emulated audio. These waits explain only a small
part of the gap to real time.

#### Threaded EE event checks

With `RGDS_ARM_IOP_STATS=1` the adapter also emits `armff` counts for EE
event entries through wait-loop, timeout and interpreter shortcuts. These
counts describe how the CPU arrived at a check. They do not measure cycles
saved. The 330-picture control logged 62,865 wait-loop entries out of
3,643,326 checks (1.7%) and zero timeout or interpreter skips.

For the pinned build, `ps2_arm_pbo.py --iop4 --omit-reply-stats` omits
the threaded call to `m_replies.OnEventTest` inside `Thread::NoteEventTest`.
This invalidates reply idle-history diagnostics. The first trial had 327
video callbacks and a different street position. A matched repeat reached
48.5% versus 49.0% with accounting, with 330 separate submissions each.
Keep reply accounting enabled.

Combine the adapter and the `RGDS_PROF_ARM_EE` sampler to write a
`.events` file with sample milliseconds, thread ID and the last and next
scheduled EE cycles. The adapter checks the build ID and mapping before
registering the schedule address. Save process maps and thread names
**during gameplay**. The exit dump can occur after the worker threads and
JIT mappings disappear. Use the live maps and thread list under the same
prefix as the instruction and event files with `ps2_ee_samples.py`.

In seconds 26–41, 560 of 862 CPU thread JIT samples had the default 3,072
cycle gap. The other 302 had earlier deadlines. This weights gaps by
sampled execution time. It cannot establish the fraction of all checks
triggered by the fallback deadline. Filter by thread ID because the IOP
also executes within the sampled cache range.

The isolated `--iop4 --event-gap 3840` trial changed the initial threaded
deadline in `_cpuEventTest_Shared`. Explicit earlier deadlines still applied.
Changing the fallback can affect interrupt latency. Retain the original
3,072 cycles. Increasing it by 25% eliminated only 4.0% of the event checks.

| EE fallback | Checks | Wall for 11.015 s of audio | Speed | HUD at 900 / 1080 |
| ---: | ---: | ---: | ---: | ---: |
| 3840 | 3,497,995 | 22.626 s | 48.7% | 12.93 / 11.91 |
| 3072 | 3,642,951 | 22.573 s | 48.8% | 13.29 / 12.64 |

Both runs reached the same street at 21:42 with 330 separate submissions.
One of eleven CPU samples fell to 1.416 GHz in the trial. The remaining
samples and the control were at 1.608 GHz. No clear speed improvement.

#### Memory copies during gameplay

In the dispatcher profile at seconds 30–49, the Plus libc copy routine
(file offsets 0x9a900 to 0x9aa40 exclusive) accounted for 141 of 2,597
EE samples, 77 of 2,126 GS samples, 22 of 1,214 MTVU samples and 2 of
3,155 IOP samples. Three ARMSX2 call sites accounted for 134 of the
141 EE hits. Sampling measures where execution was interrupted. It
cannot establish how much of this work overlaps across cores.

The experimental [copy routine](../os/device-bench/ps2_copy.S) uses
128-byte NEON batches for non-overlapping copies of at least 256 bytes.
All other copies go through libc memmove. Keep the library in a private
test directory and limit LD_PRELOAD to the test process.

```sh
zig cc -target aarch64-linux-gnu -mcpu=cortex_a55 -shared -fPIC \
  os/device-bench/ps2_copy.S -o copy0.so
zig cc -target aarch64-linux-gnu -mcpu=cortex_a55 -O2 -fno-builtin-memcpy \
  os/device-bench/ps2_copy_check.c -ldl -o copy-check
# Run on the Plus
./copy-check
LD_PRELOAD="$PWD/copy0.so" ./copy-check
```

Both passed 131,088 checks of the returned address, contents and adjacent
bytes for lengths 0–8192 at 16 alignments. Explicit source and destination
prefetch 192 bytes ahead reduced 1 KiB throughput to 0.89–0.95 GB/s from
2.46–2.72 GB/s in the controls. The gameplay trial omits both hints.

Four muted Vice City replays used the same checkpoint, inputs, native
resolution, guarded arithmetic, four-core worker and fixed allocation
thresholds. Only the two middle runs loaded copy0.so alongside the
panel probe. All four reached the street at 21:42 with 330 new video
submissions in the measured window and CPU samples at 1.608 GHz.

| Run | Wall seconds | Real time | New video/s | p95 gap (ms) |
| --- | ---: | ---: | ---: | ---: |
| System 1 | 21.931 | 50.2% | 15.03 | 79.9 |
| Trial 1 | 21.704 | 50.8% | 15.20 | 78.3 |
| Trial 2 | 21.893 | 50.3% | 15.07 | 80.5 |
| System 2 | 21.715 | 50.7% | 15.20 | 78.9 |

The difference changed direction in the second pair. Keep the system
routine. The EE thread used 96.7–97.2% of a core including waits.

#### ARM64 guarded add and subtract

The optional [ARMSX2 patch](../os/device-bench/ps2_arm_guard.patch)
uses `-DRGDS_EE_GUARD_SELECT=1` with the default inline guard implementation.
It skips masking for exponent gaps of zero or one and shares a mask for
larger gaps in either direction. Keep guarded arithmetic enabled. This
change has no disc ID checks or game timing overrides.

```sh
zig cc -target aarch64-linux-musl -mcpu=cortex_a55 -O2 -static \
  os/device-bench/ps2_guard_check.c os/device-bench/ps2_guard_check.S -o guard-check
```

Run `./guard-check` on the Plus. The standalone assembly mirrors the two
instruction sequences. For each sign and exponent pair it checks 16 edge
and four pseudorandom mantissa pairs. All 20,971,520 add/subtract results
matched bit for bit across two FP modes (default and toward zero with
subnormal flushing). The first version without the small-gap shortcut
regressed from 8–9 to 13 ns for nearby inputs. Median times across three
runs of the revised version include function call and loop overhead.

| Random exponent difference | Baseline ns/add | Candidate ns/add |
| --- | ---: | ---: |
| ±1 | 8.43 | 8.39 |
| ±8 | 15.23 | 14.05 |
| ±30 | 14.94 | 13.82 |
| ±100 | 13.89 | 13.33 |

These measurements exclude register allocation and actual game input distributions.
See the source builds below for the combined test.

#### ARM64 block dispatch

The pinned sampler records w0 at the final indirect branch of DispatcherReg
in `.dispatch` after checking the surrounding instructions. Use live thread
names and maps as above. In seconds 30–49 of a muted checkpoint run, 46
of 2,597 CPU thread samples fell in the dispatcher at 0x111d00098 through
0x111d000b8. Of 37 at the final branch, 33 targeted low RAM and four
targeted its high alias. Sampling weights time at the branch and can
overrepresent slow lookups.

The optional [source patch](../os/device-bench/ps2_arm_dispatch.patch)
requires `-DRGDS_EE_DIRECT_RAM`. It selects recRAM directly for guest PCs
below 32 MiB, preserving live block-pointer loads and the normal translation
for aliases and ROM. The source builds below include this option.

Build the separate data lookup check with
`zig cc -target aarch64-linux-musl -mcpu=cortex_a55 -O2 -static os/device-bench/ps2_dispatch.c -o dispatch-check`.
Feed the third column of the CPU thread's dispatch records to its stdin.
On the Plus all 8,388,608 low RAM slots and both endpoints of every 64 KiB
page agreed. Replaying the full 46-address trace (40 low) gave median
7.01 ns per table lookup and 5.89 ns direct across four runs each.
This short, warm synthetic test excludes the jump and execution of the
target block. The unchanged core reached 48.5% real time and 14.47 upper
panel submissions with new video per second. No in-game gain established.

#### ARMSX2 source builds for the Plus

The [build script](../os/device-bench/ps2_arm_build.sh) targets ARM64 Linux
and uses the ARMv8-A instruction set with Cortex-A55 scheduling. It builds
the OpenGL libretro core from 30f990c113, leaving Vulkan and the desktop
frontends out. All variants include the 16 MiB upload buffer and the
four-core IOP change. None includes a disc-specific wait loop.

The test builder used Ubuntu 24.04 ARM64 with 7 GiB RAM, a 3.4 GiB tmpfs,
Clang and LLD 19, LLVM 19 tools, CMake, Ninja, curl, git, patch, pkg-config,
flex, bison, and development files for PNG, JPEG, zlib, zstd, FreeType,
Fontconfig, udev, D-Bus and curl. The loader expects the OpenSSL curl ABI.
The script builds the remaining dependencies under the work directory.
Use a new directory when changing patches. Reuse it across variants.

```sh
for variant in control both guard dispatch poll livein; do
  bash os/device-bench/ps2_arm_build.sh /dev/shm/armsx2 "$variant" || exit 1
done
```

Keep the resulting `source-*/armsx2_libretro.so` paths under the private
test directory. The [loader check](../os/device-bench/ps2_arm_check.c)
verifies the variant, API, ISO support, OpenGL option and audio rate.
The benchmark runner also checks the executable mapping in the live process.
Leave the nightly-specific profiler and IOP counter offsets disabled.

```sh
cd "$TEST_DIRECTORY"
LD_LIBRARY_PATH="$PWD" ./check-core source-both/armsx2_libretro.so rgds-30f990c113-both
export RGDS_ARM_STORAGE=source-both RGDS_ARM_COPY=framebuffer RGDS_ARM_VIDEO=basic
export RGDS_ARM_TRIM=1 RGDS_ARM_FAST_ADD=0 RGDS_ARM_EE_RATE=100
```

All six variants passed the loader check in the builder and on the
Plus. Two muted Vice City
checkpoint replays per build produced 330 upper-panel submissions with
video per measured window. All reached the street at 21:42, with eleven
CPU samples each at 1.608 GHz. Runs below share a cache and appear in
test order. Both pairs ran without sampling the instruction pointer.

| Variant | Elapsed | Speed | New video/s | p95 gap | Peak sampled RSS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Source control | 22.019 s | 50.0% | 14.99 | 80.8 ms | 334.3 MiB |
| Guard and dispatch | 21.703 s | 50.8% | 15.20 | 81.2 ms | 336.6 MiB |
| Guard and dispatch | 21.646 s | 50.9% | 15.23 | 80.7 ms | 335.4 MiB |
| Source control | 21.881 s | 50.3% | 15.07 | 80.5 ms | 336.4 MiB |

The combined build finished 316 ms and 235 ms sooner. The differences
are within the range seen across earlier runs. Pedestrian positions in
the second pair differed.

The follow-up isolated each change. A separate `poll` variant checks
for incoming work up to eight times before the ARM wait instruction
when the IOP is configured to spin for at least 10 µs and the long
watch policy is active. It retains the original deadline and sleep
handshake. This affects host waits only. The shared checkpoint and
input sequence are unchanged.

| Variant | Elapsed | Speed | New video/s | p95 gap | Peak sampled RSS |
| --- | ---: | ---: | ---: | ---: | ---: |
| Guard | 21.828 s | 50.5% | 15.12 | 81.4 ms | 337.4 MiB |
| Dispatch | 22.064 s | 49.9% | 14.95 | 82.5 ms | 336.2 MiB |
| Short IOP poll | 21.880 s | 50.3% | 15.07 | 80.2 ms | 335.0 MiB |
| Source control | 21.747 s | 50.6% | 15.16 | 79.9 ms | 335.5 MiB |

The dispatcher run had one clock sample at 1.416 GHz. The other 43
samples across the four runs were at 1.608 GHz. All four runs submitted
330 video updates separately and reached the street at 21:42. The poll
variant took 133 ms longer than its paired control. This measures the
build as a whole. There is no counter for entries into the polling loop.
Neither isolated JIT change established a gain. Keep all three changes
experimental pending a repeatable benefit and tests on additional discs.

#### ARM64 loop entry registers

The `livein` variant filters the existing sorted list of self-loop
register candidates using the backward analysis state at loop entry.
This avoids reserving a host register for a guest value killed before
its first use. The five-register limit, dirty writeback, event checks
and guest timing stay unchanged. Select `RGDS_ARM_STORAGE=source-livein`
and check the `RGDS loop plans` line in front.log after shutdown.

Across boot and replay, 198 compiled loop plans would have reserved
335 registers before filtering and reserved 200 after filtering. These
are compile-time counts. The profiler did not count executions of the
affected loops. The muted checkpoint replay at 1.608 GHz took 21.955 s
for 11.012 s of game time (50.2%, 15.03 video submissions/s). The EE
thread consumed 96.6% of a core. Peak sampled RSS was 335.6 MiB.
The following control at the same clock took 22.136 s for 11.019 s
(49.8%, 14.91 video submissions/s). Both reached 21:42 with 330
unbatched submissions. The 0.4 percentage point difference falls
within earlier run variation. Keep this change experimental.

#### Profiling the ARMSX2 source builds

On Linux ARM64, run `bash os/device-bench/ps2_arm_build.sh /dev/shm/armsx2 profile`.
Keep `source-profile/unstripped.so` on the analysis host. Copy only
`source-profile/armsx2_libretro.so` and `rgds_prof.so` to those paths in
the private device test directory. Set `RGDS_ARM_STORAGE=source-profile`
on a checkpoint replay. The runner prints the profile directory in
RAM and the log directory on the card. Copy the profile files to one
directory with the matching front.log. Use the corresponding unstripped
library for each variant. Do not use the stock nightly's symbol offsets.

```sh
python3 os/device-bench/rgds_prof_report.py "$run/perf" --jit \
  --maps "$run/live.maps" --threads "$run/live.threads" --route "$run/front.log" \
  --lib armsx2_libretro.so=/dev/shm/armsx2/source-profile/unstripped.so
```

The sampler records its monotonic origin for aligning callbacks 420–1080.
The reporter translates file offsets through executable ELF segments.
In the source control the text segment starts at file offset 0x92b040
and virtual address 0x93b040. The profile build timestamps each JIT
registration so the reporter can follow address reuse. A sample in the
same millisecond as a matching registration remains anonymous. The map
records registration, not eviction. Ignore samples after a cache reset
until the relevant code has been registered again.

The first source-control profile used the sampler alone, without JIT
registration. The rebuilt control matched the handheld SHA-256. In
21.999 seconds of muted gameplay at 1.608 GHz, the report counted 10,999
samples. Thread percentages below use each thread's own sample count.

| Thread | Samples | Most frequent work |
| --- | ---: | --- |
| CPU Thread | 3,268 | 51.9% anonymous code, 4.3% shared event checks, 3.9% AcquireHold, 3.8% LagSpin |
| IOP | 3,651 | 72.7% IdleWait, 7.2% SPU2 mixing |
| GS | 2,237 | 24% Mesa, 20% libc, 3.4% GSRendererHW::Draw |
| MTVU | 1,446 | 79.3% anonymous code, 6.2% ShortSpinOn |

The CPU thread had 1,431 samples in the first JIT range and 265 in the
third. The panel received 15.00 new video submissions/s during this run.
These counts include waits and can overlap between threads. A synthetic
ARM64 test of the timestamped map reused a single address for two loops.
It attributed 54 and 55 samples respectively, leaving one ambiguous.

The first timestamped source replay recorded 19,839 registrations across
the run and 11,348 samples during callbacks 420–1080. The muted Vice City
route took 22.466 s for 11.017 s of game time (49.0%, 14.69 upper-panel
submissions with video/s). Peak sampled RSS was 337.8 MiB. The sampler
can miss timer signals, so use the route log for elapsed time and thread
CPU usage. Compare performance with profiling disabled.

Of 3,173 CPU thread samples, 1,247 (39.3%) mapped to 640 distinct EE
block start addresses. The ten most sampled addresses contributed 21.1%
of those 1,247. Another 179 samples mapped to four VU0 addresses.
The reporter groups guest addresses by engine and counts dispatch and
entry helpers separately. Shared event checks, AcquireHold and LagSpin
accounted for 4.4%, 3.8% and 3.4% of CPU thread samples respectively.
On the IOP worker, 73.4% of 4,090 samples landed in IdleWait. Its wait
can overlap EE work. Reducing that percentage alone does not establish
a speedup. Test changes against elapsed time with original guest timing.

#### Cross-game tests

Use a separate trusted checkpoint per title, disc revision, firmware and
core build. Set `RGDS_ARM_INPUT=manual` to use the handheld controls or
pass the path to that game's input script. This overrides the legacy Vice
City sequence for boot, save and load. Keep the original FPU guard and
EE rate for compatibility testing. The earlier CRC-specific wait-loop
experiment is excluded from the general source branch.

```sh
export RGDS_ARM_STORAGE=io4all RGDS_ARM_COPY=framebuffer RGDS_ARM_VIDEO=basic
export RGDS_ARM_FAST_ADD=0 RGDS_ARM_EE_RATE=100 RGDS_PLAY_PACED=1
RGDS_ARM_INPUT=manual RGDS_ARM_SAVE_AT=6600 RGDS_ARM_SAVE="$STATE" \
  sh ps2_armsx2.sh "$TEST_DIRECTORY" "$PS2_ISO"
RGDS_ARM_INPUT="$GAME_INPUT" RGDS_ARM_LOAD="$STATE" RGDS_ARM_PRESENT_STATS=1 \
  sh ps2_armsx2.sh "$TEST_DIRECTORY" "$PS2_ISO"
python3 ps2_armroute.py --require-iop --disc "$SERIAL" "$CRC" --field-rate 50 "$LOG_DIR"
```

Choose a save callback during active gameplay. Replay loads at callback
360 and measures 420–1080. Use the nonzero eight-digit uppercase CRC and
serial logged for the game. Select 50, 59.94 or 60 according to the active
video mode. The field rate controls the audio duration check. Verify the
actual game speed and presentation cadence separately for each title.

In a separate Vice City test with fast addition, allowing a 1.992 GHz CPU
ceiling during replay yielded 49.3% real time versus 48.4% at 1.608 GHz.
All eleven clock samples in each window matched the requested ceiling.
Both delivered 330 separate pictures to SDL and reached 21:42. The GPU,
governor and temperature thresholds were unchanged. Keep Balanced.

#### On-panel frame delivery

With fast EE addition enabled and the shared cache, a complete ISO boot reached the car, ran down the alley and stopped at the shops. The HUD advanced from 21:18 to 21:38 in about 35 seconds between captures. The overlay read 15.57 FPS running, 13.97 arriving at the sidewalk and 15.01 standing there. The minimum available RAM sample was 291,200 KiB. This run used the old frontend pacing.

The frontend normally catches up by running multiple steps before one SDL present. A later video callback can replace a picture that has yet to reach the panel. The ARMSX2 benchmark now defaults to `RGDS_PLAY_PACED=1`, one step per presentation pass. Use `RGDS_PLAY_PACED=0` to reproduce the control. The installed OS keeps its own settings.

To measure it, rebuild `armstate.so` from both adapter sources and put the following extra library in the same test directory. Use `RGDS_ARM_PRESENT_STATS=1` on a checkpoint run.

```sh
zig cc -target aarch64-linux-gnu.2.17 -O2 -shared -fPIC \
  os/device-bench/ps2_present.c -o panelprobe.so -ldl
```

The analyzer counts SDL presents with at least one non-null video callback since the previous present on that display. It excludes partial batches at the ends. These are submission rates. Repeated pictures and physical scanout cannot be identified this way. The lower panel shows the game information screen and its submissions do not count as game frames.

| Replay order at 1.608 GHz | Speed | Game panel submissions with video per second | Extra video callbacks in batches |
| --- | ---: | ---: | ---: |
| Original | 48.9% | 12.09 | 56 / 327 |
| One step per pass | 49.1% | 14.65 | 0 / 330 |
| One step per pass | 48.5% | 14.48 | 0 / 330 |
| Original | 49.6% | 12.51 | 51 / 330 |

All four used the IOP worker and fast addition. The first control produced 10.921 seconds of audio in the measured callback window, the others 11.012–11.017 seconds. Both comparisons improved frame delivery. Emulation speed remained near half of real time.

#### Repeated panel swaps

For a diagnostic replay only, set `RGDS_ARM_PRESENT_STATS=1 RGDS_ARM_SKIP_DUPES=1` with the rebuilt probe. It flushes queued SDL drawing commands and skips at most one consecutive swap per display when the next step supplies no new video. The analyzer rejects a skipped swap if the video count changed. A frontend overlay may still change between game pictures. Leave this disabled for normal use.

| Frontend limiter | Repeated swaps skipped on top | Seconds in top swap and flush calls | Route speed | Top submits with video/s | Street HUD at 900 / 1080 |
| --- | ---: | ---: | ---: | ---: | ---: |
| On | 0 | 3.87 | 52.0% | 15.53 | 14.98 / 13.87 |
| On | 320 | 0.36 | 49.2% | 14.70 | 13.33 / 13.33 |
| Off | 320 | 0.35 | 49.0% | 14.64 | 13.32 / 12.85 |
| Off | 0 | 4.56 | 48.6% | 14.50 | 13.64 / 12.70 |

All four muted checkpoint runs used the IOP worker and fast addition. Each submitted 330 video callbacks separately during steps 420–1080 and reached the same street at 21:42. The measured CPU clock stayed at 1.608 GHz. The lowest available memory sample was 294,500 KiB. Removing most time inside SDL swaps did not consistently shorten the route. These timings include waits that can overlap emulator work. Keep the limiter and normal swaps enabled.

## Dreamcast

Flycast pinned at `3a5267a` (`LIBRETRO=ON USE_GLES=ON USE_VULKAN=OFF USE_OPENMP=OFF`, `-mcpu=cortex-a55`). It needs GLES 3.0; per-pixel sorting needs more than the Mali-G52 has.

### Forced options

Keys are `reicast_...`, not `flycast_...` (which the core ignores silently).

| Option | Ours | Why |
| --- | --- | --- |
| `internal_resolution` | 640x480 | 1:1 on the RG DS |
| `threaded_rendering` | enabled | CPU and GL overlap |
| `auto_skip_frame` | some | drop only when the SH4 falls behind |
| `alpha_sorting` | per-strip | halves translucent draws |
| `anisotropic_filtering` | off | no difference |
| `emulate_framebuffer` | disabled | slower; framebuffer copies can crash Panfrost |
| `texupscale` | 1 | CPU and memory |
| `gdrom_fast_loading`, `digital_triggers` | enabled | shorter loads; L2/R2 are buttons |
| `per_content_vmus` | VMU A1 | saves per game |
| `vmuN_screen_display`, `lightgun1_crosshair` | disabled | the VMU goes to the second screen |

### Player and runtime

- No CPU pin (threads inheriting the launcher's pin lose half their speed).
- Frames are shared as a texture, not `glReadPixels`; a panel's texture is the framebuffer colour (`RGDS_PLAY_FBO_TEXTURE`).
- Frames are paced by the clock alone and late sound is dropped (`RGDS_PLAY_PACED`: 0 sound-steered, 1 one a pass, 2 clock). Sound steering held the picture at 57 fps.
- Ports B-D are set to none, or Flycast never plugs in the VMU.
- The VMU picture's rows are bottom-first; the view flips them. One VMU, no VMU mini-games.

### Patches

| Patch | What | Switch off |
| --- | --- | --- |
| `0001` | `retro_rgds_vmu` | |
| `0002` | `glDrawRangeElements` (avoids Mesa scanning indices) | |
| `0003` | whole-buffer uploads (avoids a GPU sync every upload) | |
| `0004` | skip unchanged poly state | |
| `0005` | depth from the vertex shader (keeps early depth test; may z-fight far away) | `RGDS_FLYCAST_VTXDEPTH=0` |
| `0006` | yield in the game's wait-for-vblank loop | `RGDS_FLYCAST_IDLESKIP=0` (`2` logs) |
| `0007` | drop frames by how far the game is behind the clock | `RGDS_FLYCAST_PACE=0`, `RGDS_FLYCAST_PACE_MS` |
| `0008` | draw straight into the frontend's framebuffer | `RGDS_FLYCAST_DIRECT=0` |

`0008` needs the player's framebuffer texture, so core, player and bridge ship in one image; without it, it is slower than `0007`.

### Build traps

- Buildroot would clone 865 MB of history. The VM's `~/own-os/dl/libretro-flycast/` must hold a shallow-checkout tarball (`libretro-flycast-<commit>-git4.tar.gz`, made from `.cache/flycast-src`). Check it before any `dirclean`.
- Changed patches need `make libretro-flycast-dirclean` (or `own_os_build.py --reconfigure`).
- A direct `make` in the VM must set `BR2_DL_DIR=$HOME/own-os/dl`.

### Performance

A scripted Crazy Taxi drive holds about 60 with all patches (not yet hand-played from an installed image); SH4 thread and GPU are both near their limit. A game needs about 125-165 MB, fine on the Plus's 1 GB with `/dev/shm` as tmpfs.

Don't retry as speed fixes: SH4 underclock, threading off, DSP off, 320x240, real-w perspective, or clear/discard at frame start; none moved frame rate meaningfully. `auto_skip_frame=more` runs the game too fast. Next candidates: merging same-state polygons, not presenting an unchanged bottom panel.

Measure with `os/device-bench/dc_spike.py` (header explains staging; use a copy of userdata). Compare over a fixed 90 s run, not short windows. Only Crazy Taxi has been tried.

## Saturn

YabaSanshiro, the `yabasanshiro` branch of libretro/yabause, pinned at `848ad36` and built as upstream's Cortex-A55 target (`platform=odroid-c4`: GLES 3 and the ARM64 SH-2 recompiler). The repository's `master` is Yabause, which has no ARM64 recompiler.

**Not measured on a handheld yet, and no game run.** The options below are starting points, not results.

| Option | Ours | Why |
| --- | --- | --- |
| `sh2coretype` | dynarec | the interpreter is far too slow |
| `frameskip` | enabled | a drawn frame is dropped before the game slows down (see `0002`) |
| `addon_cart` | 4M_extended_ram | the games that need it find it |
| `resolution_mode`, `rbg_resolution_mode` | original | fill rate |
| `rbg_use_compute_shader` | disabled | needs GLES 3.1; worth measuring for games with rotating floors |
| `force_hle_bios` | disabled | upstream keeps it for debugging only |

Player and runtime:

- No CPU pin, as for the Dreamcast: the core's sound thread puts itself on CPU 3 and its rotating-background thread on CPU 2, and the emulation keeps the others.
- Frames go into the panel's texture by blit (`RGDS_PLAY_DIRECT`). Drawing straight into it (`RGDS_PLAY_FBO_TEXTURE`) is off: this core draws bottom row first.
- L and R are turned round before the core sees them, so C is on R and Z on L.
- A resume point on another disc swaps the disc before it loads the state, since closing the tray resets the drive.

Patch `0001` (`os/buildroot/package/libretro-yabasanshiro`) gives the core standard save RAM (one 64 KiB image a game, 32 KiB of it real, instead of one file shared by all games), a memory map for RetroAchievements, `.m3u` and disc control, safer states, square pixels in the high-resolution modes, and cheats of several lines.

Patch `0002` is about smoothness. Upstream's frame skipper measured against exactly 60 Hz, so a panel at 59.5 Hz would lose a drawn frame every second at full speed; it now follows how far the game is behind and forgets a little each frame. It no longer spins until the next frame is due (the player paces), and the sound and rotation threads sleep instead of spinning while they wait.

Patches `0003` to `0005` are about speed, and leave what comes out as it was:

- `0003`, the SH-2 compiler for ARM64: shorter code for memory, branches and flags.
- `0004`, the pictures: decoded tiles and sprites stay in the texture, found by what they were decoded from, and only new ones are sent. A rotating plane is drawn by rows, and the thread that waits for it helps. Planes by the rotation window (`RPMD` 3) and RBG1 still take the old, slower way.
- `0005`, the sound: only voices that play cost anything, and the effects program of the SCSP is compiled to ARM64 code.

`bench/saturn` times the core without a BIOS or a game: `make_rom.py` writes a boot ROM of our own, `bench.c` runs it with a GL that draws nothing (`gl_stub.py`). Milliseconds a frame in the build VM on a Mac, upstream with `0001` and `0002` against all five, median of 7 runs in turn:

| Scene | Upstream | Ours | Sent to the GPU a frame |
| --- | --- | --- | --- |
| 0, scrolling layers, polygons, sound with effects | 2.5 | 1.1 | 1108 -> 290 KB |
| 1, textured sprites | 4.5 | 1.5 | 3460 -> 288 KB |
| 2, sprites on a rotating plane | 9.9 | 2.3 | 3186 -> 540 KB |

These compare the two builds only. The Cortex-A55 is many times slower, its caches are smaller, and the GPU's work isn't in them.

The same folder checks that a faster core is still right, against upstream's:

- Processors: `make_fuzz.py` and `fuzz_compare.py`, random SH-2 code against the interpreter.
- Pictures: `make_rom.py OUT.bin SEED SCENE` with `BENCH_PICTURES=1`; where the sums differ, `BENCH_PICTURES=3` and `quads_compare.py`. One difference is known (seed 51, scene 1): upstream loses a frame's sprites when its texture has to grow, ours doesn't.
- Sound: `scsp_compare.c`, both SCSPs side by side, sample by sample.
- States: `BENCH_STATE=30`.

Plant a mistake now and then to see that a check still notices: the one for rotating planes passed everything until its coefficient table had the right address.

To measure with `os/device-bench/dc_spike.py` (it takes Saturn discs too), in this order: frame time and skipped frames in a 2D game, a 3D game and one with a rotating floor; then `rbg_use_compute_shader`, a build with a profile from real games (one from the benchmark would mark most of what games use as cold), and drawing straight into the panel's texture.
