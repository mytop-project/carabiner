#!/bin/bash
# CI only (.github/workflows/session-check.yml, tracker issues #1003 and #1006): start the Lavender session from a
# Fedora 45 package repository that fedora-unstable.yml built, and check it the way a person would see it.
#
#   session-check.sh REPOSITORY_DIR OUT_DIR        (as root, in a registry.fedoraproject.org/fedora:45 container)
#
# Lavender runs nested (its preview profile) inside a headless sway, and the screenshots are of sway's output, so
# nothing in carabiner is opened up for the test (#1006, option A). Checks:
#   session   mytop-session --native-lavender starts; the compositor and plasmashell keep running; the desktop draws
#   settings  carabiner's own OpenSettings call opens Lavender Settings, and it draws
#   manager   the Environment Manager (mytop-containers) opens as an ordinary app, and it draws
#   crash     an ordinary app killed with SIGSEGV leaves the compositor and the shell running (#995)
#   log       no crash or abort line in the session's own log
# and attaches mytop-lavender-diagnose and the session log. Rendering is software (no GPU): this proves the session
# starts and draws, not how it renders. The direct-login path (logind, DRM) is openQA's (#1003, section 4).
set -euo pipefail

repo=$(cd "$1" && pwd)
out=$(mkdir -p "$2" && cd "$2" && pwd)
here=$(cd "$(dirname "$0")" && pwd)

declare -a rows=()
failed=0
record() { # check, result (pass, fail or known), detail
  rows+=("| $1 | $2 | $3 |")
  if [ "$2" = fail ]; then failed=1; fi
}
summary() {
  {
    echo "### Lavender session check (nested in headless sway, Fedora 45)"
    echo
    echo "| Check | Result | Detail |"
    echo "|---|---|---|"
    printf '%s\n' "${rows[@]}"
    echo
    echo "Software rendering on a GPU-less runner: this proves the session starts and draws, not how it renders."
  } | tee "$out/summary.md"
  if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then cat "$out/summary.md" >>"$GITHUB_STEP_SUMMARY"; fi
}

echo "== Install Lavender from $repo (stock Plasma first, as fedora-unstable.yml does)"
# shellcheck source=lavender-lockstep.env
. "$here/lavender-lockstep.env"
# The Cisco OpenH264 mirror often times out from CI runners; nothing here needs it.
dnf() { command dnf --disablerepo=fedora-cisco-openh264 --setopt=retries=10 "$@"; }
if ! {
  dnf -y install sway grim wlrctl wtype ImageMagick procps-ng dbus-daemon dbus-tools systemd util-linux \
    "plasma-workspace-$LAVENDER_DESKTOP_PLASMA" "plasma-desktop-$LAVENDER_DESKTOP_PLASMA" \
    "qt6-qtbase-$LAVENDER_DESKTOP_QT_SERIES.*" "qt6-qtwayland-$LAVENDER_DESKTOP_QT_SERIES.*" &&
  dnf -y --repofrompath="lavender-ci,file://$repo" --setopt=lavender-ci.gpgcheck=0 \
    --setopt=optional_metadata_types=filelists install onii-lavender-desktop
} >"$out/install.log" 2>&1; then
  tail -n 40 "$out/install.log"
  record install fail "dnf could not install onii-lavender-desktop (install.log)"
  summary
  exit 1
fi
record install pass "$(rpm -q onii-lavender-desktop onii-carabiner lavender-session | tr '\n' ' ')"

getcap /usr/bin/sway /usr/bin/mytop-compositor >"$out/file-capabilities.txt" 2>&1 || true
useradd -m lavender-ci
uid=$(id -u lavender-ci)
install -d -m 700 -o lavender-ci -g lavender-ci "/run/user/$uid"
chmod 777 "$out"

# The rest runs as an ordinary user on a private session bus.
set +e
runuser -u lavender-ci -- env -i HOME=/home/lavender-ci USER=lavender-ci LOGNAME=lavender-ci SHELL=/bin/bash \
  PATH=/usr/local/bin:/usr/bin:/bin XDG_RUNTIME_DIR="/run/user/$uid" LANG=C.UTF-8 \
  dbus-run-session -- bash "$here/session-check-user.sh" "$out" >"$out/user.log" 2>&1
status=$?
set -e
# End everything the session left running before the evidence is uploaded.
pkill -u lavender-ci 2>/dev/null || true
sleep 3
pkill -9 -u lavender-ci 2>/dev/null || true
cat "$out/user.log"
du -sh "$out" "$out"/* 2>/dev/null | tail -n 20
if [ -s "$out/rows.txt" ]; then
  while IFS= read -r row; do rows+=("$row"); done <"$out/rows.txt"
fi
if [ "$status" -ne 0 ] || grep -q '| fail |' "$out/rows.txt" 2>/dev/null; then failed=1; fi
summary
exit "$failed"
