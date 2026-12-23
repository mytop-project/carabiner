// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// xdg-session-management-v1 (wayland-protocols staging), served as KWin 6.8 serves it
// (src/wayland/xdgsession_v1.cpp, XdgToplevelWindow::initialize and handleRoleDestroyed): an app asks
// for a session, adds or restores its toplevels by name, and gets each restored toplevel's place back.
// The store is session_restore.c's. Sessions belong to who made them (the host, or one compartment);
// session ids are always made here. Tracker #1017, K22.

#include <stdbool.h>
#include <stddef.h>
#include <wayland-server-core.h>

#include "session_restore.h"

struct session_management;

struct session_management_host {
    void *data;
    // Who the client is: "host", or "compartment:<id>". Sessions of one owner are invisible to others.
    void (*owner)(void *data, struct wl_client *client, char *out, size_t size);
    // The compositor's toplevel behind an xdg_toplevel resource (the key used below), NULL if none.
    void *(*toplevel)(void *data, struct wl_resource *xdg_toplevel);
    // Whether the toplevel's surface has already had its first commit.
    bool (*committed)(void *data, void *toplevel);
    // The window's state now, for a toplevel about to go away. False if it has no window.
    bool (*capture)(void *data, void *toplevel, struct session_window_state *state);
};

// `store_path` NULL: $XDG_STATE_HOME/carabiner/session-restore.v1 (in memory only if that can't be found).
struct session_management *session_management_create(struct wl_display *display,
    const struct session_management_host *host, const char *store_path);
// The toplevel's initial commit, before its first configure. True, with the stored state, when the app
// asked for it to be restored and the session holds it; the restored event has then been sent.
bool session_management_initial_commit(struct session_management *manager, void *toplevel,
    struct session_window_state *state);
// At map: the state the initial commit returned, once. False when the toplevel isn't being restored.
bool session_management_take_restored(struct session_management *manager, void *toplevel,
    struct session_window_state *state);
// Stores the window's state if the toplevel is in a live session (at logout, for every window).
void session_management_record(struct session_management *manager, void *toplevel,
    const struct session_window_state *state);
// Writes the store now if it changed.
void session_management_flush(struct session_management *manager);
void session_management_destroy(struct session_management *manager);
