#!/bin/sh
# Exercise the native KScreen client on the compositor's existing private shell
# connection. Never connect to the caller's display or use its configuration.
set -eu
compositor=$1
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
export MYTOP_SCALE_DIR="$root" HOME="$root/home" XDG_RUNTIME_DIR="$root/runtime"
export XDG_CONFIG_HOME="$root/config" WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1
export WLR_RENDERER=pixman WLR_RENDERER_ALLOW_SOFTWARE=1 QT_QPA_PLATFORM=wayland
export XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=KDE
unset WAYLAND_DISPLAY WAYLAND_SOCKET DISPLAY DBUS_SESSION_BUS_ADDRESS XDG_SESSION_ID
cat > "$root/panel" <<'PANEL'
#!/bin/sh
# The compositor gives the shell its own admitted Wayland connection.
if [ "$MYTOP_SCALE_MODE" = write ]; then
    kscreen-doctor output.1.scale.1.75 > "$MYTOP_SCALE_DIR/$MYTOP_SCALE_MODE.out" 2>&1
else
    kscreen-doctor --json > "$MYTOP_SCALE_DIR/$MYTOP_SCALE_MODE.out" 2>&1
fi
printf '%s\n' "$?" > "$MYTOP_SCALE_DIR/$MYTOP_SCALE_MODE.done"
# Keep the shell connected until the isolated compositor is stopped.
exec sleep 300
PANEL
chmod +x "$root/panel"
run_session() {
    export MYTOP_SCALE_MODE=$1
    "$compositor" --shell-panel "$root/panel" > "$root/$1.log" 2>&1 &
    pid=$!
    i=0
    while [ ! -s "$root/$1.done" ] && [ "$i" -lt 150 ]; do
        kill -0 "$pid" 2>/dev/null || break
        i=$((i + 1))
        sleep 0.1
    done
    if [ ! -s "$root/$1.done" ] || [ "$(cat "$root/$1.done")" != 0 ]; then
        cat "$root/$1.log" >&2
        cat "$root/$1.out" >&2 2>/dev/null || true
        return 1
    fi
    if [ "$1" = write ]; then
        i=0
        while [ ! -s "$root/config/mytop/output-setups" ] && [ "$i" -lt 100 ]; do
            i=$((i + 1))
            sleep 0.1
        done
        grep -q 'scale=1.75000' "$root/config/mytop/output-setups"
    fi
    kill -TERM "$pid"
    wait "$pid"
    pid=
}
run_session write
run_session read
python3 - "$root/read.out" <<'PY'
import json, sys
with open(sys.argv[1]) as f:
    outputs = json.load(f)['outputs']
assert len(outputs) == 1 and outputs[0]['name'] == 'HEADLESS-1', outputs
assert abs(outputs[0]['scale'] - 1.75) < 0.001, outputs[0]['scale']
print('Native KScreen scale saved and restored after compositor restart: 1.75')
PY
