#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Keep the currently published, previously qualified edge lane when its new build fails.

The existing Pages site is one atomic deployment. Successful current lanes replace
their contents; a failed edge lane may only use the exact previous signed index
from a successful native job on a previously deployed run.
"""
import hashlib
import io
import json
import os
from pathlib import Path, PurePosixPath
import re
import stat
import subprocess
import sys
import zipfile


REPO = "mytop-project/carabiner"
PAGES = "https://mytop-project.github.io/carabiner/"
WORKFLOW = ".github/workflows/fedora-unstable.yml"
KEY = "onii-rainbow.rsa.pub"
ARCHES = ("aarch64", "x86_64")


def gh(path: str, *, binary=False):
    data = subprocess.check_output(["gh", "api", f"repos/{REPO}/{path}"])
    return data if binary else json.loads(data)


def public(path: str) -> bytes:
    return subprocess.check_output(["curl", "-fsSL", "--retry", "3", PAGES + path])


def succeeded(jobs, name):
    return any(job["name"] == name and job["status"] == "completed"
               and job["conclusion"] == "success" for job in jobs)


def read_snapshot(archive: bytes, digest: str, arch: str, index: bytes, key: bytes):
    if hashlib.sha256(archive).hexdigest() != digest.removeprefix("sha256:"):
        raise ValueError("previous package artifact checksum changed")
    results = {}
    with zipfile.ZipFile(io.BytesIO(archive)) as z:
        for info in z.infolist():
            member = PurePosixPath(info.filename)
            if info.is_dir():
                if member.parts != (arch,):
                    raise ValueError("unexpected directory in previous package artifact")
                continue
            if stat.S_ISLNK(info.external_attr >> 16):
                raise ValueError("unexpected symlink in previous package artifact")
            valid = member.parts == (KEY,) or (
                len(member.parts) == 2 and member.parts[0] == arch
                and (member.name in ("APKINDEX.tar.gz", "rainbow-workspace-provenance.json")
                     or re.fullmatch(r"[A-Za-z0-9._+-]+\.apk", member.name))
            )
            if not valid or info.filename != str(member) or info.filename in results:
                raise ValueError("unexpected member in previous package artifact")
            results[info.filename] = z.read(info)
    if results.get(KEY) != key or results.get(f"{arch}/APKINDEX.tar.gz") != index:
        raise ValueError("previous artifact is not the currently published signed edge index")
    if not any(name.endswith(".apk") for name in results):
        raise ValueError("no edge packages in previous artifact")
    return results


def previous_snapshot(arch, key, current_run):
    index = public(f"apk/unstable/vedge/{arch}/APKINDEX.tar.gz")
    if public(f"apk/{KEY}") != key:
        raise ValueError("currently published signing key does not match the committed key")
    name = f"onii-apk-{arch}-edge"
    seen = set()
    for deploy in gh("deployments?environment=github-pages&per_page=20"):
        if deploy["ref"] != "unstable":
            continue
        statuses = gh(f"deployments/{deploy['id']}/statuses")
        for status in statuses:
            if status["state"] != "success" or status.get("environment_url") != PAGES:
                continue
            match = re.fullmatch(rf"https://github\.com/{REPO}/actions/runs/(\d+)/job/(\d+)",
                                 status.get("log_url", ""))
            if not match:
                continue
            run, publish_job = map(int, match.groups())
            if run == current_run or run in seen:
                continue
            seen.add(run)
            meta = gh(f"actions/runs/{run}")
            if (meta["path"] != WORKFLOW or meta["head_branch"] != "unstable"
                    or meta["head_sha"] != deploy["sha"]):
                continue
            published = gh(f"actions/jobs/{publish_job}")
            if published["name"] != "publish" or published["conclusion"] != "success":
                continue
            jobs = gh(f"actions/runs/{run}/jobs?per_page=100")["jobs"]
            if not succeeded(jobs, f"apk ({arch}, Alpine edge)"):
                continue
            artifacts = gh(f"actions/runs/{run}/artifacts?name={name}")["artifacts"]
            choices = [a for a in artifacts if a["name"] == name and not a["expired"]
                       and a.get("workflow_run", {}).get("id") == run
                       and a["workflow_run"]["head_sha"] == meta["head_sha"]
                       and re.fullmatch(r"sha256:[a-f0-9]{64}", a.get("digest") or "")]
            if len(choices) != 1:
                continue
            artifact = choices[0]
            try:
                data = read_snapshot(gh(f"actions/artifacts/{artifact['id']}/zip", binary=True),
                                     artifact["digest"], arch, index, key)
            except ValueError:
                continue
            return run, artifact["id"], data
    raise ValueError(f"no intact previously published {arch} edge package artifact found; existing Pages site remains unchanged")


def check_current(directory: Path, arch: str, key: bytes):
    if ((directory / KEY).read_bytes() != key
            or not (directory / arch / "APKINDEX.tar.gz").stat().st_size):
        raise ValueError(f"missing or invalid signed repository output: {directory.name}")


def prepare(directory: Path, retain_active=False):
    if os.environ.get("GITHUB_REPOSITORY") != REPO:
        raise ValueError("package publication must run in the canonical repository")
    run = int(os.environ["GITHUB_RUN_ID"])
    jobs = gh(f"actions/runs/{run}/jobs?per_page=100")["jobs"]
    key = (Path(__file__).parent / KEY).read_bytes()
    # Never preserve an old Carabiner target: all four current stable package
    # jobs must have qualified and published their artifacts in this run.
    for series in ("3.23", "3.24"):
        for arch in ARCHES:
            name = f"apk ({arch}, Alpine {series})"
            current = directory / f"onii-apk-{arch}-{series}"
            if not succeeded(jobs, name):
                raise ValueError(f"required Carabiner package job failed: {name}")
            check_current(current, arch, key)
            manifest = json.loads((current / arch / "carabiner-provenance.json").read_text())
            if manifest["source"] != os.environ["GITHUB_SHA"]:
                raise ValueError(f"current Carabiner source mismatch: {name}")
    for arch in ARCHES:
        name = f"apk ({arch}, Alpine edge)"
        target = directory / f"onii-apk-{arch}-edge"
        if succeeded(jobs, name):
            check_current(target, arch, key)
            if not retain_active:
                continue
        elif retain_active:
            raise ValueError(f"required staged Workspace qualification lane failed: {name}")
        previous, artifact, data = previous_snapshot(arch, key, run)
        if target.exists():
            # Keep failed build output out of the publishing glob.
            target.rename(directory / f"rejected-edge-{arch}")
        for path, content in data.items():
            file = target / path
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(content)
        line = (f"Retained the currently published {arch} edge package snapshot "
                f"from run {previous}, artifact {artifact}; " + ("next dependency snapshot only." if retain_active else "current edge qualification failed."))
        print(line)
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as report:
            report.write(f"- {line}\n")


if __name__ == "__main__":
    try:
        prepare(Path(sys.argv[1]), "--retain-active" in sys.argv[2:])
    except (OSError, ValueError, subprocess.CalledProcessError, zipfile.BadZipFile) as error:
        raise SystemExit(f"Pages package staging failed: {error}") from error
