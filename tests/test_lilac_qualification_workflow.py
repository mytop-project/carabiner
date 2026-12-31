#!/usr/bin/env python3
"""Structural exact qualification admission checks and real source-resolution shell regression.

Requires PyYAML; no GitHub credentials or network are used. Does not
simulate Actions execution or substitute for the composite package jobs.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

import yaml

ROOT = Path(__file__).resolve().parents[1]
DEVELOP = "refs/heads/develop"
WORKFLOW = ROOT / ".github/workflows/fedora-unstable.yml"


class LilacQualificationWorkflow(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with WORKFLOW.open() as file:
            # GitHub's 'on' and booleans should remain strings for inspection.
            cls.workflow = yaml.load(file, Loader=yaml.BaseLoader)
        cls.jobs = cls.workflow["jobs"]

    def test_develop_admitted_to_sources_rpm_and_apk(self):
        self.assertEqual(self.workflow["on"]["push"]["branches"], ["unstable"])
        self.assertIn("source_ref", self.workflow["on"]["workflow_dispatch"]["inputs"])
        self.assertIn("source_sha", self.workflow["on"]["workflow_dispatch"]["inputs"])
        self.assertIn("workflow_dispatch", self.workflow["on"])
        for job in ("sources", "rpm"):
            self.assertEqual(self.jobs[job]["if"], "github.ref == 'refs/heads/unstable' || github.ref == 'refs/heads/develop'")
        self.assertEqual(
            self.jobs["apk"]["if"],
            "github.ref == 'refs/heads/unstable' || github.ref == 'refs/heads/develop'",
        )
        # Both architecture lanes must actually fetch and test the Lilac packages.
        edge = [
            entry
            for entry in self.jobs["apk"]["strategy"]["matrix"]["include"]
            if entry["release"] == "edge"
        ]
        self.assertEqual({entry["arch"] for entry in edge}, {"aarch64", "x86_64"})
        self.assertEqual(len(edge), 2)
        self.assertTrue(all(entry["atl"] == "true" for entry in edge))
        steps = {step.get("name"): step for step in self.jobs["apk"]["steps"]}
        self.assertEqual(steps["Fetch the verified Lilac apks"]["if"], "matrix.atl")
        self.assertIn("for p in AGENT UI DEVICES SHELL;", steps["Fetch the verified Lilac apks"]["run"])
        self.assertNotIn("if", steps["Install from it in a clean Alpine container"])

    def test_develop_cannot_publish_or_use_release_signing_key(self):
        self.assertEqual(
            self.jobs["publish"]["if"],
            "${{ !cancelled() && needs.rpm.result == 'success' && github.ref == 'refs/heads/unstable' && needs.sources.outputs.release_allowed == 'true' }}",
        )
        self.assertEqual(
            self.jobs["apk"]["environment"],
            "${{ needs.sources.outputs.release_allowed == 'true' && 'unstable' || '' }}",
        )
        steps = {step.get("name"): step for step in self.jobs["apk"]["steps"]}
        self.assertEqual(
            steps["Build and sign the apk repository with the Onii Rainbow key"]["env"]["APK_SIGNING_KEY"],
            "${{ needs.sources.outputs.release_allowed == 'true' && secrets.APK_SIGNING_KEY || '' }}",
        )
        self.assertEqual(
            [name for name, job in self.jobs.items() if job.get("permissions", {}).get("pages") == "write"],
            ["publish"],
        )

    def test_develop_resolves_the_actual_pinned_dependencies(self):
        pin_file = ROOT / "packaging/lavender-lockstep.env"
        # Execute the exact workflow shell, not a reimplemented resolver.
        resolve = next(
            step["run"]
            for step in self.jobs["sources"]["steps"]
            if step.get("id") == "revisions"
        )
        pin_output = subprocess.check_output(
                [
                    "/bin/bash",
                    "-c",
                    '. "$1"; printf "controls=%s\\ncontainers=%s\\nlavender=%s\\nwindowcast=%s\\n" '
                    '"$LAVENDER_DESKTOP_MANAGER_REV" "$LAVENDER_DESKTOP_CONTAINERS_REV" '
                    '"$LAVENDER_DESKTOP_SESSION_REV" "$LAVENDER_DESKTOP_WINDOWCAST_REV"',
                    "pins",
                    str(pin_file),
                ],
                text=True,
            )
        expected = dict(line.split("=", 1) for line in pin_output.splitlines())
        with tempfile.TemporaryDirectory() as tmp:
            run = Path(tmp)
            (run / "lockstep").symlink_to(ROOT, target_is_directory=True)
            (run / "empty-path").mkdir()
            out = run / "outputs"
            env = dict(os.environ, GITHUB_WORKSPACE=tmp, GITHUB_OUTPUT=str(out),
                       GITHUB_REF=DEVELOP, A4_REQUESTED="false",
                       PATH=str(run / "empty-path"))
            subprocess.run(["/bin/bash", "-c", resolve], env=env, check=True)
            got = dict(line.split("=", 1) for line in out.read_text().splitlines())
            self.assertEqual(got, {"fedora": "[44,45]", **expected})

    def test_source_commit_release_admission(self):
        resolve = next(step["run"] for step in self.jobs["sources"]["steps"]
                       if step.get("id") == "source")
        sha = subprocess.check_output(["git", "-C", str(ROOT), "rev-parse", "HEAD"], text=True).strip()
        with tempfile.TemporaryDirectory() as tmp:
            run = Path(tmp)
            (run / "lockstep").symlink_to(ROOT, target_is_directory=True)
            for event_ref, source_ref, event_sha, requested_sha, expect_release, expect_success in [
                ("refs/heads/develop", "develop", sha, sha, False, True),
                ("refs/heads/develop", "unstable", sha, sha, False, True),
                ("refs/heads/unstable", "refs/heads/unstable", sha, sha, True, True),
                ("refs/heads/unstable", "refs/tags/example", sha, sha, False, True),
                ("refs/heads/unstable", "refs/heads/unstable", "0" * 40, sha, False, True),
                ("refs/heads/develop", "develop", sha, "0" * 40, False, False),
                ("refs/heads/develop", "main", sha, sha, False, False),
            ]:
                out, summary = run / "out", run / "summary"
                out.unlink(missing_ok=True)
                env = dict(os.environ, GITHUB_REF=event_ref, SOURCE_REF=source_ref,
                           GITHUB_SHA=event_sha, EXPECTED_SHA=requested_sha,
                           GITHUB_OUTPUT=str(out), GITHUB_STEP_SUMMARY=str(summary))
                proc = subprocess.run(["/bin/bash", "-c", resolve], cwd=run, env=env)
                self.assertEqual(proc.returncode == 0, expect_success)
                if expect_success:
                    got = dict(line.split("=", 1) for line in out.read_text().splitlines())
                    self.assertEqual(got, {"sha": sha, "release_allowed": str(expect_release).lower()})


if __name__ == "__main__":
    unittest.main()
