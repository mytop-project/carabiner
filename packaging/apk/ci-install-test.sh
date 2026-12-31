#!/bin/sh
# Installs from the repository ci-build.sh wrote, in a clean Alpine container, the way a device would (over HTTP):
# the index and packages verify with the key, an untrusted index is refused, and the repository file is read from repositories.d.
set -eu
out=${OUT:-/w/out}
arch=$(apk --print-arch)
fail() { echo "FAIL: $*" >&2; exit 1; }
apk --version
echo "--- repository layout"; (cd "$out" && find . -type f | sort)
# Serve the repository like GitHub Pages would.
apk add --no-cache busybox-extras >/dev/null
httpd -p 127.0.0.1:8080 -h "$out"
repo=http://127.0.0.1:8080
sleep 1
# 1. Without the key the repository must be refused.
rm -f /etc/apk/keys/onii-rainbow*
if apk add --no-cache --repository "$repo" onii-rainbow-keys >/tmp/untrusted.log 2>&1; then fail "an untrusted repository was accepted"; fi
cat /tmp/untrusted.log
grep -qi "untrusted\|signature" /tmp/untrusted.log || fail "refusal did not name the signature"
# 2. First-time setup on a device: the key is fetched once under its own name, then the keys package takes it over.
cp "$out/onii-rainbow.rsa.pub" /etc/apk/keys/onii-rainbow.rsa.pub
apk add -v --no-cache --repository "$repo" onii-rainbow-keys onii-rainbow-repos
cmp /etc/apk/keys/onii-rainbow.rsa.pub "$out/onii-rainbow.rsa.pub" || fail "installed key differs from the published key"
test -f /etc/apk/repositories.d/onii-rainbow.list || fail "repository file missing"
grep -q "apk/unstable/v" /etc/apk/repositories.d/onii-rainbow.list || fail "repository line has no channel and release"
apk info -e onii-rainbow-keys onii-rainbow-repos >/dev/null || fail "packages are not installed"
# 3. apk reads repositories.d: point the installed file at the served repository and update.
echo "$repo" > /etc/apk/repositories.d/onii-rainbow.list
apk update 2>&1 | tee /tmp/update.log
grep -q "$repo" /tmp/update.log || fail "apk update did not read repositories.d"
# A declared edge build must carry the complete mobile package set. Do not
# silently skip a test because one of its input packages was omitted.
if [ "${ONII_APK_RELEASE:-}" = edge ]; then
    for package in onii-atl onii-lilac onii-rainbow-agent rainbow-ui onii-rainbow-devices onii-lilac-shell; do
        ls "$out/$arch"/"$package"-[0-9]*.apk >/dev/null 2>&1 || fail "missing edge package: $package"
    done
fi
# 4. Packages built elsewhere and re-signed here (ATL), when the repository carries them: they install from the repository
# with only the Onii Rainbow key trusted, pull their dependencies from the same repository, and take over the stock package name.
if ls "$out/$arch"/onii-atl-*.apk >/dev/null 2>&1; then
    echo "$repo" > /etc/apk/repositories.d/onii-rainbow.list
    apk add -v --no-cache onii-atl 2>&1 | tail -25
    apk info -e onii-atl art_standalone bionic_translation >/dev/null || fail "ATL and its libraries were not installed"
    apk info --provides onii-atl | grep -q android-translation-layer || fail "onii-atl does not provide android-translation-layer"
    echo "ATL installed from the Onii Rainbow repository on $arch"
