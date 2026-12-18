#!/bin/sh
# Builds the Onii Rainbow apk packages inside an Alpine container and writes a signed repository to $OUT/<arch>.
# Run only in CI (no local builds). Inputs: ONII_APK_RELEASE (Alpine/postmarketOS release, default 3.23), OUT (default /w/out).
# The signing key is a throwaway generated here unless ONII_APK_KEY_DIR holds a real onii-rainbow-*.rsa and .rsa.pub.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${OUT:-/w/out}
export ONII_APK_RELEASE=${ONII_APK_RELEASE:-3.23}
apk add --no-cache alpine-sdk >/dev/null
if [ -n "${ONII_APK_KEY_DIR:-}" ] && [ -f "$ONII_APK_KEY_DIR/onii-rainbow.rsa" ]; then
    mkdir -p /root/.abuild
    cp "$ONII_APK_KEY_DIR/onii-rainbow.rsa" "$ONII_APK_KEY_DIR/onii-rainbow.rsa.pub" /root/.abuild/
    echo "PACKAGER_PRIVKEY=/root/.abuild/onii-rainbow.rsa" > /root/.abuild/abuild.conf
else
    abuild-keygen -a -n >/dev/null
    key=$(ls /root/.abuild/*.rsa | head -1)
    cp "$key" /root/.abuild/onii-rainbow.rsa
    cp "$key.pub" /root/.abuild/onii-rainbow.rsa.pub
    echo "PACKAGER_PRIVKEY=/root/.abuild/onii-rainbow.rsa" > /root/.abuild/abuild.conf
fi
# abuild verifies what it just built, so the build container trusts its own key.
cp /root/.abuild/onii-rainbow.rsa.pub /etc/apk/keys/onii-rainbow.rsa.pub
work=/root/build
rm -rf "$work"; mkdir -p "$work"
cp -R "$here/onii" "$work/onii"
cp /root/.abuild/onii-rainbow.rsa.pub "$work/onii/onii-rainbow-keys/"
# -d: do not install runtime dependencies for the build (onii-rainbow-repos depends on the keys package, and removing that
# afterwards would take the build container's trust in its own key with it). The index is made and signed explicitly below.
for pkg in onii-rainbow-keys onii-rainbow-repos; do
    (cd "$work/onii/$pkg" && abuild -F checksum && abuild -F -d)
done
echo "--- abuild output"; find /root/packages -type f | sort
arch=$(apk --print-arch)
mkdir -p "$out/$arch"
cp /root/packages/onii/"$arch"/*.apk "$out/$arch/"
(cd "$out/$arch" && apk index -o APKINDEX.tar.gz ./*.apk && abuild-sign -k /root/.abuild/onii-rainbow.rsa APKINDEX.tar.gz)
# noarch packages are indexed under the build architecture; the public key is published beside the repository.
cp /root/.abuild/onii-rainbow.rsa.pub "$out/onii-rainbow.rsa.pub"
ls -l "$out/$arch"
