#!/bin/sh
set -eu
compositor="$1"
protocols="$2"
fixture=$(mktemp -d)
trap 'rm -rf "$fixture"' EXIT
generate() {
    wayland-scanner client-header "$1" "$fixture/$2-client.h"
    wayland-scanner private-code "$1" "$fixture/$2.c"
}
wayland_protocols=$(pkg-config --variable=pkgdatadir wayland-protocols)
generate "$wayland_protocols/stable/xdg-shell/xdg-shell.xml" xdg-shell
generate "$protocols/wlr-layer-shell-unstable-v1.xml" wlr-layer-shell
generate "$protocols/wlr-screencopy-unstable-v1.xml" wlr-screencopy
generate "$protocols/wlr-virtual-pointer-unstable-v1.xml" wlr-virtual-pointer
generate "$protocols/virtual-keyboard-unstable-v1.xml" virtual-keyboard
generate "$protocols/wlr-foreign-toplevel-management-unstable-v1.xml" wlr-foreign-toplevel
generate "$wayland_protocols/staging/ext-data-control/ext-data-control-v1.xml" ext-data-control
generate protocols/mytop-host-outputs-v1.xml mytop-host-outputs
cc -std=c11 -Wall -Wextra -Werror -I"$fixture" tests/test_headless_desktop.c \
    "$fixture/xdg-shell.c" "$fixture/wlr-layer-shell.c" "$fixture/wlr-screencopy.c" "$fixture/wlr-virtual-pointer.c" "$fixture/virtual-keyboard.c" "$fixture/wlr-foreign-toplevel.c" "$fixture/ext-data-control.c" "$fixture/mytop-host-outputs.c" \
    $(pkg-config --cflags --libs wayland-client xkbcommon) -o "$fixture/test-headless-desktop"
"$fixture/test-headless-desktop" "$compositor"
# Same compositor, but the endpoint now crosses an actual SCM_RIGHTS broker
# before exec, just as the primary container launchers will transfer it.
if [ "$#" -eq 3 ]; then
    helper="$3"
    test -x "$helper"
else
    helper="$fixture/mytop-host-attach"
    cc -std=c11 -Wall -Wextra -Werror "-DMYTOP_COMPOSITOR_PATH=\"$compositor\"" headless_host_attach.c -o "$helper"
fi
"$fixture/test-headless-desktop" "$compositor" "$helper"
python3 tests/test_host_broker.py "$helper"
