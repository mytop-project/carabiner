#!/bin/sh
# A separate clean container. Verify signatures, archive and native ABI.
set -eu
artifact="$1"; sources="$2"; arch="$3"
test "$(apk --print-arch)" = "$arch"
grep -Eq '^3\.23\.' /etc/alpine-release
printf '%s\n' https://dl-cdn.alpinelinux.org/alpine/v3.23/main https://dl-cdn.alpinelinux.org/alpine/v3.23/community > /etc/apk/repositories
(cd "$artifact" && sha256sum -c SHA256SUMS)
test "$(cat "$artifact/SOURCE-COMMIT")" = "$(cat "$sources/SOURCE-COMMIT")"
if apk verify "$artifact/mytop-compositor-headless-0.1.0_git20261226-r2.apk"; then
	echo "ERROR: untrusted package was accepted" >&2
	exit 1
fi
cp "$artifact/"*.rsa.pub /etc/apk/keys/
apk verify "$artifact/mytop-compositor-headless-0.1.0_git20261226-r2.apk"
# Add signed repository, not an untrusted forced local install.
printf '%s\n' "$(dirname "$artifact")" >> /etc/apk/repositories
apk update
apk add --no-cache mytop-compositor-headless=0.1.0_git20261226-r2
apk info -L mytop-compositor-headless
test -x /usr/bin/mytop-compositor
test -x /usr/bin/mytop-host-attach
for binary in /usr/bin/mytop-compositor /usr/bin/mytop-host-attach; do
	ldd "$binary" > /tmp/ldd-output
	cat /tmp/ldd-output
	if grep -E "not found|Error loading|Error relocating" /tmp/ldd-output; then exit 1; fi
done
apk add --no-cache binutils build-base python3 pkgconf wayland-dev wayland-protocols libxkbcommon-dev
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
if ! su tester -c "cd '$tmp/carabiner' && sh tests/run-headless-desktop.sh /usr/bin/mytop-compositor '$tmp/wlroots/protocol' /usr/bin/mytop-host-attach"; then
    # Failed direct tests are always fatal. Run a bounded diagnostic only to
    # identify the native process teardown failure on this stable ABI.
    apk add --no-cache gdb wlroots-dbg=0.19.2-r0 || exit 1
    cat > "$tmp/compositor-debug" <<'DEBUG'
#!/bin/sh
exec gdb -batch -return-child-result -ex 'set pagination off' -ex 'set disable-randomization off' -ex run -ex 'thread apply all bt' --args /usr/bin/mytop-compositor "$@"
DEBUG
    chmod 755 "$tmp/compositor-debug"
    timeout 45 su tester -c "cd '$tmp/carabiner' && sh tests/run-headless-desktop.sh '$tmp/compositor-debug' '$tmp/wlroots/protocol' /usr/bin/mytop-host-attach" || :
    exit 1
fi
