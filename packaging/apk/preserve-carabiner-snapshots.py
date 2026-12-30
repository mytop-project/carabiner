"""Carry exact signed Carabiner source snapshots through the existing Pages publication."""
import hashlib
import json
from pathlib import Path
import re
import sys
from urllib.error import HTTPError
from urllib.request import urlopen

BASE = "https://mytop-project.github.io/carabiner/apk/"
INDEX = "unstable/snapshots/index.json"
KEY = "onii-rainbow.rsa.pub"
LANES = tuple((series, arch) for series in ("3.23", "3.24") for arch in ("aarch64", "x86_64"))
SHA = re.compile(r"[0-9a-f]{40}")
DIGEST = re.compile(r"[0-9a-f]{64}")
PACKAGE = re.compile(r"mytop-compositor-headless-[A-Za-z0-9._-]+\.apk")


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


def required(read, path):
    data = read(path)
    if data is None:
        raise ValueError(f"Missing previously published Carabiner snapshot member: {path}")
    return data


def snapshot(read, base, key_path, source=None):
    """An exact set of four published package lanes, with the actual historical signing key."""
    key = required(read, key_path)
    files = {KEY: key}
    for series, arch in LANES:
        lane = f"v{series}/{arch}/"
        manifest_bytes = required(read, base + lane + "carabiner-provenance.json")
        manifest = json.loads(manifest_bytes)
        expected = {"source", "series", "arch", "package", "packageSha256", "key", "keySha256"}
        if set(manifest) != expected or not SHA.fullmatch(manifest["source"]) or manifest["series"] != series or manifest["arch"] != arch:
            raise ValueError("Invalid Carabiner snapshot provenance")
        source = source or manifest["source"]
        if manifest["source"] != source or manifest["key"] != KEY or sha(key) != manifest["keySha256"]:
            raise ValueError("Mixed Carabiner source or signing key")
        package = manifest["package"]
        digest = manifest["packageSha256"]
        if not PACKAGE.fullmatch(package) or not DIGEST.fullmatch(digest):
            raise ValueError("Invalid Carabiner snapshot package name or digest")
        data = required(read, base + lane + package)
        if sha(data) != digest:
            raise ValueError("Carabiner snapshot package digest mismatch")
        files[lane + "carabiner-provenance.json"] = manifest_bytes
        files[lane + package] = data
    return source, files


def preserve(site, read=public):
    """Bootstrap the first archive from the exact current site; thereafter carry all immutable snapshots forward."""
    apk = site / "apk"
    local = lambda path: (apk / path).read_bytes() if (apk / path).is_file() else None
    new_source, new_files = snapshot(local, "unstable/", KEY)
    previous_index = read(INDEX)
    sources = {}
    if previous_index is None:
        # Migration from the existing single-current repository. The currently published four lanes are authoritative.
        old_source, old_files = snapshot(read, "unstable/", KEY)
        sources[old_source] = old_files
    else:
        index = json.loads(previous_index)
        if set(index) != {"format", "sources"} or index["format"] != 1 or not isinstance(index["sources"], list):
            raise ValueError("Invalid published Carabiner snapshot index")
        ids = index["sources"]
        if any(not isinstance(source, str) or not SHA.fullmatch(source) for source in ids) or len(ids) != len(set(ids)):
            raise ValueError("Invalid or repeated Carabiner source in published snapshot index")
        for source in ids:
            prefix = f"unstable/snapshots/{source}/"
            _, files = snapshot(read, prefix, prefix + KEY, source)
            sources[source] = files
    if new_source in sources and sources[new_source] != new_files:
        raise ValueError("Existing immutable Carabiner snapshot differs from the new build of the same source")
    sources[new_source] = new_files

    # No archive directories are staged until every required exact package has been validated.
    for source, files in sorted(sources.items()):
        root = apk / "unstable" / "snapshots" / source
        for name, data in files.items():
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    index = apk / INDEX
    index.write_text(json.dumps({"format": 1, "sources": sorted(sources)}, sort_keys=True) + "\n")
    print(f"Preserved {len(sources)} immutable signed Carabiner package source snapshots")


if __name__ == "__main__":
    preserve(Path(sys.argv[1]))
