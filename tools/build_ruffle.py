#!/usr/bin/env python3
"""Build the Flash core (play/ruffle, Ruffle behind libretro) for the RG DS on this machine.

    python3 tools/build_ruffle.py           build/ruffle/ruffle_libretro.so (aarch64, glibc 2.17, Cortex-A55)
    python3 tools/build_ruffle.py --host    the same for this computer (a Mac's .dylib), for play-shot
    python3 tools/build_ruffle.py --headless  also build/ruffle/flash-headless (examples/headless.rs): a game run with
                                            no screen, to time it or catch a crash on the handheld

    python3 tools/build_ruffle.py --no-pgo  without the profile of play/ruffle/pgo (README.md there: 7% in HappyWheels)
    python3 tools/build_ruffle.py --source  only the patched Ruffle source (for a plain `cargo build` in play/ruffle)

Ruffle itself is built from .cache/ruffle-src: its release tag cloned once, with play/ruffle/patches/*.patch applied
(play/ruffle/Cargo.toml's [patch] section points there). A changed patch is applied to a clean tree at the next build.

Cargo cross-compiles with zig as the linker, as tools/build.py builds the launcher, so neither Buildroot's Rust (too
old for Ruffle 0.8.0) nor the build VM's disk is needed: os/buildroot/package/libretro-ruffle installs the result.
The Rust version is play/ruffle/rust-toolchain.toml's (rustup installs it and the aarch64 target when missing).
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
CRATE = ROOT / "play/ruffle"
OUT = ROOT / "build/ruffle"
TARGET_DIR = ROOT / ".cache/ruffle-target"
TARGET = "aarch64-unknown-linux-gnu"
ZIG_TARGET = "aarch64-linux-gnu.2.17"

# Ruffle's release, the tag play/ruffle/Cargo.toml names too: bump them together.
RUFFLE_URL = "https://github.com/ruffle-rs/ruffle"
RUFFLE_TAG = "v0.8.0"
SOURCE = ROOT / ".cache/ruffle-src"
PATCHES = CRATE / "patches"
PROFILE = CRATE / "pgo/flash.profdata"


def ruffle_source():
    """Ruffle at its tag with play/ruffle/patches applied, where play/ruffle/Cargo.toml's [patch] looks for it."""
    patches = sorted(PATCHES.glob("*.patch"))
    want = hashlib.sha256(RUFFLE_TAG.encode() + b"".join(p.name.encode() + p.read_bytes() for p in patches)).hexdigest()
    stamp = SOURCE / ".rgds-patches"
    if stamp.is_file() and stamp.read_text().strip() == want:
        return
    git = ["git", "-c", "advice.detachedHead=false"]
    if not (SOURCE / ".git").exists():
        SOURCE.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(
            [*git, "clone", "--quiet", "--depth", "1", "--branch", RUFFLE_TAG, RUFFLE_URL,
             str(SOURCE)], check=True
        )
    else:
        if subprocess.run(
            [*git, "rev-parse", "--verify", "--quiet", f"refs/tags/{RUFFLE_TAG}"], cwd=SOURCE, capture_output=True
        ).returncode:
            subprocess.run(
                [*git, "fetch", "--quiet", "--depth", "1", "origin", f"refs/tags/{RUFFLE_TAG}:refs/tags/{RUFFLE_TAG}"],
                cwd=SOURCE,
                check=True
            )
        subprocess.run([*git, "checkout", "--quiet", "--force", RUFFLE_TAG], cwd=SOURCE, check=True)
        subprocess.run([*git, "clean", "--quiet", "-fd"], cwd=SOURCE, check=True)
    for patch in patches:
        subprocess.run([*git, "apply", "--whitespace=nowarn", str(patch)], cwd=SOURCE, check=True)
    stamp.write_text(want + "\n")
    print(f"Ruffle {RUFFLE_TAG} with {len(patches)} patch(es) in {SOURCE.relative_to(ROOT)}")


def toolchain():
    for line in (CRATE / "rust-toolchain.toml").read_text().splitlines():
        if line.strip().startswith("channel"):
            return line.split("=", 1)[1].strip().strip('"')
    raise SystemExit("play/ruffle/rust-toolchain.toml names no channel")


