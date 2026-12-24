#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "xwayland_settings.h"

// Shares keys and buttons typed into Wayland windows with the Xwayland client, as KWin's XwaylandInputFilter does
// (tracker #1017, piece K, K25). The rules are in xwayland_settings.h; this file sends wl_keyboard.key,
// wl_keyboard.modifiers and wl_pointer.button straight to Xwayland's own resources on the seat, the way KWin's
// SeatInterface::keyboard()->sendKey(..., xwaylandClient) does, without moving focus.

struct wl_client;
struct wlr_keyboard;
struct wlr_seat;
struct xwayland_listen;

struct xwayland_listen *xwayland_listen_create(struct wlr_seat *seat);
void xwayland_listen_destroy(struct xwayland_listen *listen);

void xwayland_listen_set_settings(struct xwayland_listen *listen, const struct xwayland_settings *settings);
// The Xwayland server's Wayland client, or NULL while it isn't running.
void xwayland_listen_set_client(struct xwayland_listen *listen, struct wl_client *client);

// A key the seat just delivered to the focused client. `allowed` is false while the session is locked or the
// focused field is secret; then nothing new is shared (releases of shared presses still are).
void xwayland_listen_key(struct xwayland_listen *listen, struct wlr_keyboard *keyboard, uint32_t time_msec,
    uint32_t keycode, bool pressed, bool allowed);
// A button the seat just delivered.
void xwayland_listen_button(struct xwayland_listen *listen, uint32_t time_msec, uint32_t button, bool pressed,
    bool allowed);

// Calls `changed(data)` on org.kde.kconfig.notify ConfigChanged for /kwinrc (KConfigWatcher's notice of a
// settings page's write). `sd_bus_handle` is an sd_bus *. Free with xwayland_settings_unwatch.
void *xwayland_settings_watch(void *sd_bus_handle, void (*changed)(void *data), void *data);
void xwayland_settings_unwatch(void *watch);
