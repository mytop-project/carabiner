#!/bin/bash
# CI only: the part of packaging/session-check.sh that runs as the test user, on a private session bus
# (dbus-run-session). Writes one table row per check to OUT/rows.txt; screenshots and logs to OUT.
set -uo pipefail

out=$1
rows="$out/rows.txt"
: >"$rows"
me=$(id -u)
row() { # check, result, detail
  printf '| %s | %s | %s |\n' "$1" "$2" "$3" >>"$rows"
  printf '%s: %s (%s)\n' "$1" "$2" "$3"
}
wait_for() { # seconds, command...
  local seconds=$1
  shift
  for _ in $(seq 1 "$seconds"); do
    if "$@" >/dev/null 2>&1; then return 0; fi
    sleep 1
  done
  return 1
}
shot() { grim "$1" 2>>"$out/grim.log"; }
colours() { identify -format '%k' "$1" 2>/dev/null || echo 0; }
# How many pixels differ between two screenshots.
changed() { compare -metric AE "$1" "$2" null: 2>&1 | awk '{ printf "%d\n", $1 }'; }
alive() { kill -0 "$1" 2>/dev/null; }
# Run a program in the session's own environment (the shell's), in its own process group. The shell itself reaches
# the compositor through a private socket on a file descriptor (WAYLAND_SOCKET); an ordinary app gets the
# compositor's public socket instead.
in_session() {
  local vars=() keep=() var
  mapfile -d '' vars <"/proc/$shell_pid/environ"
  for var in "${vars[@]}"; do
    case $var in WAYLAND_SOCKET=* | WAYLAND_DISPLAY=*) ;; *) keep+=("$var") ;; esac
  done
  setsid env -i "${keep[@]}" "WAYLAND_DISPLAY=$lavender_socket" "$@" &
}
# A window opened if the screen changed by at least 1% after it started.
judge_window() { # check, before.png, after.png, process still running (yes or no), log
  local check=$1 before=$2 after=$3 running=$4 log=$5 pixels
  pixels=$(changed "$before" "$after")
  if [ "$running" = yes ] && [ "${pixels:-0}" -gt 20736 ]; then
    row "$check" pass "window opened and drew ($pixels pixels changed, $(colours "$after") colours)"
  else
    row "$check" fail "running: $running, $pixels pixels changed; $(tail -n 3 "$log" 2>/dev/null | tr '\n' ' ' | cut -c1-200)"
  fi
}

echo "== Headless sway as the test desktop"
printf 'output HEADLESS-1 resolution 1920x1080\ndefault_border none\n' >"$XDG_RUNTIME_DIR/sway.conf"
WLR_BACKENDS=headless WLR_RENDERER=pixman WLR_LIBINPUT_NO_DEVICES=1 \
  sway -c "$XDG_RUNTIME_DIR/sway.conf" >"$out/sway.log" 2>&1 &
socket=
for _ in $(seq 1 50); do
  socket=$(find "$XDG_RUNTIME_DIR" -maxdepth 1 -type s -name 'wayland-*' ! -name '*.lock' -printf '%f\n' | head -n1)
  [ -n "$socket" ] && break
  sleep 0.2
done
if [ -z "$socket" ]; then
  tail -n 30 "$out/sway.log"
  row session fail "the test desktop (sway) did not start; $(grep -v '^$' "$out/sway.log" | tail -n 3 | tr '\n' ' ' | tr '|' '/' | cut -c1-240)"
  exit 1
fi
export WAYLAND_DISPLAY=$socket
# A pointer and a keyboard exist once, as on a desktop with a mouse and keyboard.
wlrctl pointer move 1 1
wtype -k Shift_L
shot "$out/0-empty.png"

echo "== Lavender, nested"
# Lavender picks the Wayland backend from the parent display; it renders in software on this runner.
export WLR_RENDERER=pixman
mytop-session --native-lavender >"$out/session.log" 2>&1 &
session_pid=$!
shell_pid=
if wait_for 300 pgrep -u "$me" -f '/usr/lib/lavender/bin/plasmashell'; then
  shell_pid=$(pgrep -u "$me" -n -f '/usr/lib/lavender/bin/plasmashell')
fi
# The kernel keeps 15 characters of a process name: mytop-compositor reads as mytop-composito.
compositor_pid=$(pgrep -u "$me" -n '^mytop-composit' || true)
if [ -z "$shell_pid" ] || [ -z "$compositor_pid" ]; then
  row session fail "compositor ${compositor_pid:-not running}, plasmashell ${shell_pid:-not running} after 300 s; $(tail -n 4 "$out/session.log" | tr '\n' ' ' | cut -c1-240)"
  exit 1
