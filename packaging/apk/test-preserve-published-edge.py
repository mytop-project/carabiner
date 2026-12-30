#!/usr/bin/env python3
import hashlib
import importlib.util
import io
import json
import os
import tempfile
from pathlib import Path
import unittest
from unittest.mock import patch
import zipfile

SPEC = importlib.util.spec_from_file_location(
    "preserve_edge", Path(__file__).with_name("preserve-published-edge.py"))
MOD = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MOD)


class PreserveEdge(unittest.TestCase):
    def fixture(self, **extras):
        members = {
            "aarch64/APKINDEX.tar.gz": b"published signed index",
            "aarch64/example-1-r0.apk": b"qualified package",
            MOD.KEY: b"committed public key",
        }
        members.update(extras)
        memory = io.BytesIO()
        with zipfile.ZipFile(memory, "w") as z:
            for path, content in members.items():
                z.writestr(path, content)
        return memory.getvalue()

    def read(self, data, index=b"published signed index", key=b"committed public key"):
        return MOD.read_snapshot(data, hashlib.sha256(data).hexdigest(), "aarch64", index, key)

    def test_same_published_snapshot(self):
        data = self.fixture()
        self.assertEqual(self.read(data)["aarch64/example-1-r0.apk"], b"qualified package")

    def test_different_live_index_or_key_refused(self):
        data = self.fixture()
        for kwargs in (dict(index=b"newer index"), dict(key=b"other key")):
            with self.subTest(kwargs=kwargs):
                with self.assertRaisesRegex(ValueError, "currently published"):
                    self.read(data, **kwargs)

    def test_artifact_checksum_refused(self):
        with self.assertRaisesRegex(ValueError, "checksum"):
            MOD.read_snapshot(self.fixture(), "a" * 64, "aarch64", b"", b"")

    def test_unrelated_path_refused(self):
        with self.assertRaisesRegex(ValueError, "unexpected member"):
            self.read(self.fixture(**{"aarch64/../../escape.apk": b"wrong"}))

    def test_native_job_must_have_actually_passed(self):
        job = {"name": "apk (aarch64, Alpine edge)", "status": "completed", "conclusion": "failure"}
        self.assertFalse(MOD.succeeded([job], job["name"]))
        job["conclusion"] = "success"
        self.assertTrue(MOD.succeeded([job], job["name"]))

    def test_previous_active_deployment_requires_native_success_and_exact_artifact(self):
        data = self.fixture()
        sha = "a" * 40
        digest = "sha256:" + hashlib.sha256(data).hexdigest()
        path = "https://github.com/mytop-project/carabiner/actions/runs/101/job/102"
        answers = {
            "deployments?environment=github-pages&per_page=20": [{"id": 9, "ref": "unstable", "sha": sha}],
            "deployments/9/statuses": [{"state": "success", "environment_url": MOD.PAGES, "log_url": path}],
            "actions/runs/101": {"path": MOD.WORKFLOW, "head_branch": "unstable", "head_sha": sha},
            "actions/jobs/102": {"name": "publish", "conclusion": "success"},
            "actions/runs/101/jobs?per_page=100": {"jobs": [
                {"name": "apk (aarch64, Alpine edge)", "status": "completed", "conclusion": "success"}]},
            "actions/runs/101/artifacts?name=onii-apk-aarch64-edge": {"artifacts": [
                {"id": 103, "name": "onii-apk-aarch64-edge", "expired": False,
                 "workflow_run": {"id": 101, "head_sha": sha}, "digest": digest}]},
            "actions/artifacts/103/zip": data,
        }
        def gh_fake(path, **_):
            return answers[path]
        def public_fake(path):
            return b"committed public key" if path.endswith(MOD.KEY) else b"published signed index"
        with patch.object(MOD, "gh", side_effect=gh_fake), patch.object(MOD, "public", side_effect=public_fake):
            run, artifact_id, snapshot = MOD.previous_snapshot("aarch64", b"committed public key", 200)
            self.assertEqual((run, artifact_id), (101, 103))
            self.assertEqual(snapshot["aarch64/example-1-r0.apk"], b"qualified package")
            answers["actions/runs/101/jobs?per_page=100"]["jobs"][0]["conclusion"] = "failure"
            with self.assertRaisesRegex(ValueError, "no intact"):
                MOD.previous_snapshot("aarch64", b"committed public key", 200)

    def test_stage_only_keeps_exact_old_edge_despite_current_success(self):
        key = (Path(MOD.__file__).parent / MOD.KEY).read_bytes()
        jobs = []
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for series in ("3.23", "3.24", "edge"):
                for arch in MOD.ARCHES:
                    target = root / f"onii-apk-{arch}-{series}"
                    (target / arch).mkdir(parents=True)
                    (target / MOD.KEY).write_bytes(key)
                    (target / arch / "APKINDEX.tar.gz").write_bytes(b"new build index")
                    if series != "edge":
                        (target / arch / "carabiner-provenance.json").write_text(json.dumps({"source":"a"*40}))
                    jobs.append({"name":f"apk ({arch}, Alpine {series})","status":"completed","conclusion":"success"})
            env = {"GITHUB_REPOSITORY":MOD.REPO,"GITHUB_RUN_ID":"200","GITHUB_SHA":"a"*40,"GITHUB_STEP_SUMMARY":str(root/"summary")}
            def old_snapshot(arch, *_):
                return 101, 103, {MOD.KEY:key, f"{arch}/APKINDEX.tar.gz":b"old live index",f"{arch}/old.apk":b"old live bytes"}
            with patch.dict(os.environ,env), patch.object(MOD,"gh",return_value={"jobs":jobs}), patch.object(MOD,"previous_snapshot",side_effect=old_snapshot):
                MOD.prepare(root, retain_active=True)
            for arch in MOD.ARCHES:
                target=root/f"onii-apk-{arch}-edge"/arch
                self.assertEqual((target/"APKINDEX.tar.gz").read_bytes(),b"old live index")
                self.assertEqual((target/"old.apk").read_bytes(),b"old live bytes")

    def test_wrong_or_missing_prior_live_key_is_not_adopted(self):
        with patch.object(MOD, "public", return_value=b"unexpected key or index"):
            with self.assertRaisesRegex(ValueError, "signing key"):
                MOD.previous_snapshot("aarch64", b"committed public key", 200)


if __name__ == "__main__":
    unittest.main()