fi
# 4b. Carabiner (durable standard package) on the stable releases: the exact package must be in the signed repository,
# install from it with only the Onii Rainbow key trusted, run natively and match the published provenance.
case "${ONII_APK_RELEASE:-}" in 3.23) crel=4 ;; 3.24) crel=3 ;; *) crel= ;; esac
if [ -n "$crel" ]; then
    cver=0.1.0_git20261226-r$crel
    # Use the exact stock repositories used by the standalone native qualification.
    for channel in main community; do
        url="https://dl-cdn.alpinelinux.org/alpine/v$ONII_APK_RELEASE/$channel"
        grep -Fxq "$url" /etc/apk/repositories || echo "$url" >> /etc/apk/repositories
    done
    cpkg=mytop-compositor-headless-$cver.apk
    test -f "$out/$arch/$cpkg" || fail "missing Carabiner package $cpkg"
    test "$(ls "$out/$arch"/mytop-compositor-headless-*.apk | wc -l)" = 1 || fail "expected exactly one Carabiner package"
    prov="$out/$arch/carabiner-provenance.json"
    pkgsha=$(sha256sum "$out/$arch/$cpkg" | cut -d' ' -f1)
    keysha=$(sha256sum "$out/onii-rainbow.rsa.pub" | cut -d' ' -f1)
    echo "${ONII_APK_SOURCE_SHA:-}" | grep -Eq '^[0-9a-f]{40}$' || fail "missing expected source commit"
    apk verify "$out/$arch/$cpkg" || fail "final package signature was refused"
    for want in "\"source\":\"$ONII_APK_SOURCE_SHA\"" "\"key\":\"onii-rainbow.rsa.pub\"" "\"package\":\"$cpkg\"" "\"packageSha256\":\"$pkgsha\"" "\"keySha256\":\"$keysha\"" "\"series\":\"$ONII_APK_RELEASE\"" "\"arch\":\"$arch\""; do
        grep -Fq -- "$want" "$prov" || fail "provenance lacks $want"
    done
    echo "$repo" > /etc/apk/repositories.d/onii-rainbow.list
    apk update >/dev/null
    apk add --no-cache "mytop-compositor-headless=$cver" || fail "Carabiner did not install from the signed repository"
    apk info -e mytop-compositor-headless >/dev/null || fail "Carabiner is not installed"
    for binary in /usr/bin/mytop-compositor /usr/bin/mytop-host-attach; do
        test -x "$binary" || fail "$binary missing"
        ldd "$binary" > /tmp/ldd-output 2>&1 || fail "ldd failed for $binary"
        if grep -E "not found|Error loading|Error relocating" /tmp/ldd-output; then fail "$binary has unresolved libraries"; fi
    done
    echo "Carabiner $cver installed from the Onii Rainbow repository on $arch"
fi
# 5. Lilac stage 1 (tracker #1012), when the repository carries it: one package pulls in ATL, stock KDE Connect, the agent and
# the Devices page; the agent answers on a private session bus through D-Bus activation.
if ls "$out/$arch"/onii-lilac-[0-9]*.apk >/dev/null 2>&1; then
    echo "$repo" > /etc/apk/repositories.d/onii-rainbow.list
    for r in main community; do echo "https://dl-cdn.alpinelinux.org/alpine/edge/$r" >> /etc/apk/repositories; done
    apk update >/dev/null
    apk add --no-cache onii-lilac 2>&1 | tail -15
    apk info -e onii-lilac onii-atl kdeconnect onii-rainbow-agent onii-rainbow-devices rainbow-ui >/dev/null || fail "Lilac stage 1 did not install"
    apk add --no-cache dbus >/dev/null
    export HOME=/tmp/lilac-home; mkdir -p "$HOME"
    dbus-daemon --session --fork --print-address=3 3>/tmp/bus
    DBUS_SESSION_BUS_ADDRESS=$(cat /tmp/bus); export DBUS_SESSION_BUS_ADDRESS
    ok=""
    for i in 1 2 3 4 5 6 7 8 9 10; do
        if dbus-send --session --print-reply --dest=com.oniimediaworks.rainbow.Devices1 /com/oniimediaworks/rainbow/Devices1 \
            org.freedesktop.DBus.Properties.Get string:com.oniimediaworks.rainbow.Devices1 string:State >/dev/null 2>&1; then ok=1; break; fi
        sleep 2
    done
    [ -n "$ok" ] || fail "the Devices service did not answer after installing onii-lilac"
    echo "Lilac stage 1 installed from the Onii Rainbow repository on $arch; the Devices service answers"
