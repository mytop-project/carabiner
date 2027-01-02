#!/usr/bin/env python3
"""Moves the Pythia and Benzaiten pins in packaging/lavender-lockstep.env to their newest passing releases.

The owner, 2027-01-01: "Automate the pin". Carabiner's Fedora repository carries exact releases of Pythia (with the
shared library packages its rpm depends on) and Benzaiten; this finds a newer one, checks it the way the Fedora build
does (a pre-release whose notes name its commit, with the packages it needs), and rewrites the pins. The pins stay
exact: every file is still checked against its SHA-256 when the repository is built. A pin never moves backwards.

    packaging/follow-releases.py [--env FILE] [--dry-run]

Reads GitHub's API (GH_TOKEN or GITHUB_TOKEN when set). Prints one line per change and, in GitHub Actions, writes
changed=true|false and summary=<text> to GITHUB_OUTPUT. Exits 1 when a release could not be read.
"""

import argparse
import json
import os
import re
import sys
import urllib.request

API = "https://api.github.com/repos"
PYTHIA_TAG = re.compile(r"^v[0-9][0-9.]*-dev\.(\d+)$")
PYTHIA_RPM = "pythia-linux-x86_64.rpm"
PYTHIA_LIBRARY = re.compile(r"^libonii-[a-z]+-linux-x86_64\.rpm$")
BENZAITEN_TAG = re.compile(r"^unstable-[0-9a-f]{12}$")
# The browser, its core library and each engine; never devel, debuginfo or debugsource.
BENZAITEN_RPM = re.compile(r"^onii-benzaiten(-libs|-engine-[a-z0-9]+)?-[0-9][^/]*\.x86_64\.rpm$")
BENZAITEN_SKIP = re.compile(r"-(devel|debuginfo|debugsource)-")
SHA = re.compile(r"^[0-9a-f]{40}$")


def get(url):
    token = os.environ.get("GH_TOKEN") or os.environ.get("GITHUB_TOKEN")
    headers = {"Accept": "application/vnd.github+json", "User-Agent": "carabiner-follow-releases"}
    if token:
        headers["Authorization"] = f"Bearer {token}"
    with urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=30) as response:  # noqa: S310
        return json.load(response)


def releases(repo):
    return get(f"{API}/{repo}/releases?per_page=30")


def digest(asset):
    value = asset.get("digest") or ""
    return value[len("sha256:") :] if value.startswith("sha256:") and len(value) == 71 else None


def commit_of(release):
    """The full commit a release names in its notes and its target, or None."""
    target = release.get("target_commitish") or ""
    body = release.get("body") or ""
    return target if SHA.match(target) and target in body else None


def newest_pythia(items):
    """The newest usable Pythia pre-release as pins, or None."""
    best = None
    for release in items:
        match = PYTHIA_TAG.match(release.get("tag_name") or "")
        if not match or not release.get("prerelease") or release.get("draft"):
            continue
        commit = commit_of(release)
        assets = {a["name"]: digest(a) for a in release.get("assets", [])}
        libraries = sorted(name for name in assets if PYTHIA_LIBRARY.match(name))
        if not commit or not assets.get(PYTHIA_RPM) or not libraries or not all(assets[n] for n in libraries):
            continue
        build = int(match.group(1))
        if best is None or build > best[0]:
            best = (
                build,
                {
                    "PYTHIA_RELEASE_TAG": release["tag_name"],
                    "PYTHIA_SOURCE": commit,
                    "PYTHIA_RPM_SHA256": assets[PYTHIA_RPM],
                    "PYTHIA_LIBRARY_RPMS": " ".join(f"{n}={assets[n]}" for n in libraries),
                },
            )
    return best


