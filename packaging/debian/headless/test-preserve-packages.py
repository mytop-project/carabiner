import importlib.util
from pathlib import Path
import json
import tempfile
import unittest

spec = importlib.util.spec_from_file_location("preserve", Path(__file__).with_name("preserve-packages.py"))
p = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p)


def fixture(directory, source, changed=False):
    version = f"0.1.0+git20261230001010.{source[:12]}-1"
    for arch in p.ARCHES:
        root = directory / f"carabiner-headless-debian13-{arch}"
        root.mkdir(parents=True)
        package = f"mytop-compositor-headless_{version}_{arch}.deb"
        files = {package: (source + arch + str(changed)).encode(),
                 "SOURCE-COMMIT": (source + "\n").encode(),
                 "SOURCE-VERSION": (version + "\n").encode(),
                 "SOURCE-SHA256SUMS": b"source manifest\n"}
        for name, data in files.items():
            (root / name).write_bytes(data)
        (root / "SHA256SUMS").write_text("".join(f"{p.sha(data)}  {name}\n" for name, data in files.items()))


def read_site(site):
    root = site / "deb"
    return {str(path.relative_to(root)): path.read_bytes() for path in root.rglob("*") if path.is_file()}


class DebianSnapshots(unittest.TestCase):
    first = "a" * 40
    second = "b" * 40

    def test_success_and_next_publication_and_failed_native_lane(self):
        with tempfile.TemporaryDirectory() as directory:
            top = Path(directory)
            first = top / "first"
            inputs = top / "native1"
            fixture(inputs, self.first)
            p.preserve(first, inputs, self.first, "success", {}.get)
            existing = read_site(first)
            self.assertEqual([self.first], json.loads(existing[p.INDEX])["sources"])
            second = top / "second"
            inputs2 = top / "native2"
            fixture(inputs2, self.second)
            p.preserve(second, inputs2, self.second, "success", existing.get)
            new = read_site(second)
            self.assertEqual([self.first, self.second], json.loads(new[p.INDEX])["sources"])
            for name, data in existing.items():
                if name != p.INDEX:
                    self.assertEqual(data, new[name])
            third = top / "third"
            p.preserve(third, top / "absent", self.second, "failure", new.get)
            self.assertEqual(new, read_site(third))

    def test_invalid_or_changed_source_never_overwrites_archive(self):
        with tempfile.TemporaryDirectory() as directory:
            top = Path(directory)
            inputs = top / "native"
            fixture(inputs, self.first)
            first = top / "site"
            p.preserve(first, inputs, self.first, "success", {}.get)
            old = read_site(first)
            changed = top / "changed"
            fixture(changed, self.first, True)
            with self.assertRaisesRegex(ValueError, "rewrite"):
                p.preserve(top / "bad", changed, self.first, "success", old.get)
            bad = dict(old)
            name = next(n for n in bad if n.endswith(".deb"))
            bad[name] = b"tampered"
            with self.assertRaisesRegex(ValueError, "changed"):
                p.preserve(top / "bad", inputs, self.first, "failure", bad.get)
            self.assertFalse((top / "bad").exists())

    def test_no_first_native_qualification_does_not_claim_package(self):
        with tempfile.TemporaryDirectory() as directory:
            site = Path(directory) / "site"
            p.preserve(site, site, self.first, "failure", {}.get)
            self.assertFalse(site.exists())


if __name__ == "__main__":
    unittest.main()
