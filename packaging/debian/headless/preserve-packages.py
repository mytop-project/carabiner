"""Publish immutable qualified raw Debian packages, not an APT repository."""
import hashlib
import json
from pathlib import Path
import re
import sys
from urllib.error import HTTPError
from urllib.request import urlopen

BASE = "https://mytop-project.github.io/carabiner/deb/"
INDEX = "unstable/snapshots/index.json"
ARCHES = ("amd64", "arm64")
SHA = re.compile(r"[0-9a-f]{40}")
VERSION = re.compile(r"0\.1\.0\+git[0-9]{14}\.[0-9a-f]{12}-1")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def public(path):
    try:
        with urlopen(BASE + path, timeout=60) as response:
            return response.read()
    except HTTPError as error:
        if error.code == 404:
            return None
        raise


def manifest(source, arch, version, package, digest):
    if not SHA.fullmatch(source) or arch not in ARCHES or not VERSION.fullmatch(version):
        raise ValueError("Invalid Debian source, version or architecture")
    if source[:12] not in version or package != f"mytop-compositor-headless_{version}_{arch}.deb":
        raise ValueError("Debian package does not match the exact source version and architecture")
    if not re.fullmatch(r"[0-9a-f]{64}", digest):
        raise ValueError("Invalid Debian package checksum")
    return {"source": source, "arch": arch, "version": version, "package": package, "packageSha256": digest}


def from_artifacts(directory, source):
    files = {}
    expected_version = None
    for arch in ARCHES:
        root = directory / f"carabiner-headless-debian13-{arch}"
        expected = {p.name for p in root.iterdir()}
        version = (root / "SOURCE-VERSION").read_text().strip()
        expected_version = expected_version or version
        if version != expected_version:
            raise ValueError("Different Debian versions across native architectures")
        package = f"mytop-compositor-headless_{version}_{arch}.deb"
        expected_names = {package, "SOURCE-COMMIT", "SOURCE-VERSION", "SOURCE-SHA256SUMS", "SHA256SUMS"}
        if expected != expected_names or (root / "SOURCE-COMMIT").read_text().strip() != source:
            raise ValueError("Wrong exact Debian native artifact members or source")
        checks = {}
        for line in (root / "SHA256SUMS").read_text().splitlines():
            digest, name = line.split(maxsplit=1)
            name = name.removeprefix("./")
            if name in checks or name not in expected_names - {"SHA256SUMS"}:
                raise ValueError("Unexpected Debian checksum manifest member")
            checks[name] = digest
        if set(checks) != expected_names - {"SHA256SUMS"}:
            raise ValueError("Incomplete Debian checksum manifest")
        for name, digest in checks.items():
            if sha((root / name).read_bytes()) != digest:
                raise ValueError("Debian native artifact checksum mismatch")
        info = manifest(source, arch, version, package, checks[package])
        files[f"{arch}/manifest.json"] = (json.dumps(info, sort_keys=True) + "\n").encode()
        files[f"{arch}/{package}"] = (root / package).read_bytes()
    return files


def prior(read, source):
    files = {}
    expected_version = None
    for arch in ARCHES:
        root = f"unstable/snapshots/{source}/{arch}/"
        raw = read(root + "manifest.json")
        if raw is None:
            raise ValueError("Missing prior Debian package manifest")
        m = json.loads(raw)
        expected_version = expected_version or m["version"]
        if m["version"] != expected_version:
            raise ValueError("Different prior Debian versions across native architectures")
        if m != manifest(source, arch, m["version"], m["package"], m["packageSha256"]):
            raise ValueError("Invalid prior Debian package manifest")
        data = read(root + m["package"])
        if data is None or sha(data) != m["packageSha256"]:
            raise ValueError("Missing or changed previously published Debian package")
        files[f"{arch}/manifest.json"] = raw
        files[f"{arch}/{m['package']}"] = data
    return files


def preserve(site, directory, source, result, read=public):
    snapshots = {}
    index = read(INDEX)
    if index is not None:
        parsed = json.loads(index)
        if set(parsed) != {"format", "sources"} or parsed["format"] != 1 or not isinstance(parsed["sources"], list):
            raise ValueError("Invalid published Debian package index")
        sources = parsed["sources"]
        if any(not isinstance(s, str) or not SHA.fullmatch(s) for s in sources) or len(sources) != len(set(sources)):
            raise ValueError("Invalid source list in published Debian index")
        snapshots = {s: prior(read, s) for s in sources}
    if result == "success":
        new = from_artifacts(directory, source)
        if source in snapshots and snapshots[source] != new:
            raise ValueError("Cannot rewrite prior immutable Debian package source")
        snapshots[source] = new
    elif result not in ("failure", "skipped", "cancelled"):
        raise ValueError("Invalid Debian native qualification result")
    if not snapshots:
        print("No qualified Debian package to publish; existing Alpine/RPM paths are independent")
        return
    root = site / "deb" / "unstable" / "snapshots"
    for source, files in snapshots.items():
        for name, data in files.items():
            path = root / source / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    (root / "index.json").write_text(json.dumps({"format": 1, "sources": sorted(snapshots)}, sort_keys=True) + "\n")
    print(f"Retained {len(snapshots)} immutable native Debian package source snapshot(s); no APT repository published")


if __name__ == "__main__":
    preserve(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3], sys.argv[4])
