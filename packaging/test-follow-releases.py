#!/usr/bin/env python3
"""Tests for packaging/follow-releases.py with releases written out here (no network)."""

import importlib.util
import sys
import os
import unittest

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("follow", os.path.join(HERE, "follow-releases.py"))
follow = importlib.util.module_from_spec(spec)
spec.loader.exec_module(follow)

A = "a" * 40
B = "b" * 40
S = "1" * 64
T = "2" * 64

ENV = f"""# pins
PYTHIA_RELEASE_TAG=v0.5.23-dev.1156
PYTHIA_SOURCE={A}
PYTHIA_RPM_SHA256={S}
PYTHIA_LIBRARY_RPMS="libonii-sync-linux-x86_64.rpm={S}"
BENZAITEN_RELEASE_TAG=unstable-aaaaaaaaaaaa
BENZAITEN_SOURCE={A}
BENZAITEN_RPMS="onii-benzaiten-0.1.0-0.2.1.fc45.x86_64.rpm={S}"
OTHER=kept
"""


def asset(name, sha=T):
    return {"name": name, "digest": f"sha256:{sha}"}


def pythia(build, commit=B, assets=None, body=None, prerelease=True):
    return {
        "tag_name": f"v0.5.23-dev.{build}",
        "prerelease": prerelease,
        "target_commitish": commit,
        "body": f"Pythia built from commit {commit}." if body is None else body,
        "assets": assets
        if assets is not None
        else [
            asset("pythia-linux-x86_64.rpm"),
            asset("libonii-windowcast-linux-x86_64.rpm"),
            asset("libonii-sync-linux-x86_64.rpm"),
            asset("libonii-net-linux-x86_64.rpm"),
            asset("pythia-linux-amd64.deb"),
        ],
    }


def benzaiten(short, published, commit=B, engines=("blink",)):
    return {
        "tag_name": f"unstable-{short}",
        "prerelease": True,
        "target_commitish": commit,
        "published_at": published,
        "body": f"Unstable build of {commit}, qualified by the Fedora build and tests in this run.",
        "assets": [
            asset("onii-benzaiten-0.1.0-0.3.1.fc45.x86_64.rpm"),
            asset("onii-benzaiten-libs-0.1.0-0.3.1.fc45.x86_64.rpm"),
            asset("onii-benzaiten-devel-0.1.0-0.3.1.fc45.x86_64.rpm"),
            asset("onii-benzaiten-debuginfo-0.1.0-0.3.1.fc45.x86_64.rpm"),
            *[asset(f"onii-benzaiten-engine-{e}-150.0.26-0.3.1.fc45.x86_64.rpm") for e in engines],
            asset("SHA256SUMS"),
        ],
    }


PINNED_B = {**benzaiten("aaaaaaaaaaaa", "2026-12-31T19:51:22Z", commit=A)}


class FollowTest(unittest.TestCase):
    def test_a_newer_pythia_moves_its_pins_and_nothing_else(self):
        new, lines = follow.plan(ENV, [pythia(1157), pythia(1156, commit=A)], [PINNED_B])
        pins = follow.read_pins(new)
        self.assertEqual(["Pythia v0.5.23-dev.1156 -> v0.5.23-dev.1157"], lines)
        self.assertEqual("v0.5.23-dev.1157", pins["PYTHIA_RELEASE_TAG"])
        self.assertEqual(B, pins["PYTHIA_SOURCE"])
        self.assertEqual(T, pins["PYTHIA_RPM_SHA256"])
        self.assertEqual(
            f"libonii-net-linux-x86_64.rpm={T} libonii-sync-linux-x86_64.rpm={T} libonii-windowcast-linux-x86_64.rpm={T}",
            pins["PYTHIA_LIBRARY_RPMS"],
        )
        self.assertIn('PYTHIA_LIBRARY_RPMS="libonii-net', new)
        self.assertEqual("unstable-aaaaaaaaaaaa", pins["BENZAITEN_RELEASE_TAG"])
        self.assertIn("OTHER=kept", new)
        self.assertIn("# pins", new)

    def test_the_same_or_an_older_pythia_moves_nothing(self):
        for items in ([pythia(1156, commit=A)], [pythia(1100)], []):
            new, lines = follow.plan(ENV, items, [PINNED_B])
            self.assertEqual([], lines)
            self.assertEqual(ENV, new)

    def test_a_pythia_release_missing_a_package_or_its_commit_is_passed_over(self):
        items = [
            pythia(1159, assets=[asset("pythia-linux-x86_64.rpm")]),
            pythia(1158, body="no commit named here"),
            pythia(1160, prerelease=False),
            pythia(1157),
        ]
        _, lines = follow.plan(ENV, items, [PINNED_B])
        self.assertEqual(["Pythia v0.5.23-dev.1156 -> v0.5.23-dev.1157"], lines)

    def test_a_newer_benzaiten_takes_the_browser_libs_and_engines_only(self):
        items = [PINNED_B, benzaiten("bbbbbbbbbbbb", "2027-01-02T10:00:00Z", engines=("blink", "webkit"))]
        new, lines = follow.plan(ENV, [], items)
        pins = follow.read_pins(new)
        self.assertEqual(["Benzaiten unstable-aaaaaaaaaaaa -> unstable-bbbbbbbbbbbb"], lines)
        rpms = pins["BENZAITEN_RPMS"].split()
        self.assertEqual(4, len(rpms))
        self.assertFalse(any("devel" in r or "debuginfo" in r for r in rpms))
        self.assertEqual(B, pins["BENZAITEN_SOURCE"])

    def test_an_older_benzaiten_never_replaces_the_pinned_one(self):
        items = [PINNED_B, benzaiten("cccccccccccc", "2026-12-31T19:06:09Z")]
        _, lines = follow.plan(ENV, [], items)
        self.assertEqual([], lines)


if __name__ == "__main__":
    unittest.main()
