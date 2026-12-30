import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location("snapshot", Path(__file__).with_name("preserve-rainbow-workspace.py"))
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)


class SnapshotTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.site = Path(self.temp.name)
        self.apk = self.site / "apk"
        self.key = b"fixture key"
        self.write(m.KEY, self.key)

    def write(self, name, data):
        p = self.apk / name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)

    def lane(self, source, version, arch, body):
        prefix = f"unstable/vedge/{arch}/"
        pkgs = {f"onii-rainbow-workspace-{version}.apk": body, f"onii-rainbow-workspace-dev-{version}.apk": body+b"dev"}
        for name, payload in pkgs.items():
            self.write(prefix+name, payload)
        self.write(prefix+m.MANIFEST, json.dumps({"source":source,"version":version,"arch":arch,"packages":{k:m.sha(v) for k,v in pkgs.items()},"keySha256":m.sha(self.key)}).encode())

    def published(self):
        return {str(p.relative_to(self.apk)):p.read_bytes() for p in self.apk.rglob("*") if p.is_file()}.get

    def test_bootstrap_and_keep_both_arches_across_new_version(self):
        for arch in m.ARCHES:
            self.lane("a"*40, "6.8.4-r12", arch, arch.encode())
        m.preserve(self.site, lambda _: None)
        prior = self.published()
        self.lane("a"*40,"6.8.4-r13","aarch64",b"new")
        m.preserve(self.site, prior)
        entries = json.loads((self.apk/m.INDEX).read_text())
        self.assertEqual(len(entries), 3)
        self.assertIn("a"*40+"/6.8.4-r12/aarch64", entries)

    def test_reject_replacement_and_corrupt_previous(self):
        self.lane("b"*40,"6.8.4-r12","aarch64",b"original")
        m.preserve(self.site,lambda _: None)
        prior=self.published()
        self.lane("b"*40,"6.8.4-r12","aarch64",b"changed")
        with self.assertRaisesRegex(ValueError,"Immutable"):
            m.preserve(self.site,prior)
        with self.assertRaisesRegex(ValueError,"digest mismatch"):
            m.preserve(self.site,lambda p: b"bad" if p.startswith(m.PREFIX) and p.endswith(".apk") else prior(p))

    def test_fetch_exact_published_bytes_and_reject_bad_manifest_pin(self):
        self.key = Path(m.__file__).with_name(m.KEY).read_bytes()
        self.write(m.KEY, self.key)
        source, version, arch = "d"*40, "6.8.4-r14", "aarch64"
        self.lane(source, version, arch, b"published package")
        m.preserve(self.site, lambda _: None)
        prior = self.published()
        prefix = m.PREFIX + f"{source}/{version}/{arch}/"
        receipt = prior(prefix + m.MANIFEST)
        output = self.site / "fetched"
        m.fetch_published(source, version, arch, m.sha(receipt), output, prior)
        for pkg in json.loads(receipt)["packages"]:
            self.assertEqual((output/pkg).read_bytes(), prior(prefix+pkg))
        self.assertEqual((output/m.KEY).read_bytes(), self.key)
        with self.assertRaisesRegex(ValueError, "digest differs"):
            m.fetch_published(source, version, arch, "0"*64, self.site/"rejected", prior)
        self.assertFalse((self.site/"rejected").exists())

    def test_stage_next_without_replacing_active_index(self):
        for arch in m.ARCHES:
            self.lane("a"*40, "6.8.4-r12", arch, arch.encode())
        m.preserve(self.site, lambda _: None)
        prior = self.published()
        for arch in m.ARCHES:
            active = self.apk / f"unstable/vedge/{arch}"
            old = {p.name:p.read_bytes() for p in active.iterdir()}
            self.lane("e"*40,"6.8.4-r15",arch,b"next"+arch.encode())
            stage = self.apk / f"unstable/workspace-next/{arch}"
            stage.mkdir(parents=True)
            for p in active.iterdir():
                if p.name == m.MANIFEST or 'r15' in p.name:
                    (stage / p.name).write_bytes(p.read_bytes())
                    p.unlink()
            for name, data in old.items(): (active / name).write_bytes(data)
        m.preserve(self.site, prior)
        entries=json.loads((self.apk/m.INDEX).read_text())
        self.assertEqual(len(entries),4)
        self.assertFalse((self.apk/"unstable/workspace-next").exists())
        for arch in m.ARCHES:
            self.assertEqual((self.apk/f"unstable/vedge/{arch}/"/m.MANIFEST).read_bytes(),prior(f"unstable/vedge/{arch}/"+m.MANIFEST))
            self.assertIn("e"*40+f"/6.8.4-r15/{arch}",entries)

    def test_no_new_manifest_retains_previous(self):
        self.lane("c"*40,"6.8.4-r12","x86_64",b"old")
        m.preserve(self.site,lambda _:None)
        prior=self.published()
        (self.apk/"unstable/vedge/x86_64"/m.MANIFEST).unlink()
        m.preserve(self.site,prior)
        self.assertEqual(len(json.loads((self.apk/m.INDEX).read_text())),1)


if __name__ == "__main__":
    unittest.main()
