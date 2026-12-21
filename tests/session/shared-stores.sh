#!/bin/sh
# Logic test for lavender_share_host_stores in mytop-lavender-env (tracker #1013, section D).
# Usage: sh tests/session/shared-stores.sh PATH-TO-mytop-lavender-env
set -eu
env_file=${1:?path to mytop-lavender-env}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fail() { printf 'FAIL: %s\n' "$1" >&2; exit 1; }
. "$env_file"
host_data=$work/home/.local/share host_config=$work/home/.config
mkdir -p "$host_config/kdeconnect" "$host_data/kwalletd"
echo host-id > "$host_config/kdeconnect/config"

# Direct login profile with an earlier private KDE Connect identity: moved aside, host shared.
root=$work/lav/session
mkdir -p "$root/config/kdeconnect" "$root/data"
echo lavender-id > "$root/config/kdeconnect/config"
lavender_share_host_stores "$root" "$host_data" "$host_config" 2>"$work/err"
[ "$(readlink "$root/config/kdeconnect")" = "$host_config/kdeconnect" ] || fail 'KDE Connect not shared'
[ "$(cat "$root/config/kdeconnect/config")" = host-id ] || fail 'not the host identity'
ls -d "$root/config/kdeconnect.lavender-"* >/dev/null 2>&1 || fail 'private identity not kept aside'
grep -q 'moved to' "$work/err" || fail 'move not reported'
for d in data/kwalletd data/keyrings data/baloo data/flatpak data/Trash data/fonts data/applications data/containers \
    config/containers config/baloofilerc config/KDE/kunifiedpush-distributor.conf; do
    [ -L "$root/$d" ] || fail "$d not shared"
done
[ -f "$host_config/KDE/kunifiedpush-distributor.conf" ] || fail 'missing host file not created'
echo 'x=1' >> "$root/config/baloofilerc"
grep -q 'x=1' "$host_config/baloofilerc" || fail 'file link does not reach the host file'
# Running again changes nothing.
lavender_share_host_stores "$root" "$host_data" "$host_config" 2>"$work/err2"
[ ! -s "$work/err2" ] || fail 'second run reported changes'
[ "$(ls -d "$root/config/kdeconnect."* | wc -l)" = 1 ] || fail 'second run moved again'

# Nested preview: identity and secret stores stay private, user data is shared.
nested=$work/lav/nested
mkdir -p "$nested/config" "$nested/data"
lavender_share_host_stores "$nested" "$host_data" "$host_config" 2>/dev/null
[ ! -e "$nested/config/kdeconnect" ] || fail 'nested preview shares KDE Connect'
[ ! -e "$nested/data/kwalletd" ] || fail 'nested preview shares the wallet'
[ ! -e "$nested/config/KDE/kunifiedpush-distributor.conf" ] || fail 'nested preview shares the push identity'
[ -L "$nested/data/flatpak" ] || fail 'nested preview does not share Flatpak installs'
echo 'shared-stores: all cases pass'
