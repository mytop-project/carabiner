#!/bin/bash
# End-to-end check of the compositor's org.kde.kglobalaccel service: registers
# a shortcut over the session bus, waits for the compositor to announce it when
# the key is pressed, and reports PASS or FAIL. It proves activation, not just
# registration, because the signal can only come from a real key event.
#
# Run it inside the session whose bus and compositor are under test. Press
# Ctrl+Alt+F12 yourself, or set KGA_PROBE_INJECT to a command that types it
# (for example a virtual-keyboard helper); the command runs once the shortcut is
# registered. KGA_PROBE_TIMEOUT is the wait in seconds (default 20).
#
# Qt key code used: Ctrl (0x04000000) | Alt (0x08000000) | F12 (0x0100003b).
set -u
KEY=218103867
COMPONENT=mytop.probe
ACTION=ping
TIMEOUT=${KGA_PROBE_TIMEOUT:-20}
BUS="busctl --user"

die() { echo "FAIL: $*" >&2; exit 1; }
$BUS status org.kde.kglobalaccel >/dev/null 2>&1 || die "org.kde.kglobalaccel has no owner"

out=$(mktemp)
trap 'kill "$mon" 2>/dev/null; rm -f "$out"' EXIT
$BUS monitor --match "type='signal',interface='org.kde.kglobalaccel.Component'" >"$out" 2>&1 &
mon=$!
sleep 1

$BUS call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel doRegister as 4 \
    "$COMPONENT" "$ACTION" "Mytop probe" "Ping" >/dev/null || die "doRegister failed"
kept=$($BUS call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel setShortcutKeys \
    'asa(ai)u' 4 "$COMPONENT" "$ACTION" "Mytop probe" "Ping" 1 4 $KEY 0 0 0 0) \
    || die "setShortcutKeys failed (wire format?)"
case "$kept" in *"$KEY"*) ;; *) die "the host did not keep the key: $kept" ;; esac
echo "registered $COMPONENT/$ACTION on Ctrl+Alt+F12"

if [ -n "${KGA_PROBE_INJECT:-}" ]; then
    sh -c "$KGA_PROBE_INJECT"
else
    echo "press Ctrl+Alt+F12 within ${TIMEOUT}s"
fi

pressed=no
released=no
for _ in $(seq 1 "$TIMEOUT"); do
    grep -q "globalShortcutPressed" "$out" && pressed=yes
    grep -q "globalShortcutReleased" "$out" && released=yes
    [ $pressed = yes ] && [ $released = yes ] && break
    sleep 1
done

$BUS call org.kde.kglobalaccel /kglobalaccel org.kde.KGlobalAccel unRegister as 4 \
    "$COMPONENT" "$ACTION" "Mytop probe" "Ping" >/dev/null 2>&1

if [ $pressed = yes ] && [ $released = yes ]; then
    echo "PASS: globalShortcutPressed and globalShortcutReleased were announced"
    exit 0
fi
echo "FAIL: pressed=$pressed released=$released"
exit 1
