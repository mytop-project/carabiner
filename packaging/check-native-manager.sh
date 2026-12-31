#!/usr/bin/bash
# Only in a disposable Fedora Actions job after installing the desktop via DNF.
set -euo pipefail
mkdir -p proof
cp repository/source-revisions.txt proof/
rpm -q onii-lavender-desktop lavender-session rainbow-environment-manager rainbow-environment-tools rainbow-virtd rainbow-virtd-vm qt6-qtbase qt6-qtdeclarative | tee proof/installed.txt
rpm -qR onii-lavender-desktop rainbow-environment-manager > proof/requires.txt
rpm -V rainbow-environment-manager rainbow-environment-tools

entry=mytop-containers.desktop
private=/usr/lib/lavender/share/applications/$entry
system=/usr/share/applications/$entry
test "$(rpm -qf --qf '%{NAME}' "$private")" = rainbow-environment-manager
test "$(rpm -qf --qf '%{NAME}' "$system")" = rainbow-environment-tools
grep -Fx 'Exec=/usr/bin/rainbow-environment-manager' "$private"
grep -Fx 'Exec=/usr/bin/mytop-containers --legacy' "$private"
grep -Fx 'Exec=/usr/bin/mytop-containers' "$system"
test -x /usr/bin/mytop-containers
test -x /usr/libexec/rainbow-environment-manager-legacy
grep -Fx 'Exec=/usr/bin/mytop-containers --legacy' "$system"

# Check the packaged session provider and graphical console before adding test dependencies.
test -x /usr/bin/mytop-view-compartment
test -x /usr/bin/qemu-system-x86_64 || test -x /usr/bin/qemu-kvm || test -x /usr/libexec/qemu-kvm
/usr/bin/python3 -I - <<'PYTHON'
import gi
import libvirt
gi.require_version("Gtk", "3.0")
gi.require_version("GtkVnc", "2.0")
from gi.repository import Gtk, GtkVnc
PYTHON

dnf -y install xorg-x11-server-Xvfb xorg-x11-xauth dbus-daemon xdotool python3-pillow dejavu-sans-fonts
export HOME="$(mktemp -d)" XDG_RUNTIME_DIR="$(mktemp -d)"
unset XDG_CONFIG_HOME XDG_CACHE_HOME XDG_STATE_HOME XDG_DATA_HOME XDG_DATA_DIRS

export QT_QPA_PLATFORM=xcb QT_QUICK_BACKEND=software QT_QUICK_CONTROLS_STYLE=Basic LANG=C.UTF-8
. /usr/share/mytop-session/mytop-lavender-env
lavender_require_prefix
lavender_enter_environment "$HOME/profile"
python3 - <<'CHECK' | tee proof/launcher-id.txt
from gi.repository import Gio
managers = [app for app in Gio.AppInfo.get_all()
            if app.should_show() and app.get_name() == "Rainbow Environment Manager"]
assert len(managers) == 1, managers
manager = managers[0]
print(manager.get_id(), manager.get_executable())
assert manager.get_id() == "mytop-containers.desktop"
assert manager.get_executable() == "/usr/bin/rainbow-environment-manager"
CHECK
# The pinned fixture still looks for the former Environments window title.
sed 's/\^Environments\$/^Rainbow Environment Manager$/' controls/lavender-containers/tests/installed-manager.py > "$HOME/manager.py"
timeout 60 dbus-run-session -- xvfb-run -a python3 "$HOME/manager.py" 2>&1 | tee proof/launcher.log
cat > "$HOME/manager-stock.py" <<'PYTHON'
from pathlib import Path
pinned = Path.home().joinpath("manager.py").read_text()
private = 'assert app.get_filename() == "/usr/lib/lavender/share/applications/mytop-containers.desktop"'
target = 'assert app.get_executable() == "/usr/bin/rainbow-environment-manager"'
binary = 'assert os.readlink(f"/proc/{pid}/exe") == app.get_executable()'
launch = "assert app.launch([], None)"
assert all(pinned.count(s) == 1 for s in (private, target, binary, launch))
pinned = pinned.replace(private, """print(
    "stock launcher:", repr(app.get_filename()), repr(app.get_executable()), repr(app.get_commandline()),
    "XDG_DATA_DIRS:", repr(os.environ.get("XDG_DATA_DIRS")),
    "XDG_CURRENT_DESKTOP:", repr(os.environ.get("XDG_CURRENT_DESKTOP")), flush=True)
assert app.get_filename() == "/usr/share/applications/mytop-containers.desktop"
assert app.should_show()""")
pinned = pinned.replace(target, 'assert app.get_executable() == "/usr/bin/mytop-containers"')
pinned = pinned.replace(binary, 'assert os.readlink(f"/proc/{pid}/exe") == "/usr/bin/rainbow-environment-manager"')
pinned = pinned.replace(launch, 'if os.environ.get("CHECK_OLD_EXEC_PIN") == "1":\n    subprocess.Popen(["/usr/bin/mytop-containers"])\nelse:\n    assert app.launch([], None)')
pinned = pinned.replace('out = Path("proof").resolve()', 'out = Path(os.environ["PROOF_MODE"]).resolve()')
Path.home().joinpath("manager-stock-fixture.py").write_text(pinned)
PYTHON
python3 "$HOME/manager-stock.py"
for mode in stock-menu stock-old-exec-pin; do
    mkdir -p "proof/$mode"
    pin=0
    if test "$mode" = stock-old-exec-pin; then pin=1; fi
    env -u XDG_CONFIG_HOME -u XDG_DATA_HOME -u XDG_STATE_HOME -u XDG_CACHE_HOME \
        -u LD_LIBRARY_PATH -u QML_IMPORT_PATH -u QML2_IMPORT_PATH -u QT_PLUGIN_PATH \
        -u LAVENDER_SESSION -u LAVENDER_PREFIX -u XDG_CONFIG_DIRS \
        PATH=/usr/bin:/bin XDG_DATA_DIRS=/usr/local/share:/usr/share XDG_CURRENT_DESKTOP=KDE \
        XDG_RUNTIME_DIR="$(mktemp -d)" PROOF_MODE="proof/$mode" CHECK_OLD_EXEC_PIN="$pin" \
        timeout 60 dbus-run-session -- xvfb-run -a python3 "$HOME/manager-stock-fixture.py" \
        2>&1 | tee "proof/$mode/launcher.log"
done
(cd proof && find . -type f ! -name SHA256SUMS -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS)
