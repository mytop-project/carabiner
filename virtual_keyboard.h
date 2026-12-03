#pragma once

#include <stdbool.h>
#include <wayland-server-core.h>

// On-screen keyboard state (audit item G8): the private
// mytop_virtual_keyboard_v1 interface.

struct virtual_keyboard_host {
    void *data;
    struct wl_client *(*authorized_client)(void *data);
};

struct virtual_keyboard;

struct virtual_keyboard *virtual_keyboard_create(struct wl_display *display,
    const struct virtual_keyboard_host *host);
void virtual_keyboard_destroy(struct virtual_keyboard *keyboard);
bool virtual_keyboard_filter_global(const struct virtual_keyboard *keyboard,
    const struct wl_client *client, const struct wl_global *global, bool *visible);

// The compositor reports whether the keyboard-focused client has an enabled
// text input.
void virtual_keyboard_set_client_supports_text_input(struct virtual_keyboard *keyboard, bool supported);

bool virtual_keyboard_active(const struct virtual_keyboard *keyboard);
bool virtual_keyboard_visible(const struct virtual_keyboard *keyboard);
