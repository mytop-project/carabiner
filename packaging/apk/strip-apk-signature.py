#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Copy an apk (v2: concatenated gzip streams) without its signature stream.

abuild-sign adds a signature to an apk that already has one instead of replacing it, which leaves a package
that fails verification. Taking the old signature off first leaves the control and data streams byte for byte
as they were; the new signature is made over the same control stream.

usage: strip-apk-signature.py in.apk out.apk
"""
import io
import sys
import tarfile
import zlib


def streams(data):
    rest = data
    while rest:
        d = zlib.decompressobj(31)
        out = d.decompress(rest)
        out += d.flush()
        used = len(rest) - len(d.unused_data)
        if used <= 0:
            raise SystemExit("not a gzip stream sequence")
        yield rest[:used], out
        rest = d.unused_data


def is_signature(tar_bytes):
    names = [m.name for m in tarfile.open(fileobj=io.BytesIO(tar_bytes), mode="r:")]
    return bool(names) and all(n.startswith(".SIGN.") for n in names)


def main():
    src, dst = sys.argv[1], sys.argv[2]
    kept = []
    for raw, tar_bytes in streams(open(src, "rb").read()):
        if not kept and is_signature(tar_bytes):
            continue  # only the leading stream can be a signature
        kept.append(raw)
    if len(kept) != 2:
        raise SystemExit(f"{src}: expected control and data streams after removing the signature, found {len(kept)}")
    open(dst, "wb").write(b"".join(kept))


main()
