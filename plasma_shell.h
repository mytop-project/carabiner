// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>
#include <wayland-server-core.h>

struct plasma_shell;
struct wlr_surface;

struct plasma_shell_host {
    void *data;
    struct wl_client *(*authorized_client)(void *data);
    void (*changed)(void *data, const struct wlr_surface *surface);
};

struct plasma_shell *plasma_shell_create(struct wl_display *display, const struct plasma_shell_host *host);
bool plasma_shell_filter_global(struct plasma_shell *shell, const struct wl_client *client,
    const struct wl_global *global, bool *visible);
bool plasma_shell_is_applet_popup(struct plasma_shell *shell, const struct wlr_surface *surface);
bool plasma_shell_applet_position(struct plasma_shell *shell, const struct wlr_surface *surface, int *x, int *y);
void plasma_shell_destroy(struct plasma_shell *shell);
