#!/bin/bash
# Invoked under runuser and dbus-run-session by the existing CI installer.
set -eu
ulimit -c 0
out=$1
cd "$out"
stage=packages
nested=()
row() { printf '| %s | %s | %s |\n' "$@" | tee -a rows.txt; }
finish() {
    local status=$? tool
    set +e
    if (( status )); then row "$stage" fail "see user.log"; fi
    ps -u "$UID" -o pid,ppid,stat,comm > processes.txt
    echo "== processes and threads by name (top 15)"
    ps -L -u "$UID" -o comm= | sort | uniq -c | sort -rn | head -n 15
    echo "== user process limit: $(ulimit -u)"
    echo "== parents of defunct processes"
    ps -u "$UID" -o ppid=,stat= | awk '$2 ~ /^Z/ {print $1}' | sort | uniq -c | sort -rn | head -n 5 |
        while read -r count parent; do printf '%s defunct under %s: %s\n' "$count" "$parent" "$(ps -o args= -p "$parent" | cut -c1-160)"; done
    for tool in diagnose power-check; do
        timeout 90 env -i "${nested[@]}" "/usr/share/mytop-session/mytop-lavender-$tool" > "$tool.txt" 2>&1
        row "$tool" info "exit $? (see $tool.txt)"
    done
    find "$HOME" -name lavender-session.log -type f -exec cp {} . \;
    if (( status )); then
        # Artifacts can't always be fetched by whoever reads the run, so print the tail of each log.
        for f in session.log lavender-session.log sway.log panel.log; do
            [ -f "$f" ] && { echo "== last lines of $f"; tail -n 60 "$f"; }
        done
        find "$HOME/.local/state/lavender-autostart" -name '*.log' -type f 2>/dev/null | while read -r f; do
            echo "== last lines of $f"; tail -n 30 "$f"
        done
    fi
    exit "$status"
}
trap finish EXIT
(( UID != 0 ))
for package in onii-carabiner rainbow-session-common lavender-session onii-lavender-desktop rainbow-environment-manager; do
    [[ $(rpm -q --qf '%{RELEASE}' "$package") == "$(cat release)" ]]
done
wait_for() {
    local end=$((SECONDS + $1))
    shift
    until "$@"; do
        (( SECONDS < end )) || return 1
        sleep 1
    done
}
stage=sway
printf 'output HEADLESS-1 resolution 1920x1080\ndefault_border none\n' > sway.conf
export WLR_RENDERER=pixman
WLR_BACKENDS=headless WLR_LIBINPUT_NO_DEVICES=1 sway -c "$PWD/sway.conf" > sway.log 2>&1 &
parent=$!
ready() {
    outer=$(find "$XDG_RUNTIME_DIR" -maxdepth 1 -type s -name 'wayland-[0-9]*' ! -name '*.*' -printf '%f\n')
    [[ $outer =~ ^wayland-[0-9]+$ ]]
}
wait_for 30 ready
export WAYLAND_DISPLAY=$outer
wlrctl pointer move 1 1
wtype -k Shift_L
shot() {
    kill -0 "$parent"
    WAYLAND_DISPLAY=$outer grim -o HEADLESS-1 "$1.png"
}
drawn() {
    local pixels rc=0
    pixels=$(compare -metric AE "$1.png" "$2.png" null: 2>&1) || rc=$?
    [[ $rc == 1 ]] && awk -v n="$pixels" 'BEGIN {exit !(n+0 > 20736)}' || return 1
    echo "$2 changed $pixels pixels"
}
shot empty
stage=session
set -x
mytop-session --native-lavender > session.log 2>&1 &
wait_for 300 pgrep -u "$UID" -x 'lavender-shell|plasmashell'
shell=$(pgrep -nu "$UID" -x 'lavender-shell|plasmashell')
comp=$(pgrep -nu "$UID" '^mytop-composit')
while IFS= read -r -d '' var; do
    case $var in WAYLAND_SOCKET=*|WAYLAND_DISPLAY=*) continue ;; esac
    nested+=("$var")
