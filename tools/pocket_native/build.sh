#!/bin/sh
# Builds Pocket Native (our fork, branch rgds) for the handheld on this Mac: aarch64 Linux through zig, glibc 2.28
# symbols so it runs on any of our images. Needs rustup's aarch64-unknown-linux-gnu target, zig 0.13 and
# cargo-zigbuild (cargo install cargo-zigbuild --locked). Leaves the engine in $PN/target/.../pocket-native and the
# recompiler for this Mac in $PN/target/release/3dsrecomp (for building a game with the kit by hand, see README).
set -e
PN=${PN:-$HOME/dev/pocket-native-rgds}
PN_REPO=${PN_REPO:-https://github.com/kleinrein/pocket-native-rgds}
PN_REF=${PN_REF:-rgds}
[ -d "$PN" ] || git clone -b "$PN_REF" "$PN_REPO" "$PN"
cd "$PN"
# the shipped engine: no debug information, symbols stripped (about a quarter of the size)
CARGO_PROFILE_RELEASE_DEBUG=0 CARGO_PROFILE_RELEASE_STRIP=symbols \
    cargo zigbuild --release --locked --target aarch64-unknown-linux-gnu.2.28 -p pocket-native
[ -n "$NO_RECOMP" ] || cargo build --release --locked -p recomp3ds --bin 3dsrecomp
echo "engine: $PN/target/aarch64-unknown-linux-gnu/release/pocket-native ($(git rev-parse --short HEAD))"
