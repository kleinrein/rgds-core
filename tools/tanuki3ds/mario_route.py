"""Write matched Tanuki and Peel input scripts for the original RG DS gameplay checks."""

import argparse
from pathlib import Path


def inputs(game):
    if game == "dkcr":
        # Start from the same slot at Jungle Hijinxs on both engines.
        for tick in range(300, 1800, 45):
            yield tick, "A", 9
        for tick in range(1800, 3060, 30):
            yield tick, "X", 12
        for tick in range(3060, 5040, 240):
            yield tick, "SR", 78
            yield tick + 80, "A", 38
            yield tick + 120, "SL", 78
            yield tick + 200, "A", 38
    elif game == "mk7":
        for tick in range(600, 2700, 45):
            yield tick, "A", 8
        yield 2700, "A", 4000
    elif game == "land":
        for tick in range(360, 1800, 36):
            yield tick, "A", 9
        for tick in range(1800, 3600, 180):
            yield tick, "SR", 66
            yield tick + 68, "A", 15
            yield tick + 90, "SL", 66
            yield tick + 158, "A", 15
    elif game == "nsmb2":
        for tick in range(360, 4630, 36):
            yield tick, "A", 9
        yield 4680, "SR", 110
        for tick in range(4810, 5400, 36):
            yield tick, "A", 9
        for tick in range(5400, 6900, 120):
            yield tick, "SR", 26
            yield tick + 28, "A", 21
            yield tick + 60, "SL", 26
            yield tick + 88, "A", 21
    else:
        raise ValueError(game)


def write_route(game, dest):
    dest.mkdir(parents=True)
    with (dest / "tanuki.keys").open("w") as tanuki, (dest / "peel.keys").open("w") as peel:
        for tick, key, duration in inputs(game):
            print(tick, key, file=tanuki)
            print(tick + duration, "-", file=tanuki)
            print(f"{tick}:{key}:{duration}", file=peel)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", choices=["nsmb2", "land", "mk7", "dkcr"])
    parser.add_argument("directory", type=Path, help="new directory for both input files")
    args = parser.parse_args()
    write_route(args.game, args.directory)
