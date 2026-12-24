#!/usr/bin/env python3
"""summarize.py RESULTS_DIR REPORT_DIR

RESULTS_DIR holds one isotovideo working directory per desktop (kde/, lavender/). Writes REPORT_DIR/report.md
(also printed) with: module results, the checks table side by side, every Settings module side by side
(still running? drew anything?), and the inventory differences (what KDE's session offers that Lavender's
does not, and the other way). Copies the screenshots it refers to into REPORT_DIR/screens/.
"""
import json
import shutil
import sys
import tarfile
from pathlib import Path

try:
    from PIL import Image, ImageChops
except ImportError:  # the report still works, only without the "drew" column
    Image = None

DESKTOPS = ("kde", "lavender")
LABEL = {"kde": "KDE Plasma", "lavender": "Lavender"}


def load_run(run: Path):
    data = {"modules": {}, "details": {}, "rows": [], "inventory": {}, "settings_logs": {}}
    tr = run / "testresults"
    for f in sorted(tr.glob("result-*.json")):
        name = f.stem[len("result-"):]
        try:
            j = json.loads(f.read_text())
        except (OSError, ValueError):
            continue
        data["modules"][name] = j.get("result", "unknown")
        data["details"][name] = j.get("details", [])
    for tgz in sorted((run / "ulogs").glob("*oqa-*.tar.gz")):
        dest = run / "guest"
        dest.mkdir(exist_ok=True)
        with tarfile.open(tgz) as t:
            t.extractall(dest, filter="data")
        base = dest / "oqa"
        rows = base / "results.tsv"
        if rows.exists():
            for line in rows.read_text(errors="replace").splitlines():
                parts = line.split("\t")
                if len(parts) >= 3:
                    data["rows"].append(parts + [""] * (4 - len(parts)))
        inv = base / "inventory"
        if inv.is_dir():
            for f in inv.glob("*.txt"):
                data["inventory"][f.name] = [l.strip() for l in f.read_text(errors="replace").splitlines() if l.strip()]
        for f in (base / "settings").glob("*.log") if (base / "settings").is_dir() else []:
            data["settings_logs"][f.stem] = f.read_text(errors="replace")
    return data


def changed_fraction(a: Path, b: Path):
    if Image is None or not a.exists() or not b.exists():
        return None
    ia, ib = Image.open(a).convert("RGB"), Image.open(b).convert("RGB")
    if ia.size != ib.size:
        return 1.0
    diff = ImageChops.difference(ia, ib).convert("L").point(lambda v: 255 if v > 24 else 0)
    hist = diff.histogram()
    return hist[255] / (ia.size[0] * ia.size[1])


def settings_pages(run: Path, details):
    """Map module id -> (screenshot path, changed fraction against the baseline)."""
    shots = {}
    last_png = None
    baseline = None
    for d in details:
        if d.get("screenshot"):
            last_png = run / "testresults" / d["screenshot"]
            continue
        title = d.get("title", "")
        if title == "baseline":
            baseline = last_png
        elif title.startswith("kcm:") and last_png is not None:
            shots[title[4:]] = last_png
    return {k: (p, changed_fraction(baseline, p) if baseline else None) for k, p in shots.items()}