def newest_benzaiten(items):
    """The newest usable Benzaiten unstable pre-release as (published time, pins), or None."""
    best = None
    for release in items:
        if not BENZAITEN_TAG.match(release.get("tag_name") or "") or not release.get("prerelease"):
            continue
        if release.get("draft"):
            continue
        commit = commit_of(release)
        rpms = {
            a["name"]: digest(a)
            for a in release.get("assets", [])
            if BENZAITEN_RPM.match(a["name"]) and not BENZAITEN_SKIP.search(a["name"])
        }
        names = sorted(rpms)
        main = [n for n in names if re.match(r"^onii-benzaiten-[0-9]", n)]
        libs = [n for n in names if n.startswith("onii-benzaiten-libs-")]
        engines = [n for n in names if n.startswith("onii-benzaiten-engine-")]
        if not commit or len(main) != 1 or len(libs) != 1 or not engines or not all(rpms.values()):
            continue
        published = release.get("published_at") or ""
        if best is None or published > best[0]:
            best = (
                published,
                {
                    "BENZAITEN_RELEASE_TAG": release["tag_name"],
                    "BENZAITEN_SOURCE": commit,
                    "BENZAITEN_RPMS": " ".join(f"{n}={rpms[n]}" for n in names),
                },
            )
    return best


def read_pins(text):
    pins = {}
    for line in text.splitlines():
        match = re.match(r'^([A-Z0-9_]+)=("?)(.*)\2$', line)
        if match:
            pins[match.group(1)] = match.group(3)
    return pins


def write_pins(text, new):
    for key, value in new.items():
        quoted = f'"{value}"' if " " in value else value
        line = re.compile(rf"^{key}=.*$", re.M)
        if line.search(text):
            text = line.sub(lambda _m, k=key, q=quoted: f"{k}={q}", text, count=1)
        else:
            raise SystemExit(f"follow-releases: no {key}= line to move")
    return text


def plan(text, pythia_items, benzaiten_items):
    """What moves: (new text, list of change lines)."""
    pins = read_pins(text)
    changes = {}
    lines = []
    found = newest_pythia(pythia_items)
    current = PYTHIA_TAG.match(pins.get("PYTHIA_RELEASE_TAG", ""))
    if found and (current is None or found[0] > int(current.group(1))):
        changes.update(found[1])
        lines.append(f"Pythia {pins.get('PYTHIA_RELEASE_TAG')} -> {found[1]['PYTHIA_RELEASE_TAG']}")
    found = newest_benzaiten(benzaiten_items)
    if found and found[1]["BENZAITEN_RELEASE_TAG"] != pins.get("BENZAITEN_RELEASE_TAG"):
        pinned = next((r for r in benzaiten_items if r.get("tag_name") == pins.get("BENZAITEN_RELEASE_TAG")), None)
        if pinned is None or found[0] > (pinned.get("published_at") or ""):
            changes.update(found[1])
            lines.append(f"Benzaiten {pins.get('BENZAITEN_RELEASE_TAG')} -> {found[1]['BENZAITEN_RELEASE_TAG']}")
    return (write_pins(text, changes) if changes else text), lines


def main():
    parser = argparse.ArgumentParser()
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    parser.add_argument("--env", default=os.path.join(root, "packaging", "lavender-lockstep.env"))
    parser.add_argument("--dry-run", action="store_true")
    args = parser.parse_args()
    with open(args.env, encoding="utf-8") as f:
        text = f.read()
    try:
        new, lines = plan(text, releases("mytop-project/pythia"), releases("mytop-project/benzaiten"))
    except OSError as e:
        print(f"follow-releases: could not read the releases: {e}", file=sys.stderr)
        return 1
    summary = "; ".join(lines) if lines else "no newer release"
    print(summary)
    if lines and not args.dry_run:
        with open(args.env, "w", encoding="utf-8") as f:
            f.write(new)
    out = os.environ.get("GITHUB_OUTPUT")
    if out:
        with open(out, "a", encoding="utf-8") as f:
            f.write(f"changed={'true' if lines else 'false'}\nsummary={summary}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
