// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// Launch feedback as KDE draws it (KWin's startupfeedback effect): the starting app's icon bouncing next to
// the pointer until its window shows up or the timeout passes. This file holds the parts that need no
// compositor: reading KDE's klaunchrc, finding the app's .desktop file, and the size and bounce maths.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LAUNCH_FEEDBACK_ICON_NAME_MAX 256

struct launch_feedback_config {
    bool pointer;       // [FeedbackStyle] BusyCursor (default true): show anything by the pointer
    bool bouncing;      // [BusyCursorSettings] Bouncing (default true)
    bool blinking;      // [BusyCursorSettings] Blinking (default false)
    int timeout_ms;     // [BusyCursorSettings] Timeout in seconds (default 5)
};

void launch_feedback_config_defaults(struct launch_feedback_config *config);
// Reads klaunchrc at path over the defaults. A missing or unreadable file leaves the defaults.
void launch_feedback_read_config(const char *path, struct launch_feedback_config *config);
// The klaunchrc path for the session: $XDG_CONFIG_HOME/klaunchrc or $HOME/.config/klaunchrc.
bool launch_feedback_config_path(char *out, size_t size);

// An app id as xdg-activation carries it is a desktop file id. Only plain ids are looked up: letters,
// digits, '.', '_', '-' and '+', at most 200 bytes, not starting with '.'.
bool launch_feedback_valid_app_id(const char *app_id);

struct launch_app {
    bool found;
    bool notify;  // StartupNotify / X-KDE-StartupNotify, default true
    char icon[LAUNCH_FEEDBACK_ICON_NAME_MAX];  // empty: none, use system-run
};

// Finds applications/<app_id>.desktop in data_home, then each ':'-separated entry of data_dirs (NULL or
// empty: /usr/local/share:/usr/share) and reads its [Desktop Entry]. Hidden=true masks lower-priority entries.
bool launch_feedback_find_app(const char *app_id, const char *data_home, const char *data_dirs,
    struct launch_app *app);
// Reads one .desktop file (exposed for the tests).
bool launch_feedback_read_desktop_file(const char *path, struct launch_app *app);

// KWin: icon size = cursor size / 1.5, so 16 px for the default 24 px cursor.
int launch_feedback_icon_size(int cursor_size);
// KWin: distance from the pointer's hotspot to the icon's top left corner, before the bounce.
int launch_feedback_offset(int cursor_size);

struct launch_feedback_frame {
    int dx, dy;           // icon's top left corner relative to the pointer, already including the bounce
    int width, height;    // drawn size (squashed while bouncing)
};

// Where and how big to draw the icon elapsed_ms after the start. Not bouncing: still at the offset.
void launch_feedback_frame_at(int cursor_size, bool bouncing, uint32_t elapsed_ms,
    struct launch_feedback_frame *frame);

// Keeps the icon at least a quarter of the offset inside the output box (KWin does the same).
void launch_feedback_clamp(int cursor_size, int pointer_x, int pointer_y, int box_x, int box_y, int box_width,
    int box_height, struct launch_feedback_frame *frame);

// The compositor reads asynchronously; its helper must be able to write a complete icon.
int launch_feedback_pipe(int fds[2]);
