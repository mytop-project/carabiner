#!/bin/sh
# Display layouts across a restart on a real compositor process (tracker #1040, item 03): two headless outputs and
# the native KScreen client on the compositor's private shell connection (a private desktop session; each later
# kscreen-doctor gets a fresh private connection through mytop-private-connect, as a restarted shell does). Never connects to the caller's display or
# uses its configuration. Simulated outputs only: no EDID, no DRM hotplug, no suspend, and no DPMS (the compositor
# blanks DRM panels only, so the blanked-display path is not exercised here).
#  - a two-display layout (order swapped, then one display scaled) is saved and comes back after a restart,
#    position for position, with the scale.
set -eu
compositor=$1
helper=$2
root=$(mktemp -d)
pid=
cleanup() {
    if [ -n "$pid" ]; then
        kill -TERM "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    fi
    rm -rf "$root"
}
trap cleanup EXIT
mkdir -m 700 "$root/runtime" "$root/config" "$root/home"
export DISPLAY_TEST_DIR="$root" DISPLAY_TEST_HELPER="$helper" HOME="$root/home" XDG_RUNTIME_DIR="$root/runtime"
export XDG_CONFIG_HOME="$root/config" WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=2
export WLR_RENDERER=pixman WLR_RENDERER_ALLOW_SOFTWARE=1 QT_QPA_PLATFORM=wayland
export XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=KDE
unset WAYLAND_DISPLAY WAYLAND_SOCKET DISPLAY DBUS_SESSION_BUS_ADDRESS XDG_SESSION_ID
setups="$root/config/mytop/output-setups"
cat > "$root/panel" <<'PANEL'
#!/bin/sh
# The desktop session: the compositor gives it its own admitted Wayland connection.
dir=$DISPLAY_TEST_DIR
log="$dir/$DISPLAY_TEST_MODE.out"
wait_for() {
    i=0
    while ! grep -q "$1" "$dir/config/mytop/output-setups" 2>/dev/null && [ "$i" -lt 100 ]; do
        i=$((i + 1))
        sleep 0.1
    done
}
# One Wayland client per private connection: the first kscreen-doctor uses the one the session started with, and
# the later ones ask for a new one after the previous one has gone.
again() {
    exec 3>&- 4>&-
    unset WAYLAND_SOCKET
    sleep 0.3
    "$DISPLAY_TEST_HELPER" "$@"
}
if [ "$DISPLAY_TEST_MODE" = write ]; then
    {
        kscreen-doctor output.HEADLESS-2.position.0,0 output.HEADLESS-1.position.1280,0 || echo "step 1 failed: $?"
        wait_for 'HEADLESS-1 enabled=1 pos=1280,0'
        again kscreen-doctor output.HEADLESS-2.scale.1.25 || echo "step 2 failed: $?"
        wait_for 'scale=1.25000'
    } > "$log" 2>&1
    status=0
    grep -q 'failed:' "$log" && status=1
else
    kscreen-doctor --json > "$log" 2>&1
    status=$?
fi
printf '%s\n' "$status" > "$dir/$DISPLAY_TEST_MODE.done"
exec sleep 300
PANEL
chmod +x "$root/panel"

run_session() {
    export DISPLAY_TEST_MODE=$1
    "$compositor" --private-desktop-session "$root/panel" > "$root/$1.log" 2>&1 &
    pid=$!
    i=0
    while [ ! -s "$root/$1.done" ] && [ "$i" -lt 300 ]; do
        kill -0 "$pid" 2>/dev/null || break
        i=$((i + 1))
        sleep 0.1
    done
    if [ ! -s "$root/$1.done" ] || [ "$(cat "$root/$1.done")" != 0 ]; then
        echo "The $1 session failed" >&2
        tail -n 80 "$root/$1.log" >&2
        cat "$root/$1.out" >&2 2>/dev/null || true
        cat "$setups" >&2 2>/dev/null || true
        return 1
    fi
    kill -TERM "$pid"
    wait "$pid" || true
    pid=
}

fail() {
    echo "$1" >&2
    echo '--- kscreen-doctor' >&2
    cat "$root/write.out" >&2 2>/dev/null || true
    echo '--- compositor' >&2
    grep -i 'display\|output\|dpms\|kscreen\|scale\|layout' "$root/write.log" | tail -n 80 >&2 || true
    exit 1
}
run_session write
echo '--- saved display setups'
cat "$setups"
grep -q 'HEADLESS-2 enabled=1 pos=0,0 .*scale=1.25000' "$setups" || fail 'The changed display was not saved'
grep -q 'HEADLESS-1 enabled=1 pos=[0-9]*,0 ' "$setups" || fail 'The other display was not saved beside it'
run_session read
if ! python3 - "$root/read.out" "$setups" <<'PY'
import json, re, sys
with open(sys.argv[1]) as f:
    outputs = {o['name']: o for o in json.load(f)['outputs']}
saved = {}
for line in open(sys.argv[2]):
    m = re.match(r'output (\S+) enabled=(\d) pos=(-?\d+),(-?\d+) .*scale=([0-9.]+)', line)
    if m:
        saved[m.group(1)] = (m.group(2) == '1', int(m.group(3)), int(m.group(4)), float(m.group(5)))
for name in ('HEADLESS-1', 'HEADLESS-2'):
    enabled, x, y, scale = saved[name]
    have = outputs[name]
    assert have['enabled'] == enabled, (name, have['enabled'])
    assert (have['pos']['x'], have['pos']['y']) == (x, y), (name, have['pos'], (x, y))
    assert abs(have['scale'] - scale) < 0.001, (name, have['scale'], scale)
assert saved['HEADLESS-2'][1:3] == (0, 0) and saved['HEADLESS-1'][1] > 0, saved
print('Two-display layout (order swapped, one display scaled) restored after a restart:', saved)
PY
then
    echo '--- compositor after the restart' >&2
    grep -i 'display\|output\|kscreen\|scale\|layout' "$root/read.log" | tail -n 80 >&2 || true
    exit 1
fi
