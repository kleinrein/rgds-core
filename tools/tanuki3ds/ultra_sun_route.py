"""Write identical A presses and Circle Pad sweeps for the Ultra Sun house route."""

from pathlib import Path
import argparse


def inputs():
    # Start each engine at a fresh boot with a copy of the same in-game save.
    for tick in range(540, 1900, 32):
        yield tick, "A", 7
    for tick in range(2100, 14000, 200):
        yield tick, "SL", 95
        yield tick + 100, "SR", 95


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="new directory for both input files")
    dest = parser.parse_args().directory
    dest.mkdir(parents=True)
    with (dest / "tanuki.keys").open("w") as tanuki, (dest / "peel.keys").open("w") as peel:
        for tick, key, duration in inputs():
            print(tick, key, file=tanuki)
            print(tick + duration, "-", file=tanuki)
            print(f"{tick}:{key}:{duration}", file=peel)


if __name__ == "__main__":
    main()
