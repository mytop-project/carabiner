"""Retain signed Rainbow Workspace packages through normal atomic Pages updates."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import sys
from urllib.error import HTTPError
from urllib.request import urlopen

BASE = "https://mytop-project.github.io/carabiner/apk/"
PREFIX = "unstable/snapshots/rainbow-workspace/"
INDEX = PREFIX + "index.json"
KEY = "onii-rainbow.rsa.pub"
MANIFEST = "rainbow-workspace-provenance.json"
ARCHES = ("aarch64", "x86_64")
SHA = re.compile(r"[0-9a-f]{40}")
VERSION = re.compile(r"[0-9]+\.[0-9]+\.[0-9]+-r[0-9]+")
DIGEST = re.compile(r"[0-9a-f]{64}")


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
        raise ValueError(f"Missing signed Rainbow Workspace snapshot member: {path}")
    return data


def entry_id(manifest):
    source, version, arch = (manifest[key] for key in ("source", "version", "arch"))
    if not SHA.fullmatch(source) or not VERSION.fullmatch(version) or arch not in ARCHES:
        raise ValueError("Invalid Rainbow Workspace source, version or architecture")
    return f"{source}/{version}/{arch}"


def snapshot(read, prefix, key_path, expected_arch, expected_id=None):
    manifest_bytes = required(read, prefix + MANIFEST)
    manifest = json.loads(manifest_bytes)
    if set(manifest) != {"source", "version", "arch", "packages", "keySha256"}:
        raise ValueError("Invalid Rainbow Workspace provenance fields")
    identity = entry_id(manifest)
    if manifest["arch"] != expected_arch or (expected_id and identity != expected_id):
        raise ValueError("Wrong Rainbow Workspace snapshot identity")
    key = required(read, key_path)
    if sha(key) != manifest["keySha256"]:
        raise ValueError("Wrong Rainbow Workspace signing key")
    version = manifest["version"]
    names = {f"onii-rainbow-workspace-{version}.apk", f"onii-rainbow-workspace-dev-{version}.apk"}
    if set(manifest["packages"]) != names:
        raise ValueError("Missing or unexpected Rainbow Workspace packages")
    files = {MANIFEST: manifest_bytes, KEY: key}
    for name, digest in manifest["packages"].items():
        value = required(read, prefix + name)
        if not DIGEST.fullmatch(digest) or sha(value) != digest:
            raise ValueError("Rainbow Workspace package digest mismatch")
        files[name] = value
    return identity, files


def preserve(site, read=public):
    apk = site / "apk"
    local = lambda path: (apk / path).read_bytes() if (apk / path).is_file() else None
    entries = {}
    old_index = read(INDEX)
    if old_index is not None:
        identities = json.loads(old_index)
        if not isinstance(identities, list) or any(not isinstance(x, str) for x in identities) or len(identities) != len(set(identities)):
            raise ValueError("Invalid Rainbow Workspace snapshot index")
        for identity in identities:
            parts = identity.split("/")
            if len(parts) != 3 or not SHA.fullmatch(parts[0]) or not VERSION.fullmatch(parts[1]) or parts[2] not in ARCHES:
                raise ValueError("Invalid Rainbow Workspace snapshot index entry")
            prefix = PREFIX + identity + "/"
            _, entries[identity] = snapshot(read, prefix, prefix + KEY, parts[2], identity)
    # A failed edge lane retains its prior complete signed index; retain all previously published immutable packages even if
    # the old lane predates this feature. Each successful new lane contributes its native-qualified package version.
    for arch in ARCHES:
        prefix = f"unstable/vedge/{arch}/"
        if local(prefix + MANIFEST) is None:
            continue
        identity, files = snapshot(local, prefix, KEY, arch)
        if identity in entries and entries[identity] != files:
            raise ValueError("Immutable Rainbow Workspace package snapshot changed")
        entries[identity] = files
    # A new qualified dependency can be staged as an immutable snapshot without replacing the
    # actively indexed Workspace/Lilac versions. The native lane has signed and installed it.
    staged = apk / "unstable/workspace-next"
    if staged.exists():
        next_version = None
        for arch in ARCHES:
            prefix = f"unstable/workspace-next/{arch}/"
            identity, files = snapshot(local, prefix, KEY, arch)
            version = identity.rsplit("/", 1)[0]
            if next_version is not None and version != next_version:
                raise ValueError("Staged Workspace architectures disagree on source/version")
            next_version = version
            if identity in entries and entries[identity] != files:
                raise ValueError("Immutable Rainbow Workspace package snapshot changed")
            entries[identity] = files
        shutil.rmtree(staged)
    for identity, files in entries.items():
        for name, content in files.items():
            path = apk / PREFIX / identity / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
    index = apk / INDEX
    index.parent.mkdir(parents=True, exist_ok=True)
    index.write_text(json.dumps(sorted(entries)) + "\n")
    print(f"Preserved {len(entries)} immutable signed Rainbow Workspace package snapshots")


def fetch_published(source, version, arch, manifest_digest, destination, read=public):
    if not SHA.fullmatch(source) or not VERSION.fullmatch(version) or arch not in ARCHES:
        raise ValueError("Invalid requested Rainbow Workspace source, version or architecture")
    identity = f"{source}/{version}/{arch}"
    prefix = PREFIX + identity + "/"
    _, files = snapshot(read, prefix, prefix + KEY, arch, identity)
    if sha(files[MANIFEST]) != manifest_digest:
        raise ValueError("Published Rainbow Workspace manifest digest differs from pin")
    if files[KEY] != Path(__file__).with_name(KEY).read_bytes():
        raise ValueError("Published Rainbow Workspace signing key changed")
    destination.mkdir(parents=True, exist_ok=True)
    for name, content in files.items():
        if name == MANIFEST:
            continue
        (destination / name).write_bytes(content)
    print(f"Fetched immutable signed Rainbow Workspace {identity}")


if __name__ == "__main__":
    if sys.argv[1] == "fetch":
        fetch_published(*sys.argv[2:6], Path(sys.argv[6]))
    else:
        preserve(Path(sys.argv[1]))
