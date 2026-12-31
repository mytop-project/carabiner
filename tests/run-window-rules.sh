#!/bin/sh
# Window-rule lifecycle on a real compositor process (tracker #1040, item 02): headless backend, a private desktop
# session that runs a small xdg-shell client, and a kwinrulesrc of its own. Never touches the caller's display or
# configuration. Checks:
#  - ApplyNow sizes the first matching window, then leaves the file;
#  - ForceTemporarily sizes its window and ends (its rule removed) when that window closes;
#  - Remember stores the size the window was left at when it closes, and after the compositor restarts the next
#    window of that app opens at that size.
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

wayland_protocols=$(pkg-config --variable=pkgdatadir wayland-protocols)
wayland-scanner client-header "$wayland_protocols/stable/xdg-shell/xdg-shell.xml" "$root/xdg-shell-client.h"
wayland-scanner private-code "$wayland_protocols/stable/xdg-shell/xdg-shell.xml" "$root/xdg-shell.c"
cc -std=c11 -Wall -Wextra -Werror -I"$root" tests/window_rules_client.c "$root/xdg-shell.c" \
    $(pkg-config --cflags --libs wayland-client) -o "$root/client"

mkdir -m 700 "$root/runtime" "$root/config" "$root/home"
export HOME="$root/home" XDG_RUNTIME_DIR="$root/runtime" XDG_CONFIG_HOME="$root/config" RULES_ROOT="$root"
export WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1 WLR_RENDERER=pixman WLR_RENDERER_ALLOW_SOFTWARE=1
export XDG_SESSION_TYPE=wayland XDG_CURRENT_DESKTOP=KDE
unset WAYLAND_DISPLAY WAYLAND_SOCKET DISPLAY DBUS_SESSION_BUS_ADDRESS XDG_SESSION_ID

cat > "$XDG_CONFIG_HOME/kwinrulesrc" <<'RULES'
[General]
count=3
rules=applynow,temporary,remember

[applynow]
Description=Apply now
wmclass=rules-applynow
wmclassmatch=1
size=300,200
sizerule=5

[temporary]
Description=Force temporarily
wmclass=rules-temporary
wmclassmatch=1
size=320,240
sizerule=6

[remember]
Description=Remember the size
wmclass=rules-remember
wmclassmatch=1
size=400,300
sizerule=4
RULES

# The desktop session: runs the scenario named by $RULES_SCENARIO as ordinary clients, then ends the session.
cat > "$root/session" <<'SESSION'
#!/bin/sh
unset WAYLAND_SOCKET
out="$RULES_ROOT/$RULES_SCENARIO.out"
: > "$out"
if [ "$RULES_SCENARIO" = first ]; then
    "$RULES_ROOT/client" rules-applynow >> "$out" 2>&1
    "$RULES_ROOT/client" rules-applynow >> "$out" 2>&1
    "$RULES_ROOT/client" rules-temporary >> "$out" 2>&1
    "$RULES_ROOT/client" rules-remember 420 310 >> "$out" 2>&1
else
    "$RULES_ROOT/client" rules-remember >> "$out" 2>&1
fi
printf 'done\n' >> "$out"
sleep 0.5
SESSION
chmod +x "$root/session"

run_session() {
    export RULES_SCENARIO=$1
    "$compositor" --private-desktop-session "$root/session" > "$root/$1.log" 2>&1 &
    pid=$!
    i=0
    while ! grep -q '^done$' "$root/$1.out" 2>/dev/null && [ "$i" -lt 300 ]; do
        kill -0 "$pid" 2>/dev/null || break
        i=$((i + 1))
        sleep 0.1
    done
    kill -TERM "$pid" 2>/dev/null || true
    wait "$pid" 2>/dev/null || true
    pid=
    if ! grep -q '^done$' "$root/$1.out" 2>/dev/null; then
        echo "The $1 session did not finish" >&2
        cat "$root/$1.log" >&2
        cat "$root/$1.out" >&2 2>/dev/null || true
        exit 1
    fi
}

fail() {
    echo "$1" >&2
    echo "--- kwinrulesrc" >&2
    cat "$XDG_CONFIG_HOME/kwinrulesrc" >&2
    for f in "$root"/*.out; do echo "--- $f" >&2; cat "$f" >&2; done
    for f in "$root"/*.log; do echo "--- $f" >&2; tail -n 60 "$f" >&2; done
    exit 1
}

run_session first
sed -n 1p "$root/first.out" | grep -qx 'configured 300 200' || fail 'ApplyNow did not size the first window 300x200'
sed -n 2p "$root/first.out" | grep -qx 'configured 300 200' && fail 'ApplyNow acted on a second window'
grep -q '^\[applynow\]' "$XDG_CONFIG_HOME/kwinrulesrc" && fail 'The used ApplyNow rule is still in kwinrulesrc'
sed -n 3p "$root/first.out" | grep -qx 'configured 320 240' || fail 'ForceTemporarily did not size its window 320x240'
grep -q '^\[temporary\]' "$XDG_CONFIG_HOME/kwinrulesrc" && fail 'The ForceTemporarily rule outlived its window'
sed -n 4p "$root/first.out" | grep -qx 'configured 400 300' || fail 'Remember did not size the first window 400x300'
grep -qx 'size=420,310' "$XDG_CONFIG_HOME/kwinrulesrc" || fail 'Remember did not store the size the window was left at'
grep -qx 'rules=remember' "$XDG_CONFIG_HOME/kwinrulesrc" || fail '[General] rules= was not updated'

run_session second
sed -n 1p "$root/second.out" | grep -qx 'configured 420 310' \
    || fail 'After a restart the remembered size 420x310 was not applied'
echo 'Window rules: ApplyNow used once, ForceTemporarily ended with its window, Remember kept across a restart'