fi
# Lavender's own public socket: the one in the runtime directory that is not the test desktop's.
# carabiner also opens wayland-N.compartments for compartment views; ordinary apps use plain wayland-N.
lavender_socket=$(find "$XDG_RUNTIME_DIR" -maxdepth 1 -type s -regextype posix-extended -regex '.*/wayland-[0-9]+' \
  ! -name "$socket" -printf '%f\n' | head -n1)
echo "Lavender's socket: ${lavender_socket:-none found}"
sleep 30
shot "$out/1-desktop.png"
if alive "$compositor_pid" && alive "$shell_pid"; then
  judge_window session "$out/0-empty.png" "$out/1-desktop.png" yes "$out/session.log"
else
  row session fail "the compositor or plasmashell exited after starting; $(tail -n 4 "$out/session.log" | tr '\n' ' ' | cut -c1-240)"
  exit 1
fi

echo "== Lavender Settings, through carabiner's OpenSettings call"
bus=$(tr '\0' '\n' <"/proc/$compositor_pid/environ" | sed -n 's/^DBUS_SESSION_BUS_ADDRESS=//p' | head -n1)
bus=${bus:-$DBUS_SESSION_BUS_ADDRESS}
DBUS_SESSION_BUS_ADDRESS=$bus busctl --user call org.mytop.Carabiner /org/mytop/Carabiner org.mytop.Carabiner \
  OpenSettings s "" >"$out/settings-call.log" 2>&1
if wait_for 90 pgrep -u "$me" -f '^/usr/bin/lavender-settings'; then
  sleep 10
  shot "$out/2-settings.png"
  judge_window settings "$out/1-desktop.png" "$out/2-settings.png" yes "$out/session.log"
  pkill -u "$me" -f '^/usr/bin/lavender-settings'
  sleep 3
else
  row settings fail "lavender-settings did not start; call: $(tr '\n' ' ' <"$out/settings-call.log" | cut -c1-200)"
fi

echo "== Environment Manager, as an ordinary app"
shot "$out/2b-before-manager.png"
in_session /usr/bin/mytop-containers >"$out/manager.log" 2>&1
manager_pid=$!
sleep 25
running=no
if pgrep -g "$manager_pid" >/dev/null 2>&1; then running=yes; fi
shot "$out/3-manager.png"
judge_window manager "$out/2b-before-manager.png" "$out/3-manager.png" "$running" "$out/manager.log"
kill -- "-$manager_pid" 2>/dev/null
sleep 3

echo "== An app crash leaves the session running (#995)"
in_session dolphin >"$out/dolphin.log" 2>&1
dolphin_group=$!
if wait_for 40 pgrep -g "$dolphin_group" -x dolphin; then
  sleep 5
  kill -SEGV "$(pgrep -g "$dolphin_group" -n -x dolphin)"
  sleep 15
  if alive "$compositor_pid" && alive "$shell_pid"; then
    row crash pass "dolphin killed with SIGSEGV; compositor and plasmashell still running 15 s later"
  else
    row crash fail "after dolphin's SIGSEGV: compositor $(alive "$compositor_pid" && echo running || echo gone), plasmashell $(alive "$shell_pid" && echo running || echo gone)"
  fi
else
  row crash fail "dolphin did not start; $(tail -n 3 "$out/dolphin.log" | tr '\n' ' ' | cut -c1-200)"
fi
shot "$out/4-after-crash.png"

echo "== Diagnose and the session's own log"
diagnose=$(rpm -ql lavender-session 2>/dev/null | grep -m1 '/mytop-lavender-diagnose$')
if [ -n "$diagnose" ] && [ -n "$shell_pid" ] && [ -d "/proc/$shell_pid" ]; then
  mapfile -d '' vars <"/proc/$shell_pid/environ"
  timeout 90 env -i "${vars[@]}" "$diagnose" >"$out/diagnose.txt" 2>&1
fi
state_log=$HOME/.local/state/lavender-session.log
[ -r "$state_log" ] && cp "$state_log" "$out/lavender-session.log"
crash_lines=$(cat "$out/session.log" "$state_log" 2>/dev/null | grep -i -E 'crash|abort|segmentation' | grep -v -i dolphin | head -n 5)
if [ -n "$crash_lines" ]; then
  row log fail "$(printf '%s' "$crash_lines" | tr '\n' ';' | tr '|' '/' | cut -c1-240)"
else
  row log pass "no crash or abort line in the session log"
fi

kill "$session_pid" 2>/dev/null
exit 0
