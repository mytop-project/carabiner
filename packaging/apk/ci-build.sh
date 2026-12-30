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
else
    abuild-keygen -a -n >/dev/null
    # Alpine edge's abuild keeps its keys outside /root/.abuild, so look for the one just made.
    key=$(find /root -name '*.rsa' ! -name 'onii-rainbow.rsa' | head -1)
    test -n "$key" || { echo "no signing key was generated" >&2; exit 1; }
    mkdir -p /root/.abuild
    cp "$key" /root/.abuild/onii-rainbow.rsa
    cp "$key.pub" /root/.abuild/onii-rainbow.rsa.pub
fi
# Older abuild reads /root/.abuild/abuild.conf, newer reads /root/.config/abuild/abuild.conf (where abuild-keygen points it at
# its own key), so both name the Onii Rainbow key.
for d in /root/.abuild /root/.config/abuild; do
    mkdir -p "$d"
    echo "PACKAGER_PRIVKEY=/root/.abuild/onii-rainbow.rsa" > "$d/abuild.conf"
done
export PACKAGER_PRIVKEY=/root/.abuild/onii-rainbow.rsa
# Fix where abuild writes packages: newer abuild moved its default.
export REPODEST=/root/packages
# abuild verifies what it just built, so the build container trusts its own key.
cp /root/.abuild/onii-rainbow.rsa.pub /etc/apk/keys/onii-rainbow.rsa.pub
work=/root/build
rm -rf "$work"; mkdir -p "$work"
cp -R "$here/onii" "$work/onii"
cp /root/.abuild/onii-rainbow.rsa.pub "$work/onii/onii-rainbow-keys/"
# -d: do not install runtime dependencies for the build (onii-rainbow-repos depends on the keys package, and removing that
# afterwards would take the build container's trust in its own key with it). The index is made and signed explicitly below.
pkgs="onii-rainbow-keys onii-rainbow-repos"
# Lilac stage 1's meta package depends on onii-atl, which only edge carries.
[ "$ONII_APK_RELEASE" = edge ] && pkgs="$pkgs onii-lilac"
for pkg in $pkgs; do
    (cd "$work/onii/$pkg" && abuild -F checksum && abuild -F -d)