fi
# 6. The Lilac shell is an independent, optional install. Coexist with
# unchanged stock Plasma Mobile; do not make the shell a stage-1 dependency
# or start a compositor from this package test.
if ls "$out/$arch"/onii-lilac-shell-[0-9]*.apk >/dev/null 2>&1; then
    if apk info -e onii-lilac-shell >/dev/null 2>&1; then fail "stage 1 selected the optional Lilac shell"; fi
    apk add --no-cache plasma-mobile > /tmp/stock-mobile.log 2>&1 || { cat /tmp/stock-mobile.log; fail "stock Plasma Mobile install failed"; }
    stock_shell=/usr/share/plasma/shells/org.kde.plasma.mobileshell/metadata.json
    test -r "$stock_shell" || fail "stock Plasma Mobile shell metadata missing"
    sha256sum "$stock_shell" > /tmp/stock-mobile.sha256
    apk add --no-cache onii-lilac-shell > /tmp/lilac-shell.log 2>&1 || { cat /tmp/lilac-shell.log; fail "optional Lilac shell install failed"; }
    for package in plasma-mobile onii-lilac-shell; do apk info -e "$package" >/dev/null || fail "$package not installed"; done
    sha256sum -c /tmp/stock-mobile.sha256 || fail "stock Plasma Mobile shell was changed"
    lilac_shell=/usr/lib/lilac/share/plasma/shells/com.oniimediaworks.lilac.mobileshell/metadata.json
    test -r "$lilac_shell" || fail "Lilac shell metadata missing"
    grep -Fq '"com.oniimediaworks.lilac.mobileshell"' "$lilac_shell" || fail "wrong Lilac shell identity"
    test -x /usr/lib/lilac/bin/lilac-initial-start || fail "Lilac initial setup executable missing"
    apk info -L onii-lilac-shell | sed -n '2,$p' | sed '/^[[:space:]]*$/d' > /tmp/lilac-shell-files
    if grep -v -e '^usr/lib/lilac/' -e '^usr/share/dbus-1/system-services/com\.oniimediaworks\.lilac\.' -e '^usr/share/dbus-1/system.d/com\.oniimediaworks\.lilac\.' -e '^usr/share/polkit-1/actions/com\.oniimediaworks\.lilac\.' /tmp/lilac-shell-files; then
        fail "Lilac shell contains files outside its allowed paths"
    fi
    if [ "$ONII_APK_RELEASE" = edge ] && [ -n "${ONII_RAINBOW_WORKSPACE_SOURCE:-}" ]; then
        ver=${ONII_RAINBOW_WORKSPACE_VERSION:?Workspace package version required}
        apk info -e onii-rainbow-workspace >/dev/null || fail "shared workspace runtime not selected by Lilac"
        apk info -R onii-lilac-shell | grep -Fx "onii-rainbow-workspace=$ver" || fail "wrong shared workspace dependency"
        apk add --no-cache "onii-rainbow-workspace-dev=$ver" binutils >/dev/null
        test -r /usr/lib/cmake/RainbowWorkspace/RainbowWorkspaceConfig.cmake || fail "Rainbow workspace development package missing"
        plugin=/usr/lib/lilac/lib/plugins/plasma/applets/com.oniimediaworks.lilac.homescreen.folio.so
        readelf -d "$plugin" | grep 'NEEDED.*librainbow-workspace.so.1' || fail "Folio missing shared workspace linkage"
        if readelf -d "$plugin" | grep -q 'NEEDED.*libkworkspace6'; then fail "Folio links stock workspace"; fi
        for pkg in "onii-rainbow-workspace-$ver.apk" "onii-rainbow-workspace-dev-$ver.apk"; do
            apk verify "$out/$arch/$pkg" || fail "signed shared workspace package failed verification"
        done
        sha256sum -c /tmp/stock-mobile.sha256 || fail "stock Plasma Mobile changed"
        nm -D --undefined-only "$plugin" | grep -E 'RainbowWorkSpace.*resolveAndroidApplicationIdentity'
        nm -D --undefined-only "$plugin" | grep -E 'RainbowWorkSpace.*openAndroidApplicationInfo'
        # These exact native fixtures now exercise the actual signed-installed Workspace/ATL pair,
        # rather than advertising support based on an executable name or the old personal-only CLI.
        apk add --no-cache bash cmake samurai build-base pkgconf dbus qt6-qtbase-dev qt6-qtdeclarative-dev >/dev/null
        bash /w/workspace-appinfo-source/packaging/fedora45/check-atl-app-info.sh standalone /usr
        bash /w/atl-appinfo-source/.github/atl/tests/check-installed-standalone.sh \
            /w/atl-appinfo-source/onii/android-apps "$(command -v rainbow-android-apps)"
        echo "Signed Rainbow Workspace $ver runtime/dev and native Folio qualified on $arch"
    fi
    echo "Optional Lilac shell installed beside stock Plasma Mobile on $arch"
fi
echo "apk install test passed on $arch"