done < "/proc/$shell/environ"
# Clients use the shell's private bus and socket. Only grim uses the parent.
display=$(find "$XDG_RUNTIME_DIR" -maxdepth 1 -type s -name 'wayland-[0-9]*' ! -name '*.*' ! -name "$outer" -printf '%f\n')
[[ $display =~ ^wayland-[0-9]+$ ]]
nested+=("WAYLAND_DISPLAY=$display")
client=(env -i "${nested[@]}")
bus=("${client[@]}" busctl --user --timeout=5 --auto-start=no call)
panel() {
    kill -0 "$comp" "$shell" && grep -q "^mytop-composit" "/proc/$comp/comm" && grep -Eqx 'lavender-shell|plasmashell' "/proc/$shell/comm" &&
        "${bus[@]}" com.oniimediaworks.lavender-shell /PlasmaShell org.kde.PlasmaShell evaluateScript s 'print(panels().length)' | tee -a panel.log | grep -Eq '^s "[1-9][0-9]*'
}
sleep 30
shot desktop
drawn empty desktop
wait_for 30 panel || row panel fail "no confirmed live panel (see panel.log)"
kill -0 "$comp" "$shell"
set +x
row session pass "compositor $comp and plasmashell $shell"
stage=tray
# Report only: what the panel and its system tray hold, and why a tray widget such as the battery is
# missing (tracker #1013, "the power widget is still gone").
(
    set +e
    echo "== panels and their widgets"
    "${bus[@]}" com.oniimediaworks.lavender-shell /PlasmaShell org.kde.PlasmaShell evaluateScript s \
        'panels().forEach(p => print(p.id + ": " + p.widgets().map(w => w.type).join(", ")))'
    echo "== tray plasmoids installed"
    for d in /usr/share/plasma/plasmoids /usr/lib/lavender/share/plasma/plasmoids; do
        [ -d "$d" ] && grep -l '"X-Plasma-NotificationArea": *"true"' "$d"/*/metadata.json 2>/dev/null | sed 's|/metadata.json||'
    done
    rpm -qf /usr/share/plasma/plasmoids/org.kde.plasma.battery 2>&1
    rpm -q plasma-workspace powerdevil onii-lavender-power 2>&1
    echo "== system tray config"
    find "$HOME" -name '*appletsrc' -print -exec grep -n -E '^\[|plugin=|extraItems|knownItems|hiddenItems|shownItems' {} \;
    echo "== shell messages about the tray and battery"
    find "$HOME" -name lavender-session.log -type f -exec grep -h -i -E 'battery|systemtray|systray|batterymonitor|powerdevil|PowerManagement|notificationarea' {} + |
        sed -E 's/[0-9]{2}:[0-9]{2}:[0-9]{2}(\.[0-9]+)?//g' | sort | uniq -c | sort -rn | head -60
    grep -h -i -E 'battery|systemtray|systray|batterymonitor' session.log | sort | uniq -c | sort -rn | head -40
    echo "== battery widget code loaded by the shell (before starting the power daemon)"
    grep -c -E 'batterymonitor|org.kde.plasma.private.battery' "/proc/$shell/maps"
    echo "== start lavender-powerd in this session (a nested preview leaves it out on purpose)"
    "${client[@]}" /usr/libexec/lavender-powerd > powerd.log 2>&1 &
    powerd=$!
    sleep 25
    if kill -0 "$powerd"; then echo "lavender-powerd still running"; else wait "$powerd"; echo "lavender-powerd exited with $?"; fi
    "${client[@]}" busctl --user list --no-legend | grep -E '^org\.(kde\.Solid\.PowerManagement|kde\.ScreenBrightness|freedesktop\.PowerManagement) ' || echo "power names not owned"
    echo "== battery widget code loaded by the shell (after)"
    grep -c -E 'batterymonitor|org.kde.plasma.private.battery' "/proc/$shell/maps"
    echo "== lavender-powerd output"
    grep -v -E 'polkit_system_bus_name_new|^$' powerd.log | head -40
    kill "$powerd" 2>/dev/null
) 2>&1 | tee tray.txt
row tray info "see tray.txt"
if "${bus[@]}" com.oniimediaworks.lavender-shell /PlasmaShell org.kde.PlasmaShell evaluateScript s \
    'print(panels().map(p => p.widgets().map(w => w.type).join(",")).join(";"))' | grep -q 'com\.oniimediaworks\.lavender\.taskmanager'; then
    row shell pass "panel runs Lavender's own applets (com.oniimediaworks.lavender.*)"
else
    row shell fail "panel runs KDE's stock applets, so Lavender's shell package was not used"
fi
stage=settings
"${bus[@]}" org.mytop.Carabiner /org/mytop/Carabiner org.mytop.Carabiner OpenSettings s '' > settings-call.log 2>&1
wait_for 90 pgrep -u "$UID" -f '^/usr/bin/lavender-settings'
settings=$(pgrep -nu "$UID" -f '^/usr/bin/lavender-settings')
sleep 10
shot settings
kill -0 "$settings"
drawn desktop settings
row settings pass "live with visible change"
kill "$settings"
sleep 5
stage=manager
set -x
shot before-manager
setsid "${client[@]}" /usr/bin/mytop-containers > manager.log 2>&1 &
manager=$!
sleep 25
shot manager
pgrep -g "$manager"
compare -metric AE before-manager.png manager.png null: 2>&1 || :
tail -n 20 manager.log || :
drawn before-manager manager
set +x
row manager pass "live with visible change"
kill -- "-$manager"
sleep 5
stage=crash
set -x
shot before-foot
"${client[@]}" foot /usr/bin/sleep 120 > foot.log 2>&1 &
victim=$!
sleep 5
shot foot
drawn before-foot foot
[[ $(readlink "/proc/$victim/exe") == /usr/bin/foot ]]
panel || row pre-crash-panel fail "panel query failed"
kill -SEGV "$victim"
rc=0
wait "$victim" || rc=$?
[[ $rc == 139 ]]
sleep 15
shot after-crash
drawn foot after-crash
panel
row crash pass "foot exited 139, original compositor and shell alive with responsive panel after 15 seconds"
