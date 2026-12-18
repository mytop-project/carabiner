#!/bin/sh
# Logic test for exec_in_user_manager in session/mytop-session (tracker #994).
# Uses fake systemd-run and dbus-run-session; it cannot prove cgroup behaviour.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
script=$here/../../session/mytop-session
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/bin"
sed -n '/^# begin user-scope$/,/^# end user-scope$/p' "$script" > "$work/fn.sh"
grep -q exec_in_user_manager "$work/fn.sh"

# systemd-run records its arguments; "probe_fail" makes the probe fail.
cat > "$work/bin/systemd-run" <<'FAKE'
#!/bin/sh
printf 'systemd-run %s\n' "$*" >> "$LOG"
if [ "$*" = "--user --scope --quiet --collect true" ]; then
    [ "${FAKE_PROBE:-ok}" = ok ] && exit 0
    exit 1
fi
while [ "$1" != "--" ]; do shift; done
shift
exec "$@"
FAKE
cat > "$work/bin/dbus-run-session" <<'FAKE'
#!/bin/sh
printf 'dbus-run-session scoped=%s\n' "${MYTOP_SESSION_SCOPED:-no}" >> "$LOG"
FAKE
chmod +x "$work/bin/"*
fail() { printf 'FAIL: %s\n' "$1" >&2; cat "$LOG" >&2 2>/dev/null || true; exit 1; }

run() { # run NAME CGROUP_CONTENT [ENV...]
    name=$1; content=$2; shift 2
    LOG=$work/$name.log; : > "$LOG"
    printf '%s\n' "$content" > "$work/$name.cgroup"
    (
        export LOG MYTOP_PROC_CGROUP="$work/$name.cgroup"
        for kv in "$@"; do export "$kv"; done
        PATH=${TEST_PATH:-$work/bin:$PATH}; export PATH
        . "$work/fn.sh"
        exec_in_user_manager dbus-run-session -- compositor
    ) || fail "$name exited non-zero"
    printf '%s\n' "$LOG"
}

login='0::/user.slice/user-1000.slice/session-3.scope'
inuser='0::/user.slice/user-1000.slice/user@1000.service/app.slice/x.scope'

# 1. A login scope gets the session moved into the user manager.
log=$(run login "$login")
grep -q -- 'systemd-run --user --scope --quiet --collect --slice=session.slice --unit=lavender-session-[0-9]* --property=Delegate=yes -- dbus-run-session -- compositor' "$log" || fail 'login: no scoped start'
grep -q 'dbus-run-session scoped=1' "$log" || fail 'login: command did not run scoped'

# 2. Already inside the user manager: no wrapping.
log=$(run inuser "$inuser")
[ "$(grep -c systemd-run "$log")" = 0 ] || fail 'inuser: wrapped again'
grep -q 'dbus-run-session scoped=no' "$log" || fail 'inuser: command did not run'

# 3. Opt-out.
log=$(run optout "$login" MYTOP_LAVENDER_NO_SCOPE=1)
[ "$(grep -c systemd-run "$log")" = 0 ] || fail 'optout: wrapped'
grep -q 'dbus-run-session' "$log" || fail 'optout: command did not run'

# 4. Never nest twice.
log=$(run twice "$login" MYTOP_SESSION_SCOPED=1)
[ "$(grep -c systemd-run "$log")" = 0 ] || fail 'twice: wrapped'

# 5. Probe failure: warn and still start the session.
log=$(run probe "$login" FAKE_PROBE=fail 2>"$work/probe.err")
grep -q 'dbus-run-session scoped=no' "$log" || fail 'probe: session did not start'
grep -q 'could not reach the user service manager' "$work/probe.err" || fail 'probe: no warning'
[ "$(grep -c -- '--slice' "$log")" = 0 ] || fail 'probe: still wrapped'

# 6. No systemd-run at all.
mkdir "$work/bare"; cp "$work/bin/dbus-run-session" "$work/bare/"
log=$(run nosystemd "$login" "TEST_PATH=$work/bare")
grep -q 'dbus-run-session scoped=no' "$log" || fail 'nosystemd: session did not start'

echo 'user-scope: all cases pass'
