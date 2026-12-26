#!/bin/sh
# Disposable native Alpine 3.24 container; unprivileged abuild user.
set -eu
in="$1"; out="$2"; arch="$3"
test "$(apk --print-arch)" = "$arch"
grep -Eq '^3\.24\.' /etc/alpine-release
printf '%s\n' https://dl-cdn.alpinelinux.org/alpine/v3.24/main https://dl-cdn.alpinelinux.org/alpine/v3.24/community > /etc/apk/repositories
apk add --no-cache alpine-sdk doas
apk update
adduser -D builder
addgroup builder abuild
mkdir -p /etc/doas.d
printf '%s\n' 'permit nopass :abuild' > /etc/doas.d/abuild.conf
mkdir -p /home/builder/qualification/mytop-compositor-headless
cp "$in/"* /home/builder/qualification/mytop-compositor-headless/
chown -R builder:builder /home/builder/qualification
su builder -c 'abuild-keygen -a -n'
key=$(find /home/builder -type f -name '*.rsa.pub')
test -n "$key"
test "$(printf '%s\n' "$key" | wc -l)" = 1
cp "$key" /etc/apk/keys/
su builder -c 'cd /home/builder/qualification/mytop-compositor-headless && abuild checksum && REPODEST=/home/builder/packages abuild -r'
repo="/home/builder/packages/qualification/$arch"
test -f "$repo/APKINDEX.tar.gz"
test -f "$repo/mytop-compositor-headless-0.1.0_git20261226-r0.apk"
mkdir -p "$out/$arch"
cp "$repo/APKINDEX.tar.gz" "$repo/mytop-compositor-headless-0.1.0_git20261226-r0.apk" "$out/$arch/"
cp "$key" "$out/$arch/"
apk verify --keys-dir /etc/apk/keys "$out/$arch/mytop-compositor-headless-0.1.0_git20261226-r0.apk"
cp "$in/SOURCE-COMMIT" "$in/SOURCE-SHA256SUMS" "$out/$arch/"
(cd "$out/$arch" && sha256sum *.apk APKINDEX.tar.gz *.rsa.pub SOURCE-* > SHA256SUMS)
