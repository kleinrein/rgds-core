# Pocket Native for the RG DS

3DS games recompiled ahead of time to ARM64: our fork of [Pocket Native](https://github.com/whovian64/pocket-native)
(MIT, Rust, a Zakuro fork), `~/dev/pocket-native-rgds`, branch `rgds`. The plan, the launch rules and the
measurements are in [docs/POCKET_NATIVE_PLAN.md](../../docs/POCKET_NATIVE_PLAN.md).

What the fork adds to upstream 0.6.6 (tag v0.6.6, 2026-12-03): `frontend/src/rgds.rs`, the shared game menu's files (control file, `.blocked`
hold with the menu's picture from `RGDS_OVERLAY_FILE` over both panels, `.capture` pictures, quit). Nothing else:
KMS on both panels, our pad (`retrogame_joypad`, read as Anbernic's RK3566 numbering) and both Goodix touch screens
already work on RG DS OS with the system Mesa (Panfrost, GLES 3.1).

- `build.sh` builds the engine on the Mac with zig (`cargo zigbuild`, aarch64 Linux, glibc 2.28 symbols, stripped)
  and the recompiler `3dsrecomp` for the Mac. Needs `rustup target add aarch64-unknown-linux-gnu`, zig 0.13 and
  `cargo install cargo-zigbuild --locked`. The engine does not build for macOS itself (Linux-only GPU code): its unit
  tests are cross-built (`cargo zigbuild --release --target aarch64-unknown-linux-gnu.2.28 -p pocket-native --lib
  --tests`) and run on the handheld.
- `stage_engine.py` fills `build/engines/pocket-native` (engine.json with SHA-256s): the program, `power.sh` from
  here (the power mode decides the clocks), each title's `profile.toml`, the licences. Never a shader list, a code
  override or anything built from a game. `tools/own_os_build.py` copies it into the image as
  `/usr/share/rgds/engines/pocket-native` when it is staged (optional; without it 3DS games play on Tanuki3DS only).
- A development engine goes in `/data/rgds/engines/pocket-native` on the handheld (found first).

## Building a game by hand on the Mac

The owner's way is the kit (PC) or the Android app. For a test on the Mac, from your own dump:

```bash
cd ~/dev/pocket-native-rgds && mkdir -p bin/aarch64 && cp target/aarch64-unknown-linux-gnu/release/pocket-native bin/aarch64/
RECOMP_TARGET=aarch64-linux-gnu CC=$(which zig) RECOMP_A64=1 RECOMP_CFLAGS=-DRECOMP_FASTMEM \
  target/release/3dsrecomp kit game.cci out --kit . --work work --precache --game-only
```

Mario Kart 7 took 3 minutes on the M-series Mac (85 C files, 285 MiB). zig's objcopy does not build on macOS, so the
kit's strip step fails and the `title.so` stays unstripped (68 MB for MK7): harmless. The work folder needs about
twice the game's size; delete `work/` and the kit's `game.3ds` copy afterwards.
