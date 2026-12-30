#!/bin/sh
# Exact native qualification receipt and bytes used by the central APK publisher.
set -eu
root=$1 arch=$2 source=$3 version=$4
receipt=$root/qualification-receipt.txt
grep -Fx "arch=$arch" "$receipt"
grep -Fx "source_sha=$source" "$receipt"
grep -Fx "package_version=$version" "$receipt"
grep -Fx PASS "$receipt"
dir=$root/repo/onii/$arch
test "$(find "$dir" -maxdepth 1 -name '*.apk' | wc -l)" -eq 2
for name in onii-rainbow-workspace onii-rainbow-workspace-dev; do
    file=$name-$version.apk
    digest=$(sha256sum "$dir/$file" | cut -d ' ' -f1)
    grep -Fx "apk $digest $file" "$receipt"
done
test "$(find "$root/signing-key" -maxdepth 1 -type f -name '*.rsa.pub' | wc -l)" -eq 1
