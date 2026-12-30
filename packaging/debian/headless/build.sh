#!/bin/sh
# Exact native Debian 13 hosted compositor package. Stock libraries remain untouched.
set -eu
inputs="$1"; out="$2"; arch="$3"
test "$(dpkg --print-architecture)" = "$arch"
. /etc/os-release
test "$ID" = debian && test "$VERSION_ID" = 13
(cd "$inputs" && sha256sum -c SOURCE-SHA256SUMS)
export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y --no-install-recommends build-essential dpkg-dev meson ninja-build pkg-config python3 patch \
    libwayland-dev wayland-protocols libexpat1-dev libxml2-dev libxkbcommon-dev libdrm-dev libpixman-1-dev \
    libpango1.0-dev libcairo2-dev libinput-dev libgbm-dev libegl-dev libgles-dev libgl-dev \
    libudev-dev libsystemd-dev libcap-dev libdisplay-info-dev libseat-dev libliftoff-dev libxcb1-dev \
    libxcb-composite0-dev libxcb-dri3-dev libxcb-errors-dev libxcb-ewmh-dev libxcb-icccm4-dev libxcb-image0-dev \
    libxcb-present-dev libxcb-render0-dev libxcb-render-util0-dev libxcb-res0-dev libxcb-shm0-dev libxcb-xfixes0-dev \
    libxcb-xinput-dev libxcb-xkb-dev libx11-xcb-dev liblcms2-dev libvulkan-dev glslang-tools hwdata xwayland
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for src in carabiner wayland wayland-protocols wlroots; do tar -xzf "$inputs/$src.tar.gz" -C "$work"; done
cp "$inputs/wlroots-buffer-finish.diff" "$work/"
# The exact private scanner, protocol data and wlroots sources are shared with the qualified Alpine 3.23 lane.
meson setup "$work/scanner-build" "$work/wayland" \
    --prefix="$work/scanner-prefix" --libdir=lib --buildtype=release \
    -Dscanner=true -Dlibraries=false -Dtests=false -Ddocumentation=false -Ddtd_validation=true
meson install -C "$work/scanner-build"
export PATH="$work/scanner-prefix/bin:$PATH"
export PKG_CONFIG_PATH="$work/scanner-prefix/lib/pkgconfig:$work/scanner-prefix/share/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
test "$(pkg-config --modversion wayland-scanner)" = 1.25.0
meson setup "$work/protocol-build" "$work/wayland-protocols" \
    --prefix="$work/protocol-prefix" --buildtype=release -Dtests=false
meson install -C "$work/protocol-build"
export PKG_CONFIG_PATH="$work/protocol-prefix/share/pkgconfig:$PKG_CONFIG_PATH"
test "$(pkg-config --modversion wayland-protocols)" = 1.49
printf '%s\n' '58d5c66ea7dcd76dbd78f5bf713fe33d033d4364b452302a1748dec694037741  wlroots-buffer-finish.diff' | (cd "$work" && sha256sum -c -)
patch --batch --forward --fuzz=0 -p1 -d "$work/wlroots" < "$work/wlroots-buffer-finish.diff"
meson setup "$work/wlroots-build" "$work/wlroots" \
    --prefix="$work/wlroots-prefix" --libdir=lib --buildtype=release \
    -Ddefault_library=static -Dexamples=false -Dcolor-management=enabled --wrap-mode=nodownload
meson compile -C "$work/wlroots-build"
meson install -C "$work/wlroots-build"
export PKG_CONFIG_PATH="$work/wlroots-prefix/lib/pkgconfig:$PKG_CONFIG_PATH"
test "$(pkg-config --modversion wlroots-0.19)" = 0.19.2
test "$(pkg-config --variable=libdir wlroots-0.19)" = "$work/wlroots-prefix/lib"
test -f "$work/wlroots-prefix/lib/libwlroots-0.19.a"
test ! -e "$work/wlroots-prefix/lib/libwlroots-0.19.so"
cd "$work/carabiner"
meson setup build --prefix=/usr --buildtype=release --wrap-mode=nodownload \
    -Dwlroots_source_dir="$work/wlroots" -Dwlroots_static=true \
    -Dlaunch_icon_helper=disabled -Ddecoration_helper=disabled
meson compile -C build mytop-compositor mytop-host-attach test-output-management
readelf -d build/mytop-compositor > "$work/compositor-needed"
if grep -F NEEDED "$work/compositor-needed" | grep -q libwlroots; then
    echo "ERROR: compositor dynamically depends on the distribution wlroots" >&2; exit 1
fi
python3 tests/test_host_broker.py "$work/carabiner/build/mytop-host-attach"
meson test -C build output-management --print-errorlogs
grep -Fq "output management: all checks passed" build/meson-logs/testlog.txt
# Standard Debian binary package with automatically calculated dynamic runtime dependencies.
pkg=mytop-compositor-headless
version=$(cat "$inputs/SOURCE-VERSION")
mkdir -p debian "$work/package/DEBIAN"
printf 'Source: %s\nSection: x11\nPriority: optional\nMaintainer: Onii Mediaworks <6968622+bi0shacker001@users.noreply.github.com>\n\nPackage: %s\nArchitecture: any\nDescription: Carabiner hosted compositor\n' "$pkg" "$pkg" > debian/control
depends=$(dpkg-shlibdeps -O -e build/mytop-compositor -e build/mytop-host-attach | sed -n 's/^shlibs:Depends=//p')
test -n "$depends"
cat > "$work/package/DEBIAN/control" <<EOF
Package: $pkg
Version: $version
Architecture: $arch
Maintainer: Onii Mediaworks <6968622+bi0shacker001@users.noreply.github.com>
Section: x11
Priority: optional
Depends: $depends, xkb-data, fonts-dejavu-core
Recommends: xwayland
Description: Carabiner compositor and private hosted endpoint receiver
 Native hosted Wayland compositor with private static wlroots.
EOF
install -Dm755 build/mytop-compositor "$work/package/usr/bin/mytop-compositor"
install -Dm755 build/mytop-host-attach "$work/package/usr/bin/mytop-host-attach"
doc="$work/package/usr/share/doc/$pkg"
install -Dm644 LICENSE "$doc/copyright"
install -Dm644 "$work/wlroots/LICENSE" "$doc/wlroots-LICENSE"
cp "$inputs/SOURCE-COMMIT" "$doc/SOURCE-COMMIT"
printf '%s\n' \
    'wlroots source: 8c9e6b7c9f3c5344f456e97dc29dcd8d8a5f015b (0.19.2)' \
    'upstream fix: 4279ee509110b020f197351b3fef37fe23ea9e04' \
    'patch SHA256: 58d5c66ea7dcd76dbd78f5bf713fe33d033d4364b452302a1748dec694037741' \
    'linkage: static, private to mytop-compositor' > "$doc/wlroots-source.txt"
mkdir -p "$out"
dpkg-deb --build --root-owner-group "$work/package" "$out/${pkg}_${version}_${arch}.deb"
dpkg-deb --info "$out/"*.deb
cp "$inputs/SOURCE-COMMIT" "$inputs/SOURCE-VERSION" "$inputs/SOURCE-SHA256SUMS" "$out/"
(cd "$out" && sha256sum ./*.deb SOURCE-COMMIT SOURCE-VERSION SOURCE-SHA256SUMS > SHA256SUMS)
