#pragma once

#include <stdbool.h>
#include <wayland-server-core.h>

struct wlr_surface;

// zwp_input_panel_v1: the on-screen keyboard's own window (tracker #1018,
// 3.4). Only the keyboard's private connection may see and bind the global.
// The module gives the surface its role and tells the host what the keyboard
// asked for; placing, showing and hit-testing it is the host's job.

// kwinrc [Wayland] VirtualKeyboardMode values (KWin's VirtualKeyboardVisibility).
enum {
    INPUT_PANEL_SHOW_NEVER = 0,
    INPUT_PANEL_SHOW_NON_MOUSE = 1,
    INPUT_PANEL_SHOW_ANY = 2,
};

enum input_panel_mode {
    INPUT_PANEL_NONE = 0,
    INPUT_PANEL_TOPLEVEL,   // set_toplevel: the keyboard itself, along the bottom of the screen
    INPUT_PANEL_OVERLAY,    // set_overlay_panel: a small popup by the text cursor
};

struct input_panel_host {
    void *data;
    struct wl_client *(*authorized_client)(void *data);
    // The keyboard chose (or changed) what the surface is for.
    void (*mode_set)(void *data, struct wlr_surface *surface, enum input_panel_mode mode);
    // A commit of a surface that has a mode, after it was mapped or unmapped.
    void (*committed)(void *data, struct wlr_surface *surface);
    // The surface stopped being a panel (surface or connection gone). Called once.
    void (*removed)(void *data, struct wlr_surface *surface);
};

struct input_panel;

struct input_panel *input_panel_create(struct wl_display *display, const struct input_panel_host *host);
void input_panel_destroy(struct input_panel *panel);
bool input_panel_filter_global(const struct input_panel *panel, const struct wl_client *client,
    const struct wl_global *global, bool *visible);
// What the keyboard last asked for this surface; NONE for any other surface.
enum input_panel_mode input_panel_surface_mode(const struct wlr_surface *surface);
