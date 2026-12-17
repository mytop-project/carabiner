#pragma once

// org_kde_kwin_dpms_manager: lets Power Devil (through libkscreen) blank and
// wake a display. The module keeps no display state of its own. The host
// resolves a wl_output resource to an opaque key, reports whether it can blank
// that display, whether it is on, and acts on a request. The host calls
// dpms_output_changed() after it changes a display, and dpms_output_gone()
// before the key becomes invalid.

#include <stdbool.h>
#include <wayland-server-core.h>

struct dpms;

struct dpms_host {
    // Returns a key for the wl_output resource, or NULL when it is not a display.
    void *(*lookup)(void *data, struct wl_resource *output);
    bool (*supported)(void *data, void *key);
    bool (*is_on)(void *data, void *key);
    // A request to blank (on == false) or wake a display. The host may refuse.
    void (*request)(void *data, void *key, bool on);
    void *data;
};

struct dpms *dpms_create(struct wl_display *display, const struct dpms_host *host);
void dpms_destroy(struct dpms *dpms);
void dpms_output_changed(struct dpms *dpms, void *key);
void dpms_output_gone(struct dpms *dpms, void *key);
