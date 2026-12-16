"""Verify the installed diagnostics entry point with isolated user state."""
import os
from pathlib import Path
import runpy
import stat
import subprocess
import sys
import tempfile
from unittest.mock import patch

program = "/usr/bin/lavender-save-diagnostics"
desktop = Path("/usr/share/applications/lavender-save-diagnostics.desktop").read_text()
assert f"Exec={program}\n" in desktop
main = runpy.run_path(program)["main"]
g = main.__globals__
with tempfile.TemporaryDirectory() as tmp:
    env = dict(os.environ, XDG_STATE_HOME=tmp)
    root = Path(tmp) / "lavender" / "diagnostics"
    root.mkdir(mode=0o700, parents=True)
    snapshot = root / "session-lifecycle.log"
    snapshot.write_text("2026-12-16T16:00:00+00:00 lavender.lifecycle compositor-exit status=0\n"
                        "2026-12-16T16:00:00+00:00 unrelated sensitive text\n")
    snapshot.chmod(0o600)
    report = subprocess.check_output([program, "--preview"], env=env, text=True)
    assert "compositor-exit status=0" in report and "Installed packages:" in report
    assert "unrelated sensitive text" not in report and tmp not in report
    assert not list(root.glob("lavender-diagnostics-*.txt"))
    with patch.dict(os.environ, env), patch.object(sys, "argv", [program]):
        with patch.dict(g, {"dialog": lambda *_, **__: 1}):
            main()
        assert not list(root.glob("lavender-diagnostics-*.txt"))
        events = []

        def dialog(args, **options):
            events.append((args, options))
            return 0

        with patch.dict(g, {"dialog": dialog}):
            main()
    saved, = root.glob("lavender-diagnostics-*.txt")
    assert stat.S_IMODE(saved.stat().st_mode) == 0o600
    assert saved.read_text() == report == events[0][1]["input"]
    assert events[0][0][0] == "--textbox"
    assert "Save locally" in events[1][0]
    print("Installed preview, cancellation, exact-text confirmation, and mode-0600 local save passed.")
