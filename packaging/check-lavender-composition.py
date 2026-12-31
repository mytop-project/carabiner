#!/usr/bin/env python3
"""Validate actual combined Makefile installs and explicit current RPM ownership."""
from pathlib import Path
import subprocess
import sys
import tempfile

CARABINER = Path(__file__).resolve().parent.parent
LAVENDER = Path(sys.argv[1]).resolve()
SPEC = CARABINER / "packaging/mytop-desktop.spec"

def install(source, root, prefix, *args):
    subprocess.run(["make", "install", f"DESTDIR={root}", f"PREFIX={prefix}", *args],
                   cwd=source, check=True, stdout=subprocess.DEVNULL)

def files(root):
    return {p.relative_to(root) for p in root.rglob("*") if p.is_file() or p.is_symlink()}

def check(prefix, root):
    car = root / "car"
    lav = root / "lav"
    install(CARABINER / "session", car, prefix)
    install(LAVENDER, lav, prefix, f"LAVENDER_PREFIX={prefix}/lib/lavender")
    shared, own = files(car), files(lav)
    assert not shared & own, f"shared session paths have two owners: {shared & own}"
    session = lav / str(prefix).lstrip("/") / "share/mytop-session"
    launcher = car / str(prefix).lstrip("/") / "bin/mytop-session"
    desktop = lav / str(prefix).lstrip("/") / "share/wayland-sessions/mytop-native-lavender.desktop"
    helper = session / "mytop-lavender-user-scope"
    assert helper.is_file() and helper.stat().st_mode & 0o111, "missing executable user-scope helper"
    assert str(prefix / "share/mytop-session/mytop-lavender-shell") in launcher.read_text()
    assert str(prefix / "bin/mytop-session") in desktop.read_text()
    assert str(prefix / "lib/lavender/bin/lavender-shell") in desktop.read_text()
    block = SPEC.read_text().split("%files -n lavender-session\n", 1)[1].split("\n%files", 1)[0]
    macros = {"%{_datadir}": str(prefix / "share"), "%{_prefix}": str(prefix),
              "%{lavender_prefix}": str(prefix / "lib/lavender")}
    entries = []
    for line in block.splitlines():
        if not line.startswith(tuple(macros)):
            continue
        for macro, value in macros.items():
            line = line.replace(macro, value)
        entries.append(Path(line.lstrip("/")))
    for path in own:
        assert entries.count(path) == 1, f"missing/duplicate RPM ownership: {path}"
    print(f"PASS {prefix}: {len(shared)} shared + {len(own)} Lavender files, no overlapping files, explicit RPM ownership; session scope present")

with tempfile.TemporaryDirectory() as path:
    root = Path(path)
    check(Path("/usr"), root / "default")
    check(Path("/opt/rainbow-preview"), root / "alternate")
