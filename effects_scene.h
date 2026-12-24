// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include <wayland-server-core.h>
#include <wlr/util/box.h>

#include "effects.h"

// KWin's window and desktop animations drawn in the compositor's own scene:
// open/close (scale), minimise/restore (squash), maximise/tile (maximize),
// desktop switch (slide) and dim inactive. Clients can't start, stop or see an
// effect. Animated copies of a window are scene buffers that reference the
// window's last buffers and live in the same layer as the window, so they can
// never be drawn above a trusted prompt, the capture indicators or the lock
// screen, and they are hidden with the desktop layers when the session locks.
//
// Every call takes the window's scene tree (the node the compositor positions,
// whose origin is the window geometry's top-left) and its layout box (x, y as
// the tree's position in its parent, width and height of the window geometry).

struct wlr_scene_tree;
struct effects_scene;

struct effects_scene_host {
    void *data;
    // True while the session is locked: animations are finished at once.
    bool (*locked)(void *data);
};

struct effects_scene *effects_scene_create(struct wl_event_loop *loop, const struct effects_scene_host *host);
void effects_scene_destroy(struct effects_scene *fx);

// Re-reads kwinrc and kdeglobals (org.kde.KWin.reconfigure).
void effects_scene_reload(struct effects_scene *fx);
const struct effects_config *effects_scene_config(const struct effects_scene *fx);

// For org.kde.KWin.Effects (loadEffect, unloadEffect, isEffectLoaded): an
// in-memory override of the configured state until the next reload, as KWin does.
bool effects_scene_is_loaded(const struct effects_scene *fx, enum effect_id id);
void effects_scene_set_loaded(struct effects_scene *fx, enum effect_id id, bool loaded);
// Called when an effect is loaded or unloaded, so the owner can refresh (may be NULL).
void effects_scene_set_changed_handler(struct effects_scene *fx, void (*changed)(void *data, enum effect_id id),
    void *data);

// The window was just mapped and shown (scale in).
void effects_scene_window_opened(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box);
// The window is being unmapped while visible (scale out). Call before the tree is hidden or destroyed.
void effects_scene_window_closing(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box);
// The window is being minimised while visible; `icon` is its task manager icon in the same
// coordinates, or NULL when unknown (it then shrinks into its centre, KDE's fallback).
void effects_scene_window_minimizing(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box,
    const struct wlr_box *icon);
// The window was just restored from minimised and shown again.
void effects_scene_window_restored(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box,
    const struct wlr_box *icon);
// The window is about to be maximised, restored, tiled or untiled (call with the old box).
void effects_scene_window_geometry_changing(struct effects_scene *fx, struct wlr_scene_tree *tree,
    struct wlr_box box);
// The window committed; `box` is its current layout box.
void effects_scene_window_committed(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box);
// The window became active or inactive (dim inactive). `dimmable` is false for windows
// KDE's defaults never dim (keep-above, panels).
void effects_scene_window_activated(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box,
    bool active, bool dimmable);

// The visible desktop is about to change. Call before the compositor shows and hides
// windows for the new desktop. `layers` are the layers holding windows (they move during
// the slide); `direction` is +1 when the new desktop is to the right, -1 to the left;
// `layout` is the whole output layout.
void effects_scene_desktop_switching(struct effects_scene *fx, struct wlr_scene_tree *const *layers,
    size_t layer_count, int direction, struct wlr_box layout);

// A new xdg popup (menus, tooltips) drawn by `tree`: it fades in when shown and out when
// hidden, as KWin's fadingpopups does. Follows the popup by itself until it is destroyed.
struct wlr_xdg_popup;
void effects_scene_popup_created(struct effects_scene *fx, struct wlr_xdg_popup *popup, struct wlr_scene_tree *tree);

// True while any animation runs.
bool effects_scene_animating(const struct effects_scene *fx);
// Ends every animation now (lock, shutdown).
void effects_scene_finish_all(struct effects_scene *fx);
