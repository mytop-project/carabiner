#ifndef CARABINER_WINDOW_THUMBNAILS_H
#define CARABINER_WINDOW_THUMBNAILS_H

#include <stdbool.h>
#include <wlr/util/box.h>

// Live window thumbnails that exist only inside the compositor (tracker #1017,
// piece C). A thumbnail is a scene subtree in one of the compositor's own
// layers that shows the buffers the window's client already attached (its
// root surface and subsurfaces), cropped to the window geometry and scaled by
// the renderer. Nothing is copied or read back and nothing is offered to any
// client: no protocol, no capture, so it needs no grant. Used by the window
// switcher and the overview.

struct wlr_scene_tree;
struct wlr_surface;
struct window_thumbnail;

struct window_thumbnail_source {
    struct wlr_surface *surface; // the window's root surface
    // The window geometry in surface-local coordinates (the part to show), asked again on every commit.
    struct wlr_box (*geometry)(void *data);
    // Called once when the surface unmaps or is destroyed. The thumbnail shows nothing after that and the
    // caller destroys it when convenient. Optional.
    void (*gone)(void *data);
    void *data;
};

// Fitting `width`x`height` into `max_width`x`max_height`, keeping the aspect ratio. Without `upscale` the size
// never grows past the original. Sizes are at least 1. Returns false for an empty source or box.
bool thumbnail_fit(int width, int height, int max_width, int max_height, bool upscale,
    int *out_width, int *out_height);

// The part of a surface at `surface` (surface-local box of the window) that falls inside `geometry`, and where
// it lands in a thumbnail `scale` times the geometry's size. False when nothing of it is visible.
bool thumbnail_piece(struct wlr_box surface, struct wlr_box geometry, double scale,
    struct wlr_box *visible, struct wlr_box *dest);

struct window_thumbnail *window_thumbnail_create(struct wlr_scene_tree *parent,
    const struct window_thumbnail_source *source);
// Fits the window into `box` (layout coordinates of the parent tree), centred. `upscale` lets a small window
// grow to fill the box (the overview never upscales, as KDE's; the switcher's cells don't either).
void window_thumbnail_place(struct window_thumbnail *thumbnail, struct wlr_box box, bool upscale);
// Where the window is drawn now, inside the box given to window_thumbnail_place.
struct wlr_box window_thumbnail_box(const struct window_thumbnail *thumbnail);
void window_thumbnail_set_enabled(struct window_thumbnail *thumbnail, bool enabled);
// Puts the thumbnail above its siblings (a window being dragged).
void window_thumbnail_raise(struct window_thumbnail *thumbnail);
bool window_thumbnail_live(const struct window_thumbnail *thumbnail);
void window_thumbnail_destroy(struct window_thumbnail *thumbnail);

#endif
