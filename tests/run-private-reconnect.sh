#!/bin/sh
# A restarted shell gets the private connection back (tracker #1031, #1040) on a real compositor process: headless
# backend, a private desktop session script standing in for lavender-session's supervisor. Never touches the
# caller's display or configuration. Checks:
#  - the first private connection sees the shell-only globals (taskbar window list, workspaces);
#  - after it closes, mytop-private-connect gets a new private connection that sees them again;
#  - while a private client is connected, a request is refused and the command runs on the public socket;
#  - after 3 connections given within 60 s, the next request is refused.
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

cc -std=c11 -Wall -Wextra -Werror tests/globals_client.c $(pkg-config --cflags --libs wayland-client) -o "$root/globals"

mkdir -m 700 "$root/runtime" "$root/config" "$root/home"
export HOME="$root/home" XDG_RUNTIME_DIR="$root/runtime" XDG_CONFIG_HOME="$root/config"
export RECONNECT_ROOT="$root" RECONNECT_HELPER="$helper"
export WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 WLR_RENDERER=pixman WLR_RENDERER_ALLOW_SOFTWARE=1
export XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=KDE
unset WAYLAND_DISPLAY WAYLAND_SOCKET DISPLAY DBUS_SESSION_BUS_ADDRESS XDG_SESSION_ID MYTOP_PRIVATE_RECONNECT_FD

cat > "$root/session" <<'SESSION'
#!/bin/sh
r=$RECONNECT_ROOT
printf '%s\n' "${MYTOP_PRIVATE_RECONNECT_FD:-none}" > "$r/channel"
# The first shell, on the private connection the compositor started the session with.
"$r/globals" > "$r/1.txt" 2> "$r/1.err"
# Later starts must not hold the first connection (as lavender-session's supervisor does).
exec 3>&- 4>&-
unset WAYLAND_SOCKET
sleep 0.3
# The restarted shell (given 1 of 3).
"$RECONNECT_HELPER" "$r/globals" > "$r/2.txt" 2> "$r/2.err"
sleep 0.3
# A shell that holds its private connection (given 2 of 3) while another asks.
"$RECONNECT_HELPER" "$r/globals" 1500 > "$r/3.txt" 2> "$r/3.err" &
holder=$!
sleep 0.5
"$RECONNECT_HELPER" "$r/globals" > "$r/4.txt" 2> "$r/4.err"
wait "$holder"
sleep 0.3
# Given 3 of 3, then refused.
"$RECONNECT_HELPER" "$r/globals" > "$r/5.txt" 2> "$r/5.err"
sleep 0.3
"$RECONNECT_HELPER" "$r/globals" > "$r/6.txt" 2> "$r/6.err"
printf 'done\n' > "$r/done"
SESSION
chmod +x "$root/session"

"$compositor" --private-desktop-session "$root/session" > "$root/compositor.log" 2>&1 &
pid=$!
i=0
while [ ! -s "$root/done" ] && [ "$i" -lt 300 ]; do
    kill -0 "$pid" 2>/dev/null || break
    i=$((i + 1))
    sleep 0.1
done
wait "$pid" 2>/dev/null || true
pid=

show() {
    echo "$1" >&2
    for n in 1 2 3 4 5 6; do
        echo "--- connection $n" >&2
        cat "$root/$n.txt" "$root/$n.err" >&2 2>/dev/null || true
    done
    echo '--- compositor' >&2
    tail -n 60 "$root/compositor.log" >&2
    exit 1
}
[ -s "$root/done" ] || show 'The session did not finish'
[ "$(cat "$root/channel")" = 5 ] || show "The desktop session got no reconnection channel ($(cat "$root/channel"))"
private() { grep -qx zwlr_foreign_toplevel_manager_v1 "$1" && grep -qx ext_workspace_manager_v1 "$1"; }
public() { grep -qx wl_compositor "$1" && ! grep -qx zwlr_foreign_toplevel_manager_v1 "$1" && ! grep -qx ext_workspace_manager_v1 "$1"; }
private "$root/1.txt" || show 'The first private connection did not see the taskbar and workspaces'
private "$root/2.txt" || show 'The restarted shell did not get the private globals back'
private "$root/3.txt" || show 'The second reconnection did not get the private globals'
public "$root/4.txt" || show 'A request while a private client was connected was not refused'
grep -q 'still connected' "$root/4.err" || show 'The refusal did not say a private client is connected'
private "$root/5.txt" || show 'The third reconnection within 60 s did not get the private globals'
public "$root/6.txt" || show 'The fourth reconnection within 60 s was not refused'
grep -q 'private connections were given' "$root/6.err" || show 'The refusal did not name the limit'
grep -q 'Gave the desktop session a new private Wayland connection' "$root/compositor.log" \
    || show 'The compositor did not log the new private connection'
echo 'Private connection given back to a restarted shell; refused while connected and past 3 within 60 s'
