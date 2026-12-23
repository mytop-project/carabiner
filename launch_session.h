// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// Runs launch feedback inside the compositor: keeps the list of starting apps, tells the shell's task manager
// (activation_feedback), and draws the bouncing icon next to the pointer. The icon is rasterised by the
// rainbow-launch-icon helper process, never inside the compositor.

#include <stdbool.h>
#include <sys/types.h>
#include <wayland-server-core.h>

struct activation_feedback;
struct wlr_scene_tree;

struct launch_session_pointer {
    double x, y;                   // layout coordinates
    int box_x, box_y, box_width, box_height;  // the output under the pointer
    float scale;
    bool hidden;                   // no visible pointer: no icon (KWin does the same)
};

struct launch_session_host {
    void *data;
    struct wl_event_loop *loop;
    struct wlr_scene_tree *layer;  // above windows, below the lock screen
    struct activation_feedback *feedback;
    const char *helper_path;       // NULL or missing: task manager feedback only
    int cursor_size;
    void (*pointer)(void *data, struct launch_session_pointer *pointer);
    // The app id of the active window, or NULL.
    const char *(*active_app_id)(void *data);
    // Hands a started child process to the compositor's reaper.
    void (*track_child)(void *data, pid_t pid);
};

struct launch_session *launch_session_create(const struct launch_session_host *host);
// A granted activation token named app_id (a desktop file id). token is the token string.
void launch_session_start(struct launch_session *session, const char *app_id, const char *token);
// A client asked for activation with this token.
void launch_session_token_used(struct launch_session *session, const char *token);
// A window with this app id is showing.
void launch_session_window_shown(struct launch_session *session, const char *app_id);
void launch_session_pointer_moved(struct launch_session *session);
// Ends every startup now (the session locked).
void launch_session_clear(struct launch_session *session);
void launch_session_destroy(struct launch_session *session);
