#!/usr/bin/env python3
"""Structural review admission checks and real source-resolution shell regression.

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
REVIEW = "refs/heads/review/lilac-shell-repository"
WORKFLOW = ROOT / ".github/workflows/fedora-unstable.yml"


class LilacReviewWorkflow(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with WORKFLOW.open() as file:
            # GitHub's 'on' and booleans should remain strings for inspection.
            cls.workflow = yaml.load(file, Loader=yaml.BaseLoader)
        cls.jobs = cls.workflow["jobs"]

    def test_review_admitted_to_sources_rpm_and_apk(self):
        self.assertIn("review/**", self.workflow["on"]["push"]["branches"])
        self.assertIn("workflow_dispatch", self.workflow["on"])
        for job in ("sources", "rpm"):
            self.assertIn("startsWith(github.ref, 'refs/heads/review/')", self.jobs[job]["if"])
        self.assertEqual(
            self.jobs["apk"]["if"],
            "github.ref == 'refs/heads/unstable' || github.ref == 'refs/heads/develop' || "
            f"github.ref == '{REVIEW}'",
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
        self.assertIn("for p in AGENT DEVICES SHELL;", steps["Fetch the verified Lilac apks"]["run"])
        self.assertNotIn("if", steps["Install from it in a clean Alpine container"])

    def test_review_cannot_publish_or_use_release_signing_key(self):
        self.assertEqual(
            self.jobs["publish"]["if"],
            "${{ !cancelled() && needs.rpm.result == 'success' && github.ref == 'refs/heads/unstable' }}",
        )
        self.assertEqual(
            self.jobs["apk"]["environment"],
            "${{ github.ref == 'refs/heads/unstable' && 'unstable' || '' }}",
        )
        steps = {step.get("name"): step for step in self.jobs["apk"]["steps"]}
        self.assertEqual(
            steps["Build and sign the apk repository with the Onii Rainbow key"]["env"]["APK_SIGNING_KEY"],
            "${{ github.ref == 'refs/heads/unstable' && secrets.APK_SIGNING_KEY || '' }}",
        )
        self.assertEqual(
            [name for name, job in self.jobs.items() if job.get("permissions", {}).get("pages") == "write"],
            ["publish"],
        )

    def test_review_resolves_the_actual_pinned_dependencies(self):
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
                       GITHUB_REF=REVIEW, A4_REQUESTED="false",
                       PATH=str(run / "empty-path"))
            subprocess.run(["/bin/bash", "-c", resolve], env=env, check=True)
            got = dict(line.split("=", 1) for line in out.read_text().splitlines())
            self.assertEqual(got, {"fedora": "[44,45]", **expected})


if __name__ == "__main__":
    unittest.main()
