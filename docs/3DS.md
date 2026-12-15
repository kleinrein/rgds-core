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
- Graphics page: screen fit, second screen, screen looks, 3DS lid bezels, internal resolution 1-3x
  (`RGDS_3DS_SCALE`, per game, applied at the next launch).
- Circle Pad Pro and C-stick: right stick, L2/R2 as ZL/ZR (not verified with a game).
- "Preparing graphics" card while the first shaders build. A new Mesa empties the shader cache once.

## Performance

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
