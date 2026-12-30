import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location("snapshots", Path(__file__).with_name("preserve-carabiner-snapshots.py"))
snapshots = importlib.util.module_from_spec(spec)
spec.loader.exec_module(snapshots)


def fixture(source, prefix, key_path, key=b"test-key", suffix=b""):
    files = {key_path: key}
    for series, arch in snapshots.LANES:
        lane = f"{prefix}v{series}/{arch}/"
        package = f"mytop-compositor-headless-{series}.apk"
        data = (source + "/" + series + "/" + arch).encode() + suffix
        manifest = {"source": source, "series": series, "arch": arch,
                    "package": package, "packageSha256": snapshots.sha(data),
                    "key": snapshots.KEY, "keySha256": snapshots.sha(key)}
        files[lane + "carabiner-provenance.json"] = json.dumps(manifest).encode()
        files[lane + package] = data
    return files


def stage(site, files):
    for name, data in files.items():
        path = site / "apk" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)


def sitefiles(site):
    apk = site / "apk"
    return {str(path.relative_to(apk)): path.read_bytes() for path in apk.rglob("*") if path.is_file()}


class SnapshotTests(unittest.TestCase):
    old = "a" * 40
    new = "b" * 40
    later = "c" * 40

    def test_bootstrap_and_next_publication_retain_exact_signed_package_bytes(self):
        with tempfile.TemporaryDirectory() as folder:
            top = Path(folder)
            first = top / "first"
            old = fixture(self.old, "unstable/", snapshots.KEY)
            stage(first, fixture(self.new, "unstable/", snapshots.KEY))
            snapshots.preserve(first, old.get)
            first_files = sitefiles(first)
            self.assertEqual([self.old, self.new], json.loads(first_files[snapshots.INDEX])["sources"])
            old_prefix = f"unstable/snapshots/{self.old}/"
            old_expected = fixture(self.old, old_prefix, old_prefix + snapshots.KEY)
            self.assertEqual(old_expected, {k: v for k, v in first_files.items() if k.startswith(old_prefix)})

            second = top / "second"
            stage(second, fixture(self.later, "unstable/", snapshots.KEY, key=b"new-key"))
            snapshots.preserve(second, first_files.get)
            second_files = sitefiles(second)
            self.assertEqual([self.old, self.new, self.later], json.loads(second_files[snapshots.INDEX])["sources"])
            for name, data in first_files.items():
                if f"unstable/snapshots/{self.old}/" in name or f"unstable/snapshots/{self.new}/" in name:
                    self.assertEqual(data, second_files[name])

    def test_refuses_to_rewrite_same_source_even_with_consistent_new_manifest(self):
        with tempfile.TemporaryDirectory() as folder:
            site = Path(folder)
            old = fixture(self.old, "unstable/", snapshots.KEY)
            stage(site, fixture(self.old, "unstable/", snapshots.KEY, suffix=b"changed"))
            with self.assertRaisesRegex(ValueError, "immutable"):
                snapshots.preserve(site, old.get)
            self.assertFalse((site / "apk" / snapshots.INDEX).exists())

    def test_tampered_or_missing_prior_package_fails_before_writing(self):
        for mode in ("tamper", "missing"):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as folder:
                site = Path(folder)
                old = fixture(self.old, "unstable/", snapshots.KEY)
                member = next(name for name in old if name.endswith(".apk"))
                if mode == "tamper":
                    old[member] = b"bad"
                else:
                    del old[member]
                stage(site, fixture(self.new, "unstable/", snapshots.KEY))
                with self.assertRaises(ValueError):
                    snapshots.preserve(site, old.get)
                self.assertFalse((site / "apk" / snapshots.INDEX).exists())

    def test_rebuilding_identical_source_is_safe_and_not_duplicated(self):
        with tempfile.TemporaryDirectory() as folder:
            site = Path(folder)
            old = fixture(self.old, "unstable/", snapshots.KEY)
            stage(site, old)
            snapshots.preserve(site, old.get)
            self.assertEqual([self.old], json.loads((site / "apk" / snapshots.INDEX).read_text())["sources"])


if __name__ == "__main__":
    unittest.main()
