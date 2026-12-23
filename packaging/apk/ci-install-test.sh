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
# 4. Packages built elsewhere and re-signed here (ATL), when the repository carries them: they install from the repository
# with only the Onii Rainbow key trusted, pull their dependencies from the same repository, and take over the stock package name.
if ls "$out/$arch"/onii-atl-*.apk >/dev/null 2>&1; then
    echo "$repo" > /etc/apk/repositories.d/onii-rainbow.list
    apk add -v --no-cache onii-atl 2>&1 | tail -25
    apk info -e onii-atl art_standalone bionic_translation >/dev/null || fail "ATL and its libraries were not installed"
    apk info --provides onii-atl | grep -q android-translation-layer || fail "onii-atl does not provide android-translation-layer"
    echo "ATL installed from the Onii Rainbow repository on $arch"
fi
# 5. Lilac stage 1 (tracker #1012), when the repository carries it: one package pulls in ATL, stock KDE Connect, the agent and
# the Devices page; the agent answers on a private session bus through D-Bus activation.
if ls "$out/$arch"/onii-lilac-[0-9]*.apk >/dev/null 2>&1; then
    echo "$repo" > /etc/apk/repositories.d/onii-rainbow.list
    for r in main community; do echo "https://dl-cdn.alpinelinux.org/alpine/edge/$r" >> /etc/apk/repositories; done
    apk update >/dev/null
    apk add --no-cache onii-lilac 2>&1 | tail -15
    apk info -e onii-lilac onii-atl kdeconnect onii-rainbow-agent onii-rainbow-devices >/dev/null || fail "Lilac stage 1 did not install"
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
echo "apk install test passed on $arch"
