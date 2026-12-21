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
echo "apk install test passed on $arch"
