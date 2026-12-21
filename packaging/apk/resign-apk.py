#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Re-sign an apk (v2: signature, control and data streams, each gzip) with another key.

abuild-sign is made for index files and signs the whole file, which is not what a package signature is: apk checks
the signature against the compressed control stream only. This replaces the leading signature stream with a new
one (RSA with SHA-256, entry .SIGN.RSA256.<key name>) made over the unchanged control stream, and leaves the control
and data streams byte for byte as built.

usage: resign-apk.py in.apk out.apk private-key.rsa public-key-name
"""
import gzip
import io
import subprocess
import sys
import tarfile
import zlib


def streams(data):
    rest = data
    while rest:
        d = zlib.decompressobj(31)
        out = d.decompress(rest) + d.flush()
        used = len(rest) - len(d.unused_data)
        if used <= 0:
            raise SystemExit("not a gzip stream sequence")
        yield rest[:used], out
        rest = d.unused_data


def is_signature(tar_bytes):
    names = [m.name for m in tarfile.open(fileobj=io.BytesIO(tar_bytes), mode="r:")]
    return bool(names) and all(n.startswith(".SIGN.") for n in names)


def signature_stream(signature, key_name):
    info = tarfile.TarInfo(".SIGN.RSA256." + key_name)
    info.size = len(signature)
    info.mode = 0o644
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    info.mtime = 0
    # One header and the data padded to a block, with no end-of-archive blocks, as abuild-tar --cut writes it.
    body = info.tobuf(format=tarfile.USTAR_FORMAT) + signature + b"\0" * (-len(signature) % 512)
    return gzip.compress(body, compresslevel=9, mtime=0)


def main():
    src, dst, key, key_name = sys.argv[1:5]
    kept = []
    for raw, tar_bytes in streams(open(src, "rb").read()):
        if not kept and is_signature(tar_bytes):
            continue  # only the leading stream can be a signature
        kept.append(raw)
    if len(kept) != 2:
        raise SystemExit(f"{src}: expected control and data streams after removing the signature, found {len(kept)}")
    signature = subprocess.run(["openssl", "dgst", "-sha256", "-sign", key], input=kept[0], capture_output=True, check=True).stdout
    open(dst, "wb").write(signature_stream(signature, key_name) + b"".join(kept))


main()
