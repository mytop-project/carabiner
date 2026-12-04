#!/bin/bash
# End-to-end check of the clipboard path the shell's Klipper relies on. In a
# private desktop session the data-control globals are visible only to the
# shell's own connection, and Klipper runs inside plasmashell, so the test is:
# a normal client sets the clipboard and Klipper (over D-Bus) must see it, then
# Klipper sets it and a normal client must read it back.
#
# Needs wl-copy and wl-paste (wl-clipboard) and a running plasmashell. A client
# that sets the selection through wl_data_device may need keyboard focus; if
# the first direction fails with no value, focus a window and run it again.
set -u
BUS="busctl --user"
KLIPPER=(org.kde.klipper /klipper org.kde.klipper.klipper)

die() { echo "FAIL: $*" >&2; exit 1; }
command -v wl-copy >/dev/null && command -v wl-paste >/dev/null || die "wl-clipboard is not installed"
$BUS status org.kde.klipper >/dev/null 2>&1 || die "org.kde.klipper has no owner (plasmashell not running?)"

token="clipboard-probe-$$-$RANDOM"
printf '%s' "$token" | wl-copy || die "wl-copy failed"
sleep 1
got=$($BUS call "${KLIPPER[@]}" getClipboardContents 2>&1 | sed -n 's/^s "\(.*\)"$/\1/p')
[ "$got" = "$token" ] || die "klipper did not see the client's clipboard (saw: '$got')"
echo "client -> klipper: ok"

back="clipboard-probe-back-$$-$RANDOM"
$BUS call "${KLIPPER[@]}" setClipboardContents s "$back" >/dev/null || die "setClipboardContents failed"
sleep 1
read_back=$(wl-paste --no-newline 2>&1)
[ "$read_back" = "$back" ] || die "client did not read klipper's clipboard (read: '$read_back')"
echo "klipper -> client: ok"
echo "PASS"
