#!/bin/sh
# Builds Pocket Native (upstream with our game menu) for the handheld on this Mac: aarch64 Linux through zig, glibc 2.28
# symbols so it runs on any of our images. Needs rustup's aarch64-unknown-linux-gnu target, zig 0.13 and
# cargo-zigbuild (cargo install cargo-zigbuild --locked). Leaves the engine in $PN/target/.../pocket-native and the
# recompiler for this Mac in $PN/target/release/3dsrecomp (for building a game with the kit by hand, see README).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
PN=${PN:-$HERE/../../build/pocket-native-0.7.1}
PN_REPO=${PN_REPO:-https://github.com/whovian64/pocket-native}
[ -d "$PN" ] || git clone --depth 1 --branch v0.7.1 "$PN_REPO" "$PN"
cd "$PN"
if [ "$(git rev-parse HEAD)" != 97533799075a574d0f211679e84a9bc06c582ed2 ]; then
    echo "Expected Pocket Native v0.7.1. Unset PN to use the managed checkout." >&2
    exit 1
fi
if ! git apply --reverse --check "$HERE/frontend.patch" 2>/dev/null; then
    git apply "$HERE/frontend.patch"
fi
if [ -e frontend/src/rgds.rs ]; then
    cmp "$HERE/rgds.rs" frontend/src/rgds.rs || exit 1
else
    cp "$HERE/rgds.rs" frontend/src/
fi
# Prefer rustup's stable toolchain when Homebrew also provides cargo.
[ ! -x "$HOME/.cargo/bin/rustup" ] || export PATH="$HOME/.cargo/bin:$PATH"
# the shipped engine: no debug information, symbols stripped (about a quarter of the size)
CARGO_PROFILE_RELEASE_DEBUG=0 CARGO_PROFILE_RELEASE_STRIP=symbols \
    cargo zigbuild --release --locked --target aarch64-unknown-linux-gnu.2.28 -p pocket-native
[ -n "$NO_RECOMP" ] || cargo build --release --locked -p recomp3ds --bin 3dsrecomp
echo "engine: $PN/target/aarch64-unknown-linux-gnu/release/pocket-native ($(git rev-parse --short HEAD))"
