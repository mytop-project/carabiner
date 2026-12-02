#!/usr/bin/python3
"""Convert a stock Plasma kscreen-doctor --json snapshot into Lavender settings."""

import argparse
import json
import re
import sys


ROTATION = {1: 0, 2: 90, 4: 180, 8: 270}


def setting(output):
    name = output["name"]
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,62}", name):
        raise ValueError("Unsupported connector name")
    x, y = (output["pos"][axis] for axis in ("x", "y"))
    if any(type(value) is not int or not -32768 <= value <= 32768 for value in (x, y)):
        raise ValueError(f"Invalid position for {name}")
    scale = output["scale"]
    if type(scale) not in (int, float) or not 1 <= scale <= 4:
        raise ValueError(f"Unsupported scale for {name}")
    rotation = ROTATION.get(output["rotation"])
    if rotation is None:
        raise ValueError(f"Unsupported rotation for {name}")
    matches = [mode for mode in output["modes"] if mode["id"] == output["currentModeId"]]
    if len(matches) != 1:
        raise ValueError(f"No unique current mode for {name}")
    mode = matches[0]
    width, height = (mode["size"][axis] for axis in ("width", "height"))
    rate = round(mode["refreshRate"] * 1000)
    if any(type(value) is not int or not 0 < value < 2**31 for value in (width, height, rate)):
        raise ValueError(f"Invalid current mode for {name}")
    return f"{name} {x} {y} scale={scale:.8f} rotation={rotation} mode={width}x{height}@{rate}"


def convert(snapshot):
    active = [row for row in snapshot["outputs"] if row["connected"] is True]
    if any(row.get("enabled", True) is not True for row in active):
        raise ValueError("Lavender cannot preserve connected but disabled displays")
    if any(row.get("replicationSource", 0) or row.get("clones") for row in active):
        raise ValueError("Lavender cannot preserve mirrored displays")
    if not active or len({row["name"] for row in active}) != len(active):
        raise ValueError("Expected unique names for the active displays")
    settings = [setting(row) for row in active]
    # Some snapshots report coincident displays without explicit clone metadata.
    origins = {(row["pos"]["x"], row["pos"]["y"]) for row in active}
    if len(origins) != len(active):
        raise ValueError("Lavender cannot preserve displays with the same origin")
    primary = [row["name"] for row in active if row["priority"] == 1]
    if len(primary) != 1:
        raise ValueError("Expected exactly one primary display")
    return "\n".join(settings), primary[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("part", choices=("output-layout", "primary-output"))
    args = parser.parse_args()
    try:
        layout, primary = convert(json.load(sys.stdin))
    except (KeyError, TypeError, ValueError, OverflowError) as error:
        parser.exit(1, f"Could not convert Plasma display settings: {error}\n")
    print(layout if args.part == "output-layout" else primary)


if __name__ == "__main__":
    main()
