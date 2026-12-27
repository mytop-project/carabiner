#!/bin/sh
# A separate clean container. Verify signatures, archive and native ABI.
set -eu
artifact="$1"; sources="$2"; arch="$3"
test "$(apk --print-arch)" = "$arch"
grep -Eq '^3\.23\.' /etc/alpine-release
printf '%s\n' https://dl-cdn.alpinelinux.org/alpine/v3.23/main https://dl-cdn.alpinelinux.org/alpine/v3.23/community > /etc/apk/repositories
(cd "$artifact" && sha256sum -c SHA256SUMS)
test "$(cat "$artifact/SOURCE-COMMIT")" = "$(cat "$sources/SOURCE-COMMIT")"
if apk verify "$artifact/mytop-compositor-headless-0.1.0_git20261226-r3.apk"; then
	echo "ERROR: untrusted package was accepted" >&2
	exit 1
fi
cp "$artifact/"*.rsa.pub /etc/apk/keys/
apk verify "$artifact/mytop-compositor-headless-0.1.0_git20261226-r3.apk"
# Add signed repository, not an untrusted forced local install.
printf '%s\n' "$(dirname "$artifact")" >> /etc/apk/repositories
apk update
apk add --no-cache mytop-compositor-headless=0.1.0_git20261226-r3
apk info -L mytop-compositor-headless
test -x /usr/bin/mytop-compositor
test -x /usr/bin/mytop-host-attach
test -f /usr/share/licenses/mytop-compositor-headless/wlroots-LICENSE
grep -Fx 'upstream fix: 4279ee509110b020f197351b3fef37fe23ea9e04' /usr/share/doc/mytop-compositor-headless/wlroots-source.txt
if apk info -e wlroots; then
	echo "ERROR: test unexpectedly installed the distribution wlroots package" >&2
	exit 1
fi
for binary in /usr/bin/mytop-compositor /usr/bin/mytop-host-attach; do
	ldd "$binary" > /tmp/ldd-output
	cat /tmp/ldd-output
	if grep -E "not found|Error loading|Error relocating" /tmp/ldd-output; then exit 1; fi
done
apk add --no-cache binutils build-base python3 pkgconf wayland-dev wayland-protocols libxkbcommon-dev
if readelf -d /usr/bin/mytop-compositor | grep -F 'NEEDED' | grep -q 'libwlroots'; then
	echo "ERROR: installed compositor dynamically depends on wlroots" >&2
	exit 1
fi
for binary in /usr/bin/mytop-compositor /usr/bin/mytop-host-attach; do
	case "$arch" in
		x86_64) readelf -h "$binary" | grep 'Machine:.*Advanced Micro Devices X86-64' ;;
		aarch64) readelf -h "$binary" | grep 'Machine:.*AArch64' ;;
	esac
done
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tar -xzf "$sources/carabiner.tar.gz" -C "$tmp"
tar -xzf "$sources/wlroots.tar.gz" -C "$tmp"
chmod 755 "$tmp"
adduser -D tester
# Actual installed executables, running as an ordinary user.
su tester -c "cd '$tmp/carabiner' && sh tests/run-headless-desktop.sh /usr/bin/mytop-compositor '$tmp/wlroots/protocol' /usr/bin/mytop-host-attach"
