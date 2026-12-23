// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// org_kde_plasma_activation_feedback v1 (KDE plasma-window-management): tells the shell which app is
// starting, so its task manager can show a "starting" entry (KDE's WaylandStartupTasksModel). Offered to the
// shell's private connection only.

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

struct activation_feedback;

struct activation_feedback_host {
    void *data;
    struct wl_client *(*authorized_client)(void *data);
};

struct activation_feedback *activation_feedback_create(struct wl_display *display,
    const struct activation_feedback_host *host);
bool activation_feedback_filter_global(struct activation_feedback *feedback, const struct wl_client *client,
    const struct wl_global *global, bool *visible);
// Announces a starting app to every bound shell. Returns an id for activation_feedback_finish, 0 if nothing
// was announced (no shell bound, or no memory).
uint32_t activation_feedback_start(struct activation_feedback *feedback, const char *app_id);
// The app's window appeared, or the startup expired. Safe with an unknown or already finished id.
void activation_feedback_finish(struct activation_feedback *feedback, uint32_t id);
void activation_feedback_destroy(struct activation_feedback *feedback);
