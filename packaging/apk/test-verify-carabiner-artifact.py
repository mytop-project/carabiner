#!/usr/bin/env python3
"""Synthetic provenance regression tests; native APK verification is the existing CI's job."""
import hashlib
import importlib.util
from pathlib import Path
import tempfile
import unittest

SPEC = importlib.util.spec_from_file_location(
    "verify_carabiner", Path(__file__).with_name("verify-carabiner-artifact.py"))
MOD = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MOD)
SOURCE = "a" * 40


class VerifyArtifact(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.directory = Path(self.temp.name)
        self.addCleanup(self.temp.cleanup)

    def fixture(self, series="3.23"):
        files = {
            MOD.package_name(series): b"synthetic package",
            "APKINDEX.tar.gz": b"synthetic index",
            "SOURCE-COMMIT": SOURCE.encode() + b"\n",
            "SOURCE-SHA256SUMS": b"synthetic source hashes",
            "builder-key.rsa.pub": b"synthetic public key",
        }
        for name, content in files.items():
            (self.directory / name).write_bytes(content)
        self.write_manifest()
        return MOD.package_name(series)

    def write_manifest(self):
        content = "".join(
            f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.name}\n"
            for path in sorted(self.directory.iterdir())
            if path.name != "SHA256SUMS")
        (self.directory / "SHA256SUMS").write_text(content)

    def test_both_native_series_exact(self):
        for series, arch in (("3.23", "aarch64"), ("3.24", "x86_64")):
            with self.subTest(series=series):
                for child in self.directory.iterdir():
                    child.unlink()
                name = self.fixture(series)
                self.assertEqual(MOD.verify(self.directory, SOURCE, series, arch).name, name)

    def test_mismatch_in_source_even_with_valid_checksum(self):
        self.fixture()
        (self.directory / "SOURCE-COMMIT").write_text("b" * 40)
        self.write_manifest()
        with self.assertRaisesRegex(ValueError, "source commit"):
            MOD.verify(self.directory, SOURCE, "3.23", "aarch64")

    def test_changed_package_is_rejected(self):
        name = self.fixture()
        (self.directory / name).write_bytes(b"modified")
        with self.assertRaisesRegex(ValueError, "checksum mismatch"):
            MOD.verify(self.directory, SOURCE, "3.23", "aarch64")

    def test_incomplete_manifest_is_rejected(self):
        self.fixture()
        manifest = self.directory / "SHA256SUMS"
        manifest.write_text("\n".join(line for line in manifest.read_text().splitlines()
                                      if "APKINDEX" not in line))
        with self.assertRaisesRegex(ValueError, "incomplete"):
            MOD.verify(self.directory, SOURCE, "3.23", "aarch64")

    def test_extra_package_is_rejected(self):
        self.fixture()
        (self.directory / "wrong.apk").write_bytes(b"extra")
        self.write_manifest()
        with self.assertRaisesRegex(ValueError, "contents"):
            MOD.verify(self.directory, SOURCE, "3.23", "aarch64")


if __name__ == "__main__":
    unittest.main()
