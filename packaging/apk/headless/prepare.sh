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
archive wlroots https://gitlab.freedesktop.org/wlroots/wlroots.git 0.19.3 88a869855742281c98c22cab9641b317b8d065ef
cp "$(dirname "$0")/APKBUILD" "$dest/APKBUILD"
(cd "$dest" && sha256sum ./*.tar.gz > SOURCE-SHA256SUMS)
git rev-parse HEAD > "$dest/SOURCE-COMMIT"
