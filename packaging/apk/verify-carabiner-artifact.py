#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the same-run native Carabiner package before the existing repo signer consumes it."""
import hashlib
from pathlib import Path
import re
import sys


def package_name(series: str) -> str:
    if series not in ("3.23", "3.24"):
        raise ValueError("unsupported Alpine series")
    profile = Path(__file__).parent / "headless"
    if series == "3.23":
        profile /= "v3.23"
    fields = dict(re.findall(r"^(pkgname|pkgver|pkgrel)=([^\s]+)$",
                             (profile / "APKBUILD").read_text(), re.M))
    return f"{fields['pkgname']}-{fields['pkgver']}-r{fields['pkgrel']}.apk"


def verify(directory: Path, source: str, series: str, arch: str) -> Path:
    if not re.fullmatch(r"[a-f0-9]{40}", source):
        raise ValueError("expected a full exact source commit")
    if arch not in ("aarch64", "x86_64"):
        raise ValueError("unsupported native architecture")
    name = package_name(series)
    files = {file.name: file for file in directory.iterdir()}
    if any(not file.is_file() or file.is_symlink() for file in files.values()):
        raise ValueError("unexpected artifact member")
    keys = {name for name in files if re.fullmatch(r"[A-Za-z0-9._-]+\.rsa\.pub", name)}
    if len(keys) != 1:
        raise ValueError("expected one qualification public key")
    expected = {name, "APKINDEX.tar.gz", "SOURCE-COMMIT", "SOURCE-SHA256SUMS", "SHA256SUMS"} | keys
    if set(files) != expected:
        raise ValueError("unexpected package artifact contents")
    manifest = {}
    for line in files["SHA256SUMS"].read_text().splitlines():
        match = re.fullmatch(r"([a-f0-9]{64}) [ *]([A-Za-z0-9._-]+)", line)
        if not match:
            raise ValueError("malformed artifact checksum")
        digest, member = match.groups()
        if member == "SHA256SUMS" or member not in expected or member in manifest:
            raise ValueError("unexpected or repeated checksum member")
        manifest[member] = digest
    if set(manifest) != expected - {"SHA256SUMS"}:
        raise ValueError("incomplete artifact checksums")
    for member, digest in manifest.items():
        if hashlib.sha256(files[member].read_bytes()).hexdigest() != digest:
            raise ValueError(f"artifact checksum mismatch: {member}")
    if files["SOURCE-COMMIT"].read_text().strip() != source:
        raise ValueError("qualification source commit differs from the publishing source")
    return files[name]


if __name__ == "__main__":
    if len(sys.argv) != 5:
        raise SystemExit("usage: verify-carabiner-artifact.py DIRECTORY SOURCE_SHA SERIES ARCH")
    try:
        package = verify(Path(sys.argv[1]), *sys.argv[2:])
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from error
    print(f"Verified exact native artifact: {package.name}")
