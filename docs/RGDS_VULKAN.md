# DSCore enhanced 3D

DSCore can render DS 3D on the GPU through Vulkan at 2x, 2.5x, 3x, 4x or 5x, or stay at Native. This covers the
settings, the driver, how it works and how to build it; frame rates are in [Performance](PERFORMANCE.md).

[Settings](#settings) · [How it works](#how-it-works) · [Drivers](#drivers) · [Build](#build) · [Test](#test)

## Settings

In the game menu under **Graphics**, or in Game options before launch.

| Row | Saved as | Values |
| --- | --- | --- |
| 3D resolution | `rgds_scale` | 0 (Automatic), 1 (Native, default), 2, 25 (2.5x, the 640x480 panel itself), 3, 4, 5 |
| 3D edges | `rgds_smooth` | 1 Smooth (default), 0 Sharp |
| 2D scaling | `rgds_2d` | 0 Off (default), 3 Crisp, 4 HD, 5 HD soft |
| Heavy 3D scenes | `rgds_adaptive` | 1 Adaptive (default), 0 Always sharp |

- Changes between scales above Native apply live. To or from Native restarts the engine in place (about 6 s) from a
  checkpoint.
- A two-console local wireless session always runs Native, because the Vulkan 3D reads back differently.
- **Smooth** edges average four coverage-weighted 3D samples per panel pixel (an exact 2x2 box at 5x). 2D art is not
  filtered by it.
- **Adaptive** drops heavy GPU stretches to native 3D for a few seconds to hold 60 fps. `DS_ADAPTIVE` in the
  environment overrides the per-game choice.

### Automatic resolution

**Automatic** lowers the 3D resolution one step when the game loses pictures because the graphics processor is full,
and goes up again when there is room. It is a choice, not the default.

- The steps are 2x, 2.5x, 3x and 4x. The RG DS Plus skips 3x: its 1024x768 panels take 4x whole, and 3x costs its
  graphics processor no less. 5x is never picked. Battery saver stops at 2.5x.
- **The first time you play a game** it starts at 2x and also goes up while you play, one step after every 10 seconds
  without a lost picture. This ends with the first step down.
- **After that** it only goes up while the menu is open or no 3D is shown, and waits longer each time.
- **Heavy 3D scenes: Adaptive** still drops to native 3D, but only when 2x is too much as well.
- The next start begins where the last one ended, once 3D has been shown for a minute (`scale.auto` in the game's
  library folder). Choosing a number turns Automatic off. **Running now** shows the resolution in use.
- It does nothing during fast forward and local wireless, or without the driver's load counters. The launcher turns
  those on (`profiling`) for games above Native.

A change holds the picture for about 0.1 s (66-149 ms on the RG DS Plus). The rules are in `auto_scale.h`, their test
in `dscore/tests/auto_scale_test.cpp`. `RGDS_DS_AUTO=log` keeps the resolution and logs each half second instead.

Tested on the RG DS Plus on 25 December 2026 with Mario Kart DS and HD: 2x to 4x in 25 s, down to 2x and then native
with the graphics processor held at 200 MHz. Not yet tested on the RG DS.

### 2D scaling

| Mode | What it does | Where |
| --- | --- | --- |
| Off | Nearest neighbour | |
| Crisp | For pixel art: Scale2x cells, so diagonal stairs become slopes, area-sampled | Both screens, every scale |
| HD | Rebuilds structural edges and gradients at output resolution | Both screens, every scale, under any screen filter |
| HD soft (HD smooth in code) | HD with a lower edge floor and wider blends: shading steps become slopes too | As HD |

A saved `1` (Sharp) or `2` (Smooth) loads as Crisp; the engine still has both. On the 3D screen, filtered values
replace only panel pixels that are 2D art, so 3D detail, also under translucent 2D, keeps its high-resolution
composite. HD suits deliberate pixel art; HD soft suits art drawn smooth.

Selecting HD or HD soft while DSCore uses direct scanout runs the reconstruction on the CPU at 640×480 before the screen filter. A game launched with HD already selected uses the renderer and reconstructs at output resolution. These paths can differ in sharpness on the Plus and in frame rate.

## How it works

### Rasterizers

The CPU rasterizer stays the reference for anything a game can read back: display capture, the display FIFO and save
states. While none is in use, DSCore skips it and shows only the GPU image; it runs again for exactly the affected
frames. Games that capture every frame (the Zelda titles, for example) pay for both at 2x and above.

The hardware rasterizer approximates the DS; resolution alone does not establish texture, shadow, edge or capture
correctness. Stock polygon accuracy is checked by the [raster rules test](RASTER_RULES.md).

### Composition

- Engine A's layer plan, blend values and master brightness are snapshotted per scanline (`Gpu::EnhancedRow`).
- Helper threads `2d-compose-1` and `2d-compose-2` compose rows; engine A's worker and the emulation thread help, and
  the line-0 join waits for every row. `RGDS_COMPOSE_THREADS=0` composes inline.
- The 2D priority stack is cached once per native scanline, then each high-resolution 3D sample is inserted with the
  native blending, window and brightness kernels. GPU frames are fence-synchronised, with no frame of lag.
- The panel needs only 640x480 composition samples whatever the 3D scale. Crisp also scales native-only panels to 640x480 before presentation.
- The RG DS Plus composes at 1024x768 at 4x with the 2D filter on Native: every rendered pixel is then one panel pixel,
  at no extra cost (`Gpu::fit_panel`, decided again whenever the scale or filter changes in a game). 5x, Crisp and HD 2D
  stay at 640x480, where they are faster. `RGDS_PANEL_WIDTH` forces a size. Measured in [PERFORMANCE.md](PERFORMANCE.md).
- The 2D filters are in `dscore/src/core/gpu/rgds_filter2d.hpp` (test `dscore/tests/filter2d_test.cpp`). Switching
  applies live (`filter2d:N`) without touching the renderer.

### Fog and sampling at 4x and 5x

From 4x up, polygons fog themselves in the one direct pass (`DS_LEAN_VFOG`) instead of a full-screen pass afterwards,
and samples sit at pixel centres (`DS_LEAN_CENTRE`). Set either to 0 to turn it off. Against the separate pass, fog
differs by at most 7 levels of 255. `DS_LEAN_SYNC=1` prints GPU time per frame, for measuring only.

### HD

The work is split where each processor is cheapest:

1. **Rules, per native pixel, on the CPU** (`rgds_hd2d_rules.hpp`, NEON). The outlines between structurally different
   pixels are followed as runs, up to 12 pixels a step, so a shallow slope becomes one straight line instead of a row
   of stairs. Straight edges, boxes, single dots and dithers stay as drawn. The rules also say which neighbours each
   pixel smooths toward and where 2D owns the pixel.
2. **Reconstruction, per output pixel, on the GPU** (`src/platform/hd2d_shader.hpp`): blends toward flagged
   neighbours and draws each side's wedge with analytic coverage, anti-aliased over one output pixel (1.5 for HD soft).

The picture and its rules share one 256x384 RGBA8 texture (`Hd2DRules::pack`, handed over as `rgds_hd_picture`), so
the shader reads each pixel once: rows 0-191 hold the native colour, with the wedge flag in red's low bit, 2D
ownership in blue's and the blend mask in alpha; rows 192-383 hold one wedge byte per side (`Hd2DRules::wedge`). The
engine and the bridge must come from the same build. Bands of 8 lines run on the compose helpers in two steps:
`find()` marks a band's outlines, and whichever thread finds the last outlines a band depends on (two bands each side)
runs `draw()` for it. Unchanged bands keep their outlines and wedges. Tests: `dscore/tests/hd2d_rules_test.cpp` and
`filter2d_test.cpp`, whose `PanelHD` (`panel_2d.hpp`) is the CPU reference of the shader.

| Threshold | HD | HD soft |
| --- | ---: | ---: |
| An outline needs a neighbour difference of at least | 32 | 14 |
| A pixel smooths toward neighbours differing by less than | 16 | 64 |

With HD on, the present thread waits for the GPU to finish the picture before it swaps (`Display::draw_renderer`).
Without the wait more frames are dropped and they reach the panels later. Mario Kart on the RG DS Plus, top/bottom:

| | Skipped, wait | Skipped, no wait | Frame start to flip, wait | No wait |
| --- | ---: | ---: | ---: | ---: |
| 5x | 13/13% | 26/14% | 41/41 ms | 53/44 ms |
| 4x | 3/3% | 3/8% | 35/36 ms | 47/48 ms |

`DS_PRESENT_FINISH=0` or `1` overrides it.

The display lock may keep a frame up to 2.5 refreshes with HD on (2 without). At 2 a 4x game sat right on the limit
and the lock was on for 30% of the frames. Same race, 4x, 11 s runs, two each, on 25 December 2026:

| Limit | Frames locked | Skipped | Frame start to flip, top/bottom |
| --- | ---: | ---: | ---: |
| 2 | 27-31% | 3-5% | 37-39 / 36-40 ms |
| 2.5 | 85-92% | 3-3.4% | 30-34 / 33-35 ms |

`DS_PACE_LEAD` overrides it.

Without CPU rules (another producer, a paused frame) the bridge's extra GPU pass only smooths; it draws no outlines. HD needs the SDL renderer sink; on the direct present it shows plain pixels. SDL's desktop OpenGL renderer
crashes in the HD draw (the RG DS uses GLES2).

## Drivers

`DS_GPU3D=1` turns the GPU renderer on, `RGDS_VK_SCALE` picks the scale, and the launcher selects the
`rgds-experimental-vulkan` binary and writes a private ICD file. Native runs the leaner `rgds-experimental` binary. A
missing binary or driver is a launch error, not a silent fall back. Both share saves and checkpoints.

### RG DS OS

Upstream PanVK (Mesa 26.2.5) on the panfrost kernel driver, installed as `/usr/lib/rgds-panvk`. Build it with
`tools/build_panvk_rgds_os.py`.

- Bifrost is not a conformant PanVK target, so it needs `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`.
- It reports Vulkan 1.0, so newer features must be asked for as extensions, and any `vkCmdPipelineBarrier` inside a
  frame starts a new GPU batch.
- `tools/engine_patches/panvk-direct-indexed.patch` is applied, off unless `PANVK_DIRECT_INDEXED=1`
  ([why](3DS.md#vulkan)). DSCore does not set it.
- `panvk-empty-index-range.patch` and `panvk-short-indices.patch` are applied and always on: an indexed draw of
  only restart indices draws nothing, and the index search of a draw of up to 16,384 indices is spread over up
  to 64 GPU lanes.

### Stock kernel (kbase)

The stock `libmali` has no Vulkan entry points. `tools/build_panvk.py` builds a
[PanVK kbase fork](https://github.com/FristOneRR-Admin/FristOneRR-Panvk-Source/tree/efd07bab401b263a9ac114560ecdb9a2934f5d43)
(pinned `efd07bab401b263a9ac114560ecdb9a2934f5d43`, with the two `panvk-kbase-*.patch` files) into
`build/panvk-private`. The release payload still bundles it, but RG DS OS does not use it.

The launcher sets `PANVK_ATOM_STRIDE=56` (automatic detection picks 64 and faults on this Mali-G52),
`PANVK_KBASE_DVFS=none` and `PANVK_KBASE_WARMUP_MS=0`. No system ICD is registered.

It builds in the ARM64 Linux VM (or on ARM64 Linux) and needs the pinned checkout in `.cache/panvk-kbase-source`,
Meson 1.7.2 in `.cache/panvk-build-venv` (system site packages), Ninja, Clang/LLVM 18, libclc 18, the LLVM/SPIR-V
translator, SPIRV-Tools, libdrm, libudev, expat, zlib, zstd, Mako, YAML, packaging, Flex and Bison.

## Build

```bash
python3 tools/build_panvk.py                 # stock-kernel driver, needed to package
python3 tools/build_panvk_rgds_os.py         # RG DS OS driver
python3 tools/build_rgds_vulkan.py --compiler gcc-pgo  # engine, into build/rgds-vulkan-game
python3 tools/package_rgds_vulkan.py         # validated payload, into build/engines/rgds-vulkan
```

- `build_rgds_vulkan.py` builds `dscore/` with `DSPERATE_VULKAN=ON`, compiles the shaders in
  `dscore/src/core/gpu/vk/shaders` (needs `glslangValidator` and `spirv-val`) and records hashes. It installs nothing.
- `dscore/` holds no SPIR-V; only this build receives the generated blobs.
- `tools/package.py` and the OS image require the validated payload.

## Test

- `DS_VERIFY_HIRES=1` compares cached composition with the full layer-selection path, inline and without the 2D
  filter.
- `src/experimental/rgds/hires_compositor_test.cpp` checks 4,096 combinations against the native render path. Link it
  to `build/rgds-vulkan-game/build/src/core/libdsperate_core.a` with that build's `toolchain/cxx` (C++17, Cortex-A55,
  `DSPERATE_JIT=1`, `DSPERATE_NEON=1`, `DSPERATE_VULKAN=1`, include `build/rgds-vulkan-game/source/src`) and run it
  on the handheld.
- `dscore/tests/vk_probe.cpp` draws a recorded polygon list through the real renderer. Record lists with the headless
  frontend's `--dump-gpu-frame`.
- A new device or driver: test 1x first, then larger scales, repeated creation and destruction, and real games. Check
  pixels, not only return codes.