def main():
    results, report = Path(sys.argv[1]), Path(sys.argv[2])
    (report / "screens").mkdir(parents=True, exist_ok=True)
    runs = {d: load_run(results / d) for d in DESKTOPS if (results / d).is_dir()}
    out = []
    w = out.append
    w("# openQA: Lavender compared with KDE Plasma on the same Fedora 45 install\n")
    for d, r in runs.items():
        img = results / d / "guest" / "oqa" / "session.txt"
        w(f"- **{LABEL[d]}:** modules " + ", ".join(f"{m} {res}" for m, res in r["modules"].items()))
    w("")

    # Checks side by side.
    checks = {}
    for d, r in runs.items():
        for desk, check, res, detail in (row[:4] for row in r["rows"]):
            if check.startswith("settings:"):
                continue
            checks.setdefault(check, {})[d] = (res, detail)
    w("## Session checks\n")
    w("| Check | KDE Plasma | Lavender |")
    w("|---|---|---|")
    for check, per in checks.items():
        cells = []
        for d in DESKTOPS:
            res, detail = per.get(d, ("not run", ""))
            cells.append(f"{res}" + (f" ({detail})" if detail else ""))
        w(f"| {check} | {cells[0]} | {cells[1]} |")
    w("")

    # Settings walk.
    pages = {d: settings_pages(results / d, r["details"].get("settings_walk", [])) for d, r in runs.items()}
    status = {d: {row[1][9:]: row[2] for row in r["rows"] if row[1].startswith("settings:")} for d, r in runs.items()}
    all_kcms = sorted(set().union(*[set(s) for s in status.values()]) if status else set())
    gaps = []
    if all_kcms:
        w("## Settings modules, opened one by one\n")
        w("\"Drew\" means the screen changed visibly from the desktop before the walk (more than 3% of pixels).\n")
        w("| Module | KDE Plasma | Lavender | Gap? |")
        w("|---|---|---|---|")
        for k in all_kcms:
            cells = []
            ok = {}
            for d in DESKTOPS:
                st = status.get(d, {}).get(k, "not run")
                shot, frac = pages.get(d, {}).get(k, (None, None))
                drew = None if frac is None else frac > 0.03
                ok[d] = st == "running" and drew is not False
                if shot is not None and shot.exists():
                    name = f"{d}-{k}.png"
                    shutil.copy(shot, report / "screens" / name)
                    cell = f"{st}, {'drew' if drew else 'nothing drawn' if drew is False else 'not measured'} ([shot](screens/{name}))"
                else:
                    cell = st
                cells.append(cell)
            gap = "yes" if ok.get("kde") and not ok.get("lavender") else ""
            if gap:
                gaps.append(k)
            w(f"| {k} | {cells[0]} | {cells[1]} | {gap} |")
        w("")
        w(f"**Settings modules that work on KDE and not on Lavender ({len(gaps)}):** " + (", ".join(gaps) or "none"))
        w("")

    # Launch feedback: did the area next to the pointer change while the app started?
    w("## Launch feedback (bouncing icon by the pointer)\n")
    w("Pointer at 400,300. Share of pixels changed in the 64x64 area right of and below the pointer, compared with the screen before launching. Rows starting `probe-` launch an app that never opens a window, so a change there is the startup feedback alone (it should go after the 5 s timeout).\n")
    w("| Frame | KDE Plasma | Lavender |")
    w("|---|---|---|")
    frames = {}
    for d, r in runs.items():
        shots = {}
        last_png = None
        for det in r["details"].get("launch_feedback", []):
            if det.get("screenshot"):
                last_png = results / d / "testresults" / det["screenshot"]
            elif det.get("title", "").startswith("pointer:") and last_png is not None:
                shots[det["title"][8:]] = last_png
        frames[d] = shots
    names = []
    for d in DESKTOPS:
        for n in frames.get(d, {}):
            if n not in names:
                names.append(n)
    for n in names:
        cells = []
        for d in DESKTOPS:
            shot = frames.get(d, {}).get(n)
            before = frames.get(d, {}).get("probe-before" if n.startswith("probe-") else "before")
            if shot is None:
                cells.append("not taken")
                continue
            name = f"{d}-launch-{n}.png"
            shutil.copy(shot, report / "screens" / name)
            frac = None
            if Image is not None and before is not None and n not in ("before", "probe-before"):
                box = (400 + 8, 300 + 8, 400 + 72, 300 + 72)
                a = Image.open(before).convert("RGB").crop(box)
                b = Image.open(shot).convert("RGB").crop(box)
                diff = ImageChops.difference(a, b).convert("L").point(lambda v: 255 if v > 24 else 0)
                frac = diff.histogram()[255] / (64 * 64)
            cells.append((f"{frac:.0%} changed" if frac is not None else "") + f" ([shot](screens/{name}))")
        w(f"| {n} | {cells[0]} | {cells[1]} |")
    w("")

    # Inventory.
    if all(d in runs for d in DESKTOPS):
        w("## What each session offers (inventory diff)\n")
        names = sorted(set(runs["kde"]["inventory"]) | set(runs["lavender"]["inventory"]))
        for f in names:
            if f in ("wayland-info.txt", "user-manager-environment.txt", "session-warnings.txt"):
                continue
            a = set(runs["kde"]["inventory"].get(f, []))
            b = set(runs["lavender"]["inventory"].get(f, []))
            if f == "wayland-globals.txt":
                a = {x.split()[0] for x in a}
                b = {x.split()[0] for x in b}
            ko, lo = sorted(a - b), sorted(b - a)
            w(f"### {f[:-4]}: {len(a)} on KDE, {len(b)} on Lavender, {len(a & b)} on both\n")
            w(f"- **KDE only ({len(ko)}):** " + (", ".join(f"`{x}`" for x in ko) or "none"))
            w(f"- **Lavender only ({len(lo)}):** " + (", ".join(f"`{x}`" for x in lo) or "none"))
            w("")
    text = "\n".join(out) + "\n"
    (report / "report.md").write_text(text)
    gaps_file = report / "settings-gaps.txt"
    gaps_file.write_text("\n".join(gaps) + ("\n" if gaps else ""))
    print(text)


if __name__ == "__main__":
    main()
