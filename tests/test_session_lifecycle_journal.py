"""Hosted disposable container only; test the installed binary's syslog transport."""

import os
import re
import select
import socket
import subprocess
import tempfile

ENDPOINT = "/dev/log"
assert not os.path.lexists(ENDPOINT), "Requires an isolated CI container without a syslog socket"
with tempfile.TemporaryDirectory() as runtime, socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as syslog:
    syslog.bind(ENDPOINT)
    try:
        env = {
            "PATH": os.environ["PATH"],
            "HOME": runtime,
            "XDG_RUNTIME_DIR": runtime,
            "WLR_BACKENDS": "headless",
            "WLR_HEADLESS_OUTPUTS": "1",
            "WLR_RENDERER": "pixman",
            "MYTOP_LAVENDER_PRIVATE_BUS": "1",
        }
        for shell_fails in (False, True):
            args = ["/usr/bin/mytop-compositor"]
            if shell_fails:
                args += ["--desktop-session", "/usr/bin/false"]
            with subprocess.Popen(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as process:
                try:
                    if not shell_fails:
                        assert select.select([process.stdout], [], [], 10)[0], "compositor did not become ready"
                        process.terminate()
                    stdout, stderr = process.communicate(timeout=10)
                except BaseException:
                    process.kill()
                    process.communicate()
                    raise
                assert process.returncode == int(shell_fails), (process.returncode, stderr)
                assert b"WAYLAND_DISPLAY=" in stdout, "ordinary stdout lost"
                assert b"Mytop compositor listening" in stderr, "ordinary stderr lost"
                assert b"lavender.lifecycle" not in stdout + stderr, "journal markers leaked onto standard streams"
            records = []
            while select.select([syslog], [], [], 0)[0]:
                record = syslog.recv(4096).decode()
                marker = re.search(r"lavender-session\[\d+\]: lavender.lifecycle (.*)$", record)
                assert marker, record
                records.append(marker.group(1))
            expected = ["compositor-start", "compositor-ready"]
            expected.append("shell-exit status=1" if shell_fails else "compositor-stop-request signal=15")
            expected.extend([f"compositor-stopping status={int(shell_fails)}",
                             f"compositor-exit status={int(shell_fails)}"])
            assert records == expected, records
            print("verified lifecycle markers:", ", ".join(records))
    finally:
        os.unlink(ENDPOINT)
