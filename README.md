# Mytop compositor

A standalone Wayland compositor component built with C, Meson, and wlroots
0.19. It has no Android, container engine, shell toolkit, or Compose dependency.
The component lives here for development and has its own build and installation
boundary.

It uses wlroots backend discovery for direct DRM/KMS and nested Wayland. It can
also start with wlroots' headless backend. It enables outputs, draws xdg-shell
windows and popups, forwards pointer and keyboard input, and provides the normal
Wayland seat clipboard within a session. It prints its new `WAYLAND_DISPLAY`
on standard output after the backend starts. A nested client can use that
socket independently of the parent display.

## Build and run

The build needs Meson, Ninja, a C compiler, pkg-config, and the Wayland server,
Wayland protocols, wlroots 0.19, and xkbcommon development packages. It generates
the xdg-shell server header with `wayland-scanner`.

```sh
meson setup /tmp/mytop-compositor-build native/compositor
meson compile -C /tmp/mytop-compositor-build
WLR_BACKENDS=wayland /tmp/mytop-compositor-build/mytop-compositor
```

The nested example starts from an existing Wayland session. Direct DRM
operation needs a usable seat and graphics device. For a display-less run,
wlroots accepts `WLR_BACKENDS=headless WLR_HEADLESS_OUTPUTS=1`.

## Session and integration boundaries

The current compositor has basic window placement and click-to-focus. The
native desktop session should keep its provisional backend until the new
compositor supports layer shell and exclusive zones, a usable window and
workspace workflow, and session lock. Droidtop's embedded desktop additionally
needs the existing host bridge operations or negotiated replacements.

Windowcast owns capture transport and remote control. Its Wayland adapter uses
foreign-toplevel discovery, image capture source and image-copy capture, and
virtual pointer and keyboard. This server does not advertise those privileged
globals. A future integration must bind discovery, capture, clipboard transfer
and input to authorized clients and scopes, and revoke grants when a session
ends. The standard seat clipboard here serves a single session without
compartment isolation. Fibrewall and the container engine own the enforcement
and workload lifecycle outside this display server.

See [tracker #919](https://github.com/mytop-project/tracker/issues/919) and the
[wlroots API reference](https://wlroots.pages.freedesktop.org/wlroots/).
