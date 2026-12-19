#!/bin/sh
# Logic test for mytop-lavender-bus-run (tracker #1004), with fake bus tools.
# Usage: sh tests/session/bus-run.sh PATH-TO-mytop-lavender-bus-run
set -eu
wrapper=${1:?path to mytop-lavender-bus-run}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/bin" "$work/run"
LOG=$work/log; : > "$LOG"; export LOG
cat > "$work/bin/dbus-update-activation-environment" <<'FAKE'
#!/bin/sh
printf 'update %s\n' "$*" >> "$LOG"
FAKE
cat > "$work/bin/busctl" <<'FAKE'
#!/bin/sh
# busctl --user --no-pager status NAME
for last; do :; done
if [ "$last" = org.kde.KWin ]; then printf 'PID=4242\nComm=kwin_wayland\n'; exit 0; fi
exit 1
FAKE
chmod +x "$work/bin/"*
export PATH="$work/bin:$PATH" XDG_RUNTIME_DIR=$work/run
export LAVENDER_ACTIVATION_VARS="XDG_CONFIG_HOME XDG_DATA_HOME"
export XDG_CONFIG_HOME=/lav/config XDG_DATA_HOME=/lav/data
export LAVENDER_RESTORE_XDG_CONFIG_HOME=/host/config LAVENDER_RESTORE_XDG_DATA_HOME=/host/data
fail() { printf 'FAIL: %s\n' "$1" >&2; cat "$LOG" >&2; exit 1; }

# Exit status of the session passes through; publish first, restore last.
status=0
sh "$wrapper" sh -c 'exit 3' 2>"$work/err" || status=$?
[ "$status" = 3 ] || fail "exit status $status, wanted 3"
grep -Fq 'org.kde.KWin is already owned by pid 4242 (kwin_wayland)' "$work/err" || fail 'owner of a needed name not reported'
[ "$(sed -n 1p "$LOG")" = 'update XDG_CONFIG_HOME=/lav/config XDG_DATA_HOME=/lav/data' ] || fail 'Lavender directories not published first'
[ "$(sed -n 2p "$LOG")" = 'update XDG_CONFIG_HOME=/host/config XDG_DATA_HOME=/host/data' ] || fail 'host directories not restored'
[ "$(wc -l < "$LOG")" = 2 ] || fail 'unexpected extra bus updates'
[ ! -e "$work/run/lavender/activation-published" ] || fail 'marker left behind'

# A terminated session still restores the host directories.
: > "$LOG"
sh "$wrapper" sleep 30 & pid=$!
for i in 1 2 3 4 5 6 7 8 9 10; do [ -s "$LOG" ] && break; sleep 0.2; done
sleep 0.5
kill -TERM "$pid"
wait "$pid" 2>/dev/null || true
grep -Fq 'update XDG_CONFIG_HOME=/host/config XDG_DATA_HOME=/host/data' "$LOG" || fail 'no restore after SIGTERM'

# No command: refused.
sh "$wrapper" 2>/dev/null && fail 'ran without a command' || [ "$?" = 2 ] || fail 'wrong status without a command'
echo 'bus-run: all cases pass'
