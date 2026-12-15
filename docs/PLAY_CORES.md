# RG DS Play core notes

Developer notes for the libretro cores in [RG DS Play](PLAY.md): what we force, patch and hook, and what not to retry. Core packages are `os/buildroot/package/libretro-*`; player-side settings are in `play/src/core/libretro_core.cpp`.

[Hooks](#hooks-and-saves) · [ZX and C64](#zx-spectrum-and-commodore-64) · [Input pages](#keyboards-and-keypads) · [Mega Drive](#mega-drive) · [Arcade](#arcade) · [Atari, VB, handhelds](#other-cores) · [ScummVM](#scummvm) · [DOS and pointer](#dos-and-the-touch-pad) · [Flash](#flash) · [EasyRPG](#easyrpg) · [Dreamcast](#dreamcast)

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

- Lite engines. The launcher lists game folders and passes a `.scummvm` hook if present.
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
