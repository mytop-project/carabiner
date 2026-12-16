"""Tests for the installed observer with a fake journal response."""
import json
import os
from pathlib import Path
import runpy
import subprocess
import tempfile
from unittest.mock import patch

module = runpy.run_path("/usr/bin/lavender-session-observer")
fmt, export, path_of = (module[name] for name in ("format_records", "export", "snapshot_path"))


def record(message):
    return json.dumps({"MESSAGE": message, "__REALTIME_TIMESTAMP": "1797444000000000"})


real = record("lavender.lifecycle shell-exit status=1")
invalid = record("lavender.lifecycle shell-exit status=1\nanything else")
assert fmt([invalid, real]).count("\n") == 1
assert "anything else" not in fmt([invalid, real])
assert fmt([real] * 300).count("\n") == 256
assert not fmt([record(["not text"]), "{bad json"])
with tempfile.TemporaryDirectory() as temporary:
    with patch.dict(os.environ, {"XDG_STATE_HOME": temporary}):
        path = path_of()
        assert path == Path(temporary) / "lavender" / "diagnostics" / "session-lifecycle.log"
    old_umask = os.umask(0o077)
    try:
        command_result = subprocess.CompletedProcess([], 0, real + "\n" + invalid)
        with patch("subprocess.run", return_value=command_result) as run:
            export(path)
            args = run.call_args.args[0]
            assert f"_UID={os.getuid()}" in args
            assert "_TRANSPORT=syslog" in args
            assert "SYSLOG_IDENTIFIER=lavender-session" in args
            assert "--lines=256" in args and "--since=-14days" in args
        assert path.parent.stat().st_mode & 0o777 == 0o700
        assert path.stat().st_mode & 0o777 == 0o600
        assert path.read_text().count("\n") == 1
        with patch("subprocess.run", side_effect=subprocess.CalledProcessError(1, [])):
            try:
                export(path)
            except subprocess.CalledProcessError:
                pass
            else:
                raise AssertionError("journal error was not raised")
        assert path.read_text().count("\n") == 1
        env = dict(os.environ, XDG_STATE_HOME=temporary)
        assert subprocess.check_output(["/usr/bin/lavender-session-observer", "--show"], env=env) == path.read_bytes()
    finally:
        os.umask(old_umask)
print("Observer filter, exact journal query, local permissions, retention bound and installed readout passed.")
