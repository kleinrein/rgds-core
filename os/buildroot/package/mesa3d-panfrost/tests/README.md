# Driver tests for the Panfrost patches

These programs use GLES 3 and compare pixels or buffer contents with expected values. They need the GPU, so they are
run on the device, not by the unit-test discovery on a build machine.

```sh
EGL_PLATFORM=surfaceless python3 run_all.py
```

To test a library that is not installed, put its folder in `LD_LIBRARY_PATH`. `run_all.py` runs every
program four times: optimisations on, `PAN_MESA_DEBUG=noubopush`, `BIFROST_MESA_DEBUG=nolateopt`, and
both. It removes those two variables from the inherited environment first. Each program also runs alone,
under whatever the environment says, and prints one line per check.

**A run qualifies the driver only on a Bifrost GPU with Panfrost**: a renderer string such as
`Mali-G52 r1 (Panfrost)`, with model G31, G51, G52, G71, G72 or G76. The last lines give the renderer, the
number of skipped checks and a verdict. On any other renderer the driver-log checks are skipped and the
verdict says the run is a smoke test of the programs only.

| Program | Covers |
|---|---|
| `ubo_push_uploads.py` | Every way of filling a uniform buffer; updates between two draws of one batch; several blocks; vertex-shader blocks; shader switches; a change of primitive type between draws; buffers written by the GPU, before or after their first upload, or persistently mapped |
| `ubo_push_late_start.py` | Buffers and contexts that exist before the first shader with a uniform block; contexts sharing buffers and programs |
| `ubo_push_threads.py` | One thread uploading, drawing and deleting while another creates that first shader. One new process per round, with a time limit. A round passes only if a buffer was created before `glLinkProgram`, another wholly inside that call, and more after it; a renderer that links too quickly for that fails the round |
| `ubo_push_two_writers.py` | Two contexts on two threads uploading to different parts of one buffer: a mapping written and closed while the other thread's upload waits for the GPU, and two first uploads to an empty buffer at once. Fails if the mapping never fell inside the other upload |
| `bifrost_late_opts.py` | Loops with breaks and continues, per-pixel trip counts followed by a texture lookup, integer equality branches, `precise` arithmetic |
| `buffer_ranges.py` | A CPU write that follows a GPU write to the same bytes: storage buffers written by a slow compute job at offset zero and at a non-zero offset, and a transform feedback target at a non-zero offset written by one draw and by two, the second appending. Needs GLES 3.1 for the storage buffer part |
| `tiler_sparse_passes.py` | Render passes on either side of the limit below which a pass keeps the coarse tiler levels (fewer than seven vertices over its draws and their instances), at six framebuffer sizes: one draw of three, four, six and seven vertices, several draws in one pass, instances, a dense pass before and after, a multisampled pass and its resolve. Checks the pictures and, from the driver's descriptor trace, the hierarchy mask of every pass; runs itself again with `PAN_TILER_HIERARCHY_MASK` set to `0x03` and `0x82`, which every pass must then use. Fails on a driver without the spread levels or without this limit |
| `gles.py` | Shared EGL and GLES helpers |

What the driver's `perf` log is used for, on Panfrost:

- Each uniform-buffer program requires at least one shader variant that pushes one word or more, and none
  when pushing is switched off.
- Draws that must not push (range shorter than the block, no buffer, buffer over 16 KiB, buffer the GPU
  has written, persistently mapped buffer) each follow a draw that pushes. The log must show the driver
  leaving the pushing variant at that draw and returning to it at the next good one. GL may refuse the
  draws with a short range or no buffer; a refused draw never reaches the driver and is reported as
  skipped. A GL error on any other of these draws fails the check. The draws with no buffer are culled:
  the driver chooses their variants all the same, and the GPU never reads the missing buffer, which
  would fault.

These programs do not exercise three driver paths: a shader variant whose compiled push list is
rejected, a uniform buffer for which a handle is handed out or which is imported, and an upload whose
mapping fails.

Three patches add to Mesa's own unit tests, built with `-Dbuild-tests=true`:

| Test binary | Added | Covers |
|---|---|---|
| `bifrost_tests` | `src/panfrost/compiler/test/test-post-ra-cfg.cpp` | The compiler's register-copy pass |
| `panfrost_tests` | `src/panfrost/lib/tests/test-tiler-hierarchy.cpp` | The tiler hierarchy mask for one to thirteen levels, on both sides of the framebuffer size that shifts it; a mask from `PAN_TILER_HIERARCHY_MASK` and which strings are accepted for it |
| `util_tests` | `Cache.DatabaseChangedByOtherProcess` in `src/util/tests/cache_test.cpp` | A cache database opened while empty, then written, emptied and written again by other processes |

The PanVK index helper is checked on the build machine by `tests/test_panvk_index_helper.py`.