def linker_wrapper():
    """zig cc as Cargo's linker: Rust's arguments for a GNU target, with the ones zig's driver refuses dropped."""
    wrapper = ROOT / ".cache/ruffle-zig-cc"
    wrapper.parent.mkdir(parents=True, exist_ok=True)
    wrapper.write_text(
        "#!/bin/sh\n"
        "# Written by tools/build_ruffle.py\n"
        "args=''; u=''\n"
        "for a in \"$@\"; do\n"
        "  # -u SYMBOL (PGO's profiler runtime) as one -Wl argument: zig's driver takes the symbol for a file.\n"
        "  if [ -n \"$u\" ]; then args=\"$args -Wl,-u,$a\"; u=''; continue; fi\n"
        "  [ \"$a\" = -u ] && { u=1; continue; }\n"
        "  case \"$a\" in\n"
        "    --target=*|-lgcc_s|-Wl,--as-needed|-Wl,-Bdynamic|-Wl,-Bstatic|-Wl,--fix-cortex-a53-843419|-Wl,--no-undefined-version) ;;\n"
        "    *) args=\"$args '$(printf %s \"$a\" | sed \"s/'/'\\\\\\\\''/g\")'\" ;;\n"
        "  esac\n"
        "done\n"
        f"eval exec zig cc -target {ZIG_TARGET} -mcpu=cortex_a55 -lunwind $args\n"
    )
    wrapper.chmod(wrapper.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    return wrapper


def c_wrappers():
    """zig as the C compiler and archiver for crates that build C (mimalloc), aimed at the handheld's cores."""
    cc, ar = ROOT / ".cache/ruffle-zig-c", ROOT / ".cache/ruffle-zig-ar"
    # The cc crate passes Rust's --target, which zig's driver refuses: dropped, zig's own -target stands.
    cc.write_text(
        "#!/bin/sh\n# Written by tools/build_ruffle.py\n"
        "for a in \"$@\"; do shift; case \"$a\" in --target=*) ;; *) set -- \"$@\" \"$a\" ;; esac; done\n"
        f"exec zig cc -target {ZIG_TARGET} -mcpu=cortex_a55 \"$@\"\n"
    )
    ar.write_text("#!/bin/sh\n# Written by tools/build_ruffle.py\nexec zig ar \"$@\"\n")
    for w in (cc, ar):
        w.chmod(w.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    return cc, ar


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--host", action="store_true", help="build for this computer instead of the handheld")
    parser.add_argument("--headless", action="store_true", help="also build the headless runner")
    parser.add_argument("--source", action="store_true", help="only prepare the patched Ruffle source")
    parser.add_argument("--features", default="", help="Cargo features to build with, comma-separated")
    parser.add_argument(
        "--pgo-generate",
        metavar="DIR",
        help="instrumented build: a run on the handheld writes its profile into DIR there"
    )
    parser.add_argument("--pgo-use", metavar="PROFDATA", help="build optimised with a merged profile (.profdata)")
    parser.add_argument("--no-pgo", action="store_true", help="build without the profile in play/ruffle/pgo")
    args = parser.parse_args()
    # The profile kept with the crate (play/ruffle/pgo/README.md) unless told otherwise.
    if not (args.pgo_use or args.pgo_generate or args.no_pgo or args.host) and PROFILE.is_file():
        args.pgo_use = str(PROFILE)
    ruffle_source()
    if args.source:
        return 0
    channel = toolchain()
    env = os.environ.copy()
    env["CARGO_TARGET_DIR"] = str(TARGET_DIR)
    env["RUSTUP_TOOLCHAIN"] = channel
    if args.host:
        subprocess.run(["cargo", "build", "--release", "--lib"], cwd=CRATE, env=env, check=True)
        print(TARGET_DIR / "release")
        return 0
    if not shutil.which("zig"): raise SystemExit("zig is needed as the cross linker (brew install zig).")
    subprocess.run(["rustup", "target", "add", "--toolchain", channel, TARGET], check=True)
    env["ZIG_GLOBAL_CACHE_DIR"] = str(ROOT / ".cache/zig")
    env["ZIG_LOCAL_CACHE_DIR"] = str(ROOT / ".cache/zig-local")
    env["CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER"] = str(linker_wrapper())
    env["RUSTFLAGS"] = "-C target-cpu=cortex-a55"
    if args.pgo_generate:
        env["RUSTFLAGS"] += f" -C profile-generate={args.pgo_generate}"
    if args.pgo_use:
        env["RUSTFLAGS"] += f" -C profile-use={Path(args.pgo_use).resolve()} -C llvm-args=-no-pgo-warn-mismatch"
    cc, ar = c_wrappers()
    env["CC_aarch64_unknown_linux_gnu"] = str(cc)
    env["AR_aarch64_unknown_linux_gnu"] = str(ar)
    features = ["--features", args.features] if args.features else []
    subprocess.run(
        ["cargo", "build", "--release", "--lib", "--target", TARGET, *features], cwd=CRATE, env=env, check=True
    )
    if args.headless:
        subprocess.run(
            ["cargo", "build", "--release", "--example", "headless", "--target", TARGET, *features],
            cwd=CRATE,
            env=env,
            check=True
        )
        OUT.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(TARGET_DIR / TARGET / "release/examples/headless", OUT / "flash-headless")
        (OUT / "flash-headless").chmod(0o755)
    built = TARGET_DIR / TARGET / "release/libruffle_libretro.so"
    OUT.mkdir(parents=True, exist_ok=True)
    result = OUT / "ruffle_libretro.so"
    shutil.copyfile(built, result)
    digest = hashlib.sha256(result.read_bytes()).hexdigest()
    sources = sorted(p for p in CRATE.rglob("*") if p.is_file() and "target" not in p.parts)
    record = {
        "toolchain": channel,
        "target": TARGET,
        "linker": "zig cc -target " + ZIG_TARGET,
        "features": args.features,
        "pgo": Path(args.pgo_use).name if args.pgo_use else ("instrumented" if args.pgo_generate else None),
        "sha256": digest,
        "size": result.stat().st_size,
        "sources": {
            str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sources
        },
    }
    (OUT / "build.json").write_text(json.dumps(record, indent=2) + "\n")
    print("built %s (%.1f MB, sha256 %s)" % (result.relative_to(ROOT), result.stat().st_size / 1e6, digest[:12]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
