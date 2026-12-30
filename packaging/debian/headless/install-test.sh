#!/bin/sh
# Separate unmodified native Debian 13 container, using the real APT dependency resolver and installed executables.
set -eu
artifact="$1"; sources="$2"; arch="$3"
test "$(dpkg --print-architecture)" = "$arch"
. /etc/os-release
test "$ID" = debian && test "$VERSION_ID" = 13
(cd "$artifact" && sha256sum -c SHA256SUMS)
test "$(cat "$artifact/SOURCE-COMMIT")" = "$(cat "$sources/SOURCE-COMMIT")"
test "$(cat "$artifact/SOURCE-VERSION")" = "$(cat "$sources/SOURCE-VERSION")"
version=$(cat "$artifact/SOURCE-VERSION")
deb="$artifact/mytop-compositor-headless_${version}_${arch}.deb"
test "$(dpkg-deb -f "$deb" Architecture)" = "$arch"
export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y --no-install-recommends "$deb"
test "$(dpkg-query -W -f='${Version}' mytop-compositor-headless)" = "$version"
test "$(cat /usr/share/doc/mytop-compositor-headless/SOURCE-COMMIT)" = "$(cat "$sources/SOURCE-COMMIT")"
grep -Fx 'upstream fix: 4279ee509110b020f197351b3fef37fe23ea9e04' /usr/share/doc/mytop-compositor-headless/wlroots-source.txt
test -x /usr/bin/mytop-compositor
test -x /usr/bin/mytop-host-attach
if dpkg-query -W -f='${db:Status-Status}\n' 'libwlroots-*' 2>/dev/null | grep -Fx installed; then
    echo "ERROR: clean install unexpectedly requires distribution wlroots" >&2; exit 1
fi
for binary in /usr/bin/mytop-compositor /usr/bin/mytop-host-attach; do
    ldd "$binary" > /tmp/ldd-output
    cat /tmp/ldd-output
    if grep -E 'not found|Error loading|Error relocating' /tmp/ldd-output; then exit 1; fi
done
apt-get install -y --no-install-recommends binutils build-essential python3 pkg-config libwayland-dev wayland-protocols libxkbcommon-dev
if readelf -d /usr/bin/mytop-compositor | grep -F NEEDED | grep -q libwlroots; then
    echo "ERROR: installed compositor dynamically depends on wlroots" >&2; exit 1
fi
for binary in /usr/bin/mytop-compositor /usr/bin/mytop-host-attach; do
    case "$arch" in
        amd64) readelf -h "$binary" | grep 'Machine:.*Advanced Micro Devices X86-64' ;;
        arm64) readelf -h "$binary" | grep 'Machine:.*AArch64' ;;
    esac
done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tar -xzf "$sources/carabiner.tar.gz" -C "$tmp"
tar -xzf "$sources/wlroots.tar.gz" -C "$tmp"
chmod 755 "$tmp"
useradd -m tester
su tester -c "cd '$tmp/carabiner' && sh tests/run-headless-desktop.sh /usr/bin/mytop-compositor '$tmp/wlroots/protocol' /usr/bin/mytop-host-attach"