done
echo "--- abuild output"; find /root/packages -type f 2>/dev/null | sort || true; find /root -name '*.apk' | sort
arch=$(apk --print-arch)
mkdir -p "$out/$arch"
cp /root/packages/onii/"$arch"/*.apk "$out/$arch/"
# Packages built and tested elsewhere (ATL): the CI build signed them with a throwaway key whose public half is shipped beside
# them. Check each one against that key, then re-sign it with the Onii Rainbow key; the contents do not change.
if [ -n "${ONII_APK_EXTRA:-}" ] && ls "$ONII_APK_EXTRA/$arch"/*.apk >/dev/null 2>&1; then
    extra="$ONII_APK_EXTRA/$arch"
    ls "$extra"/*.rsa.pub >/dev/null || { echo "no throwaway public key beside the packages" >&2; exit 1; }
    mkdir -p /tmp/extra-keys; cp "$extra"/*.rsa.pub /tmp/extra-keys/
    apk add --no-cache python3 openssl >/dev/null
    for f in "$extra"/*.apk; do
        # Debug-symbol packages are not published: one is 139 MB and the Pages site is shared with the Fedora repository.
        case "${f##*/}" in *-dbg-*) continue ;; esac
        apk verify --keys-dir /tmp/extra-keys "$f" >/dev/null || { echo "$f does not verify against the CI key" >&2; exit 1; }
        # The normal unstable release carries the already-published Workspace bytes unchanged.
        # Develop still exercises the same dependencies under its throwaway signing key.
        if [ "${ONII_RAINBOW_WORKSPACE_INPUT:-}" = published ] && [ -n "${ONII_APK_KEY_DIR:-}" ]; then
            case "${f##*/}" in
                "onii-rainbow-workspace-$ONII_RAINBOW_WORKSPACE_VERSION.apk"|"onii-rainbow-workspace-dev-$ONII_RAINBOW_WORKSPACE_VERSION.apk")
                    apk verify --keys-dir /etc/apk/keys "$f" >/dev/null
                    cp "$f" "$out/$arch/${f##*/}"
                    ;;
                *) python3 -I "$here/resign-apk.py" "$f" "$out/$arch/${f##*/}" /root/.abuild/onii-rainbow.rsa onii-rainbow.rsa.pub ;;
            esac
        else
            python3 -I "$here/resign-apk.py" "$f" "$out/$arch/${f##*/}" /root/.abuild/onii-rainbow.rsa onii-rainbow.rsa.pub
        fi
        apk verify --keys-dir /etc/apk/keys "$out/$arch/${f##*/}" >/dev/null || { echo "${f##*/} does not verify after re-signing" >&2; exit 1; }
        echo "signatures on ${f##*/}: $(tar -tzf "$out/$arch/${f##*/}" 2>/dev/null | grep '^\.SIGN' | tr '\n' ' ')"
        test "$(tar -tzf "$out/$arch/${f##*/}" 2>/dev/null | grep -c '^\.SIGN')" = 1 || { echo "${f##*/} must carry exactly one signature" >&2; exit 1; }
    done
fi
echo "--- signature diagnostics"
apk --version
grep -nE 'sha1|sha256|SIGN|dgst' /usr/bin/abuild-sign | head -20 || true
for f in "$out/$arch"/*.apk; do
    echo "${f##*/}: $(tar -tzf "$f" 2>/dev/null | grep '^\.SIGN' | tr '\n' ' ')"
    apk verify --keys-dir /etc/apk/keys "$f" 2>&1 | head -3 || true
done | head -40
(cd "$out/$arch" && apk index -o APKINDEX.tar.gz ./*.apk && abuild-sign -k /root/.abuild/onii-rainbow.rsa APKINDEX.tar.gz)
# The public key is published beside the repository.
cp /root/.abuild/onii-rainbow.rsa.pub "$out/onii-rainbow.rsa.pub"
# Durable Carabiner provenance (stable releases): final signed package, exact source and signing key.
case "$ONII_APK_RELEASE" in 3.23) crel=4 ;; 3.24) crel=3 ;; *) crel= ;; esac
if [ -n "$crel" ]; then
    cpkg=mytop-compositor-headless-0.1.0_git20261226-r$crel.apk
    test -f "$out/$arch/$cpkg" || { echo "missing $cpkg" >&2; exit 1; }
    echo "${ONII_APK_SOURCE_SHA:-}" | grep -Eq '^[0-9a-f]{40}$' || { echo "ONII_APK_SOURCE_SHA must be a full commit SHA" >&2; exit 1; }
    pkgsha=$(sha256sum "$out/$arch/$cpkg" | cut -d' ' -f1)
    keysha=$(sha256sum /root/.abuild/onii-rainbow.rsa.pub | cut -d' ' -f1)
    printf '{"source":"%s","series":"%s","arch":"%s","package":"%s","packageSha256":"%s","key":"onii-rainbow.rsa.pub","keySha256":"%s"}\n' \
        "$ONII_APK_SOURCE_SHA" "$ONII_APK_RELEASE" "$arch" "$cpkg" "$pkgsha" "$keysha" > "$out/$arch/carabiner-provenance.json"
fi
# Record the existing Rainbow key and both final re-signed workspace packages.
if [ "$ONII_APK_RELEASE" = edge ] && [ -n "${ONII_RAINBOW_WORKSPACE_SOURCE:-}" ]; then
    test -n "${ONII_RAINBOW_WORKSPACE_VERSION:?Workspace package version required}"
    echo "$ONII_RAINBOW_WORKSPACE_SOURCE" | grep -Eq '^[0-9a-f]{40}$'
    echo "$ONII_RAINBOW_WORKSPACE_VERSION" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+-r[0-9]+$'
    ver=$ONII_RAINBOW_WORKSPACE_VERSION
    main=onii-rainbow-workspace-$ver.apk
    dev=onii-rainbow-workspace-dev-$ver.apk
    mainsha=$(sha256sum "$out/$arch/$main" | cut -d' ' -f1)
    devsha=$(sha256sum "$out/$arch/$dev" | cut -d' ' -f1)
    keysha=$(sha256sum "$out/onii-rainbow.rsa.pub" | cut -d' ' -f1)
    printf '{"source":"%s","version":"%s","arch":"%s","packages":{"%s":"%s","%s":"%s"},"keySha256":"%s"}\n' \
        "$ONII_RAINBOW_WORKSPACE_SOURCE" "$ver" "$arch" "$main" "$mainsha" "$dev" "$devsha" "$keysha" > "$out/$arch/rainbow-workspace-provenance.json"
fi
# Sign an explicitly qualified next Workspace as an immutable dependency snapshot only. It is
# not included in the active edge APKINDEX, so the existing Lilac package stays on its exact ABI.
if [ "$ONII_APK_RELEASE" = edge ] && [ -n "${ONII_RAINBOW_WORKSPACE_NEXT_SOURCE:-}" ]; then
    next="$ONII_APK_NEXT/$arch"
    ver=${ONII_RAINBOW_WORKSPACE_NEXT_VERSION:?Next Workspace version required}
    echo "$ONII_RAINBOW_WORKSPACE_NEXT_SOURCE" | grep -Eq '^[0-9a-f]{40}$'
    echo "$ver" | grep -Eq '^[0-9]+\.[0-9]+\.[0-9]+-r[0-9]+$'
    stage="$out/workspace-next/$arch"
    mkdir -p "$stage" /tmp/next-keys
    cp "$next/"*.rsa.pub /tmp/next-keys/
    main=onii-rainbow-workspace-$ver.apk
    dev=onii-rainbow-workspace-dev-$ver.apk
    for pkg in "$main" "$dev"; do
        apk verify --keys-dir /tmp/next-keys "$next/$pkg" >/dev/null
        python3 -I "$here/resign-apk.py" "$next/$pkg" "$stage/$pkg" /root/.abuild/onii-rainbow.rsa onii-rainbow.rsa.pub
        apk verify --keys-dir /etc/apk/keys "$stage/$pkg" >/dev/null
        test "$(tar -tzf "$stage/$pkg" 2>/dev/null | grep -c '^\.SIGN')" = 1
    done
    mainsha=$(sha256sum "$stage/$main" | cut -d' ' -f1)
    devsha=$(sha256sum "$stage/$dev" | cut -d' ' -f1)
    keysha=$(sha256sum "$out/onii-rainbow.rsa.pub" | cut -d' ' -f1)
    printf '{"source":"%s","version":"%s","arch":"%s","packages":{"%s":"%s","%s":"%s"},"keySha256":"%s"}\n' \
        "$ONII_RAINBOW_WORKSPACE_NEXT_SOURCE" "$ver" "$arch" "$main" "$mainsha" "$dev" "$devsha" "$keysha" > "$stage/rainbow-workspace-provenance.json"
fi
ls -l "$out/$arch"
