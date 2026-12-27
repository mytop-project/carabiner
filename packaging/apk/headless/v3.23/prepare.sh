#!/bin/sh
# Exact source archives for abuild; no moving branch snapshots.
set -eu
dest=$(realpath -m "$1")
mkdir -p "$dest"
test "$(git rev-parse HEAD)" = "${EXPECTED_SOURCE_SHA:-${GITHUB_SHA:-$(git rev-parse HEAD)}}"
git merge-base --is-ancestor 83400b888ae1bef53765ae69abdbad92db98ad8d HEAD
git merge-base --is-ancestor 30b98c518c5ba694c604715298f74afdf0e52db1 HEAD
git merge-base --is-ancestor f5069fe43a5c4508f72c5439af9c6ae614dcc560 HEAD
git archive --format=tar.gz --prefix=carabiner/ HEAD > "$dest/carabiner.tar.gz"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
archive() {
	name="$1"; remote="$2"; tag="$3"; commit="$4"
	git init -q "$work/$name"
	git -C "$work/$name" fetch --no-tags --depth=1 "$remote" "refs/tags/$tag"
	test "$(git -C "$work/$name" rev-parse 'FETCH_HEAD^{commit}')" = "$commit"
	git -C "$work/$name" archive --format=tar.gz --prefix="$name/" "$commit" > "$dest/$name.tar.gz"
}
archive wayland-protocols https://gitlab.freedesktop.org/wayland/wayland-protocols.git 1.49 ee78491a237eaff9389a0ccf8680521d074407d3
archive wayland https://gitlab.freedesktop.org/wayland/wayland.git 1.25.0 3e673a438b0a9749e3bdf5cac4befac86333024c
archive wlroots https://gitlab.freedesktop.org/wlroots/wlroots.git 0.19.2 8c9e6b7c9f3c5344f456e97dc29dcd8d8a5f015b
cp "$(dirname "$0")/APKBUILD" "$dest/APKBUILD"
cp "$(dirname "$0")/wlroots-buffer-finish.diff" "$dest/wlroots-buffer-finish.diff"
printf '%s\n' '58d5c66ea7dcd76dbd78f5bf713fe33d033d4364b452302a1748dec694037741  wlroots-buffer-finish.diff' | (cd "$dest" && sha256sum -c -)
(cd "$dest" && sha256sum ./*.tar.gz ./wlroots-buffer-finish.diff > SOURCE-SHA256SUMS)
git rev-parse HEAD > "$dest/SOURCE-COMMIT"
