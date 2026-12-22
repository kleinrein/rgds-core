# Pocket Native for RG DS

To install compiled games, follow [Where builds go](../../docs/3DS.md#where-builds-go).
The steps below are for building the optional OS engine and the Mac recompiler.

## Build and stage

On macOS, install Git, Zig 0.13 and stable Rust through rustup. Run these once to add the Linux target
and the cross-compiler.

```sh
rustup target add aarch64-unknown-linux-gnu --toolchain stable
rustup run stable cargo install cargo-zigbuild --locked
```

From the RG DS repository root, run both commands before [building the OS image](../../docs/OS.md#build-and-push).

```sh
tools/pocket_native/build.sh
python3 tools/pocket_native/stage_engine.py
```

The build pins [Pocket Native 0.7.1](https://github.com/whovian64/pocket-native/releases/tag/v0.7.1)
at `9753379`. It applies [the frontend patch](frontend.patch) and adds [the RG DS menu bridge](rgds.rs)
for Home, pause, captures and quit. The engine targets ARM64 Linux with glibc 2.28 and uses the handheld’s
system graphics drivers.

| Output | Path from the repository root |
| --- | --- |
| Upstream checkout | `build/pocket-native-0.7.1/` |
| Mac recompiler | `build/pocket-native-0.7.1/target/release/3dsrecomp` |
| Stripped ARM64 engine | `build/pocket-native-0.7.1/target/aarch64-unknown-linux-gnu/release/pocket-native` |
| OS image input | `build/engines/pocket-native/` |

Set `NO_RECOMP=1` to skip the Mac recompiler. To use an existing checkout, export `PN` as its absolute
path for both commands. It must be at the pinned commit. The build stops if an existing `rgds.rs` differs
from the local bridge.

Staging copies the engine, `power.sh`, title profiles and licences. It leaves out games, compiled game code,
shader lists and code overrides. The OS builder checks each file against the SHA-256 hashes in `engine.json`
before copying the engine into `/usr/share/rgds/engines/pocket-native`. A development copy in
`/data/rgds/engines/pocket-native` takes priority on the handheld.

## Compile one game on a Mac

For a local test, replace the sample path with an absolute path to your own decrypted dump.
Run this from the repository root after building the recompiler.

```sh
cd build/pocket-native-0.7.1
RECOMP_TARGET=aarch64-linux-gnu CC="$(command -v zig)" RECOMP_A64=1 RECOMP_CFLAGS=-DRECOMP_FASTMEM \
  target/release/3dsrecomp kit "/path/to/game.cci" out --kit . --work work --precache --game-only
```

Allow roughly twice the ROM size for the work directory. The kit writes `out/Pocket Native/`.
[Copy the output to the 3DS shelf](../../docs/3DS.md#where-builds-go). Keep game files out of the OS staging directory.

## Verify an update

For a new release, update the tag and commit in `build.sh` and the default checkout path in both scripts.
Check the frontend patch against the new game loop and compare upstream’s `recompiler/abi/src/folders.rs`
and `scripts/device/run.sh` with the RG DS launch plans.

Run the host checks from the repository root.

```sh
python3 -m unittest discover -s tests -p test_pocket_native.py
python3 -m unittest discover -s tests -p test_rgds_run_plan.py -k three_ds
```

The first suite checks shelf discovery, duplicate handling, saves and staging. The second compares the C++
and Python launch plans. On each handheld model, test a full kit and a separate ROM with a build beside it.
Check both panels, touch, controls, the shared menu, captures, quit and reopening an in-game save.
