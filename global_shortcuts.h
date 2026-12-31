#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wayland-server-core.h>

// Key grabs for the session's global shortcut host (audit item G2): the
// private mytop_global_shortcuts_v1 interface.

#define GLOBAL_SHORTCUTS_MAX_GRABS 1024

struct global_shortcuts_host {
    void *data;
    // The only client allowed to see and bind the global.
    struct wl_client *(*authorized_client)(void *data);
    // True while grabs must be inert, for example under a session lock.
    bool (*locked)(void *data);
};

struct global_shortcuts;

struct global_shortcuts *global_shortcuts_create(struct wl_display *display,
    const struct global_shortcuts_host *host);
void global_shortcuts_destroy(struct global_shortcuts *shortcuts);

// For wl_display_set_global_filter: returns true when the global belongs to
// this module, and stores whether the client may see it.
bool global_shortcuts_filter_global(const struct global_shortcuts *shortcuts,
    const struct wl_client *client, const struct wl_global *global, bool *visible);

// The compositor calls this after its own accelerators declined the key.
// `keysym` is the key's first-level symbol and `modifiers` the
// MYTOP_GLOBAL_SHORTCUTS_V1_MODIFIER_* mask. Returns true when the host owns
// the event, in which case the caller must not deliver it to any client.
bool global_shortcuts_key(struct global_shortcuts *shortcuts, uint32_t time_msec,
    uint32_t keycode, uint32_t keysym, uint32_t modifiers, bool pressed);

// Tells the host the grabs are on or off. Call when the session lock changes.
void global_shortcuts_lock_changed(struct global_shortcuts *shortcuts);

bool global_shortcuts_has_host(const struct global_shortcuts *shortcuts);

// A keyboard went away (or the seat changed): the host hears the release of every key whose press it got, and the
// held state is cleared, so a key pressed on an unplugged keyboard never stays held.
void global_shortcuts_release_all(struct global_shortcuts *shortcuts, uint32_t time_msec);
// How many keys the host holds now (for tests and diagnosis).
size_t global_shortcuts_held(const struct global_shortcuts *shortcuts);
