# Raster rules test

Checks that a change to DSCore's GPU raster keeps the DS rendering rules. A test ROM draws one rule per screen cell, and the headless engine's CPU raster (reference) is compared with its GPU raster cell by cell, under lavapipe on the host.

[Run](#run) · [Cells](#cells) · [What fails](#what-fails) · [Limits](#limits)

## Run

```bash
python3 tools/raster_rules.py all --engine /path/to/dsperate-headless
python3 tools/raster_rules.py all --engine /path/to/dsperate-headless --covered-rear --out build/raster-rules/covered
python3 tools/raster_rules.py all --engine ... --gpu-env DS_LEAN_NODISCARD=1 --out build/raster-rules/run-nd1
```

- `--engine` is a Linux `dsperate-headless` built with `DSPERATE_VULKAN=ON`; it runs in the Lima VM (`--local` runs it directly).
- Building the ROM needs the Homebrew LLVM cross compiler. Comparing frames needs NumPy.
- Run both backgrounds when changing translucent passes. The default rear plane has alpha 0, so the first translucent
  layer can write an empty pixel. With `--covered-rear`, a coloured rear plane with alpha 17 sets the drawn bit on
  every sample. The renderer can skip the empty-pixel pass, and the first layer must blend with the rear plane.
  Use the same flag for `build` and `run` if running those steps separately.
- `--gpu-env` passes engine switches to the GPU run only, so a candidate change is held against the unchanged CPU raster.
- Output is in `build/raster-rules/run/` (or `--out`): `cpu.raw`, `gpu/*-h.raw` and `cpu.png`, `gpu.png`, `diff.png` (red: rule, blue: rounding, yellow: edge).
- Exit status is 1 if any cell fails.

The subcommands `build`, `run` and `compare DIR` do one step each.

## Cells

The ROM (`tests/fixtures/raster_rules/arm9.c`) draws static, axis-aligned flat quads in sixteen 64×48 cells, with three 16×16 textures (A3I5, A5I3, direct colour), alpha test at 10, fog and a toon table.

| Cell (column,row) | Rule |
| --- | --- |
| (0,0) | Marker: orientation and colour decode |
| (1,0) | Translucent, same polygon ID over alpha-0 texels: blends only there |
| (2,0) | Same with another ID: blends everywhere |
| (3,0) | Translucent cut-out with depth write: a later polygon behind shows only in holes |
| (0,1) | Without depth write: the later polygon blends over the cut-out too |
| (1,1) | Depth-equal decal; invisible without the bit |
| (2,1) | Shadow volume over ID 0 (darkened) and its own ID (skipped) |
| (3,1) | Alpha test on modulated A5I3, then the same ID over it |
| (0,2) | Alpha-31 polygon, A5I3: opaque pixels take a later same-ID polygon |
| (1,2) | Fog by depth, plus one unfogged quad |
| (2,2) | Toon shading |
| (3,2) | Decal blend of A5I3 over vertex colour |
| (0,3) | Repeat and flip wrap on an opaque cut-out |
| (1,3) | Translucent over the rear plane, empty or covered |
| (2,3) | Opaque overlap order, cut-out submitted last |
| (3,3) | Alpha-31 A3I5: opaque texels take a later same-ID polygon |

## What fails

Inside a polygon the GPU's 2×2 pixels must all match the DS pixel. Two differences are expected and reported separately:

- **Edge pixels** (3×3 neighbourhood differs in either image): the GPU has no DS edge-row emulation and draws a quad's last column.
- **Rounding:** the GPU blends in float, the DS in truncated integers, so up to `--tolerance` 6-bit steps (default 2) are allowed.

Anything else is a rule difference.

## Limits

- Lavapipe is not the Mali: device rounding may differ and timing bugs never show. The ROM also boots on the handheld, where `DS_HIRES_DUMP` gives the same record.
- `DS_LEAN_NODISCARD=2` passes every cell. Don't use `=1`: it fails the same-ID, depth-write, alpha-test and alpha-31 cells ([performance](PERFORMANCE.md)).
