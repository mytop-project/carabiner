#!/usr/bin/bash
# Only in a disposable Fedora Actions job after installing the desktop via DNF.
set -euo pipefail
mkdir -p proof
cp repository/source-revisions.txt proof/
rpm -q onii-lavender-desktop lavender-session lavender-containers rainbow-environment-tools rainbow-virtd rainbow-virtd-vm qt6-qtbase qt6-qtdeclarative | tee proof/installed.txt
rpm -qR onii-lavender-desktop lavender-containers > proof/requires.txt
rpm -V lavender-containers rainbow-environment-tools

entry=mytop-containers.desktop
private=/usr/lib/lavender/share/applications/$entry
system=/usr/share/applications/$entry
test "$(rpm -qf --qf '%{NAME}' "$private")" = lavender-containers
test "$(rpm -qf --qf '%{NAME}' "$system")" = rainbow-environment-tools
grep -Fx 'Exec=/usr/bin/rainbow-environment-manager' "$private"
grep -Fx 'Exec=/usr/bin/mytop-containers' "$private"
grep -Fx 'Exec="/usr/bin/mytop-containers"' "$system"
test -x /usr/bin/mytop-containers

dnf -y install xorg-x11-server-Xvfb xorg-x11-xauth dbus-daemon xdotool python3-gobject python3-pillow dejavu-sans-fonts
export HOME="$(mktemp -d)" XDG_RUNTIME_DIR="$(mktemp -d)"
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
timeout 60 dbus-run-session -- xvfb-run -a python3 controls/lavender-containers/tests/installed-manager.py 2>&1 | tee proof/launcher.log
(cd proof && sha256sum *.txt *.log *.png > SHA256SUMS)
