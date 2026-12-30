#!/bin/sh
# The staged dependency must install on native Alpine without changing the active Lilac repository.
set -eu
arch=$(apk --print-arch)
stage="/w/out/workspace-next/$arch"
key=/w/out/onii-rainbow.rsa.pub
main="onii-rainbow-workspace-$NEXT_VERSION.apk"
dev="onii-rainbow-workspace-dev-$NEXT_VERSION.apk"
for channel in main community; do
    url="https://dl-cdn.alpinelinux.org/alpine/edge/$channel"
    grep -Fxq "$url" /etc/apk/repositories || echo "$url" >> /etc/apk/repositories
done
cp "$key" /etc/apk/keys/
for pkg in "$main" "$dev"; do apk verify "$stage/$pkg"; done
# The native package source already qualified coinstallation and ABI. Recheck the signed exact bytes.
apk add --no-cache plasma-workspace plasma-mobile
apk add --no-cache "$stage/$main" "$stage/$dev" binutils
apk info -e plasma-workspace plasma-mobile onii-rainbow-workspace onii-rainbow-workspace-dev
readelf -d /usr/lib/librainbow-workspace.so.1.0.0 | grep -F 'librainbow-workspace.so.1'
nm -D --defined-only /usr/lib/librainbow-workspace.so.1.0.0 | grep -F resolveAndroidApplicationIdentity
for pkg in "$main" "$dev"; do
    sum=$(sha256sum "$stage/$pkg" | cut -d' ' -f1)
    grep -Fq "\"$pkg\":\"$sum\"" "$stage/rainbow-workspace-provenance.json"
done
grep -Fq "\"source\":\"$NEXT_SOURCE\"" "$stage/rainbow-workspace-provenance.json"
grep -Fq "\"version\":\"$NEXT_VERSION\"" "$stage/rainbow-workspace-provenance.json"
echo "Next signed Workspace $NEXT_VERSION qualified alongside stock on $arch"
