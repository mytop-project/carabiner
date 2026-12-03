#!/usr/bin/python3
"""Convert a stock Plasma kscreen-doctor --json snapshot into Lavender settings."""

import argparse
import json
import os
from pathlib import Path
import re
import sys
import tempfile


ROTATION = {1: 0, 2: 90, 4: 180, 8: 270}


def connector_name(output):
    name = output["name"]
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,62}", name):
        raise ValueError("Unsupported connector name")
    return name


def setting(output):
    name = connector_name(output)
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
    priority = output["priority"]
    if type(priority) is not int or not 0 <= priority <= 32768:
        raise ValueError(f"Invalid output priority for {name}")
    order = f" priority={priority}" if priority else ""
    return f"{name} {x} {y} scale={scale:.8f} rotation={rotation} mode={width}x{height}@{rate}{order}"


def convert(snapshot):
    outputs = snapshot["outputs"]
    if any(type(row.get("connected")) is not bool for row in outputs):
        raise ValueError("Expected a boolean connection state for each display")
    connected = [row for row in outputs if row["connected"]]
    if len({connector_name(row) for row in connected}) != len(connected):
        raise ValueError("Expected unique names for the connected displays")
    if any(type(row.get("enabled")) is not bool for row in connected):
        raise ValueError("Expected a boolean enabled state for each connected display")
    active = [row for row in connected if row["enabled"]]
    if not active:
        raise ValueError("Expected at least one active display")
    if any(row.get("replicationSource", 0) or row.get("clones") for row in active):
        raise ValueError("Lavender cannot preserve mirrored displays")
    settings = [
        setting(row) if row["enabled"] else f"{connector_name(row)} disabled"
        for row in connected
    ]
    # Some snapshots report coincident displays without explicit clone metadata.
    origins = {(row["pos"]["x"], row["pos"]["y"]) for row in active}
    if len(origins) != len(active):
        raise ValueError("Lavender cannot preserve displays with the same origin")
    primary = [row["name"] for row in active if row["priority"] == 1]
    if len(primary) != 1:
        raise ValueError("Expected exactly one primary display")
    return "\n".join(settings), primary[0]


def install_new(layout):
    base = Path(os.environ.get("XDG_CONFIG_HOME", ""))
    if not base.is_absolute():
        base = Path.home() / ".config"
    directory = base / "mytop"
    override = directory / "primary-output"
    if os.path.lexists(override):
        raise ValueError(f"An existing primary display override was kept at {override}")
    directory.mkdir(mode=0o700, parents=True, exist_ok=True)
    target = directory / "output-layout"
    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=directory) as staged:
        staged.write(layout + "\n")
        staged.flush()
        # Publish the complete file without replacing an existing layout.
        os.link(staged.name, target)
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("part", choices=("output-layout", "primary-output", "install-new"))
    args = parser.parse_args()
    try:
        layout, primary = convert(json.load(sys.stdin))
        if args.part == "install-new":
            print(f"Saved the Lavender layout to {install_new(layout)}")
        else:
            print(layout if args.part == "output-layout" else primary)
    except FileExistsError as error:
        parser.exit(1, f"Kept the existing Lavender layout: {error.filename2 or error.filename}\n")
    except (KeyError, TypeError, ValueError, OverflowError, OSError) as error:
        parser.exit(1, f"Could not prepare Lavender display settings: {error}\n")


if __name__ == "__main__":
    main()
