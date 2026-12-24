#include "window_thumbnails.h"

#include <math.h>
#include <stdlib.h>
#include <time.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_scene.h>

// A window with more surfaces than this shows the first ones only (bottom to top).
#define THUMBNAIL_MAX_PIECES 32
// Client-controlled sizes are clamped before any arithmetic.
#define THUMBNAIL_MAX_SIDE 32768

struct thumbnail_piece {
    struct wlr_scene_buffer *buffer;
    struct wl_listener frame_done;
    struct window_thumbnail *owner;
};

struct window_thumbnail {
    struct window_thumbnail_source source;
    struct wlr_scene_tree *tree;
    struct wlr_box box;   // the box given to place(), parent coordinates
    struct wlr_box drawn; // where the window is drawn, parent coordinates
    double scale;
    bool upscale, live, placed;
    struct thumbnail_piece pieces[THUMBNAIL_MAX_PIECES];
    size_t piece_count;
    struct wl_listener commit, unmap, destroy, tree_destroy;
};

bool thumbnail_fit(int width, int height, int max_width, int max_height, bool upscale,
        int *out_width, int *out_height) {
    if (width <= 0 || height <= 0 || max_width <= 0 || max_height <= 0) return false;
    if (width > THUMBNAIL_MAX_SIDE) width = THUMBNAIL_MAX_SIDE;
    if (height > THUMBNAIL_MAX_SIDE) height = THUMBNAIL_MAX_SIDE;
    double scale = fmin((double)max_width / width, (double)max_height / height);
    if (!upscale && scale > 1) scale = 1;
    int w = (int)lround(width * scale), h = (int)lround(height * scale);
    *out_width = w < 1 ? 1 : w > max_width ? max_width : w;
    *out_height = h < 1 ? 1 : h > max_height ? max_height : h;
    return true;
}

bool thumbnail_piece(struct wlr_box surface, struct wlr_box geometry, double scale,
        struct wlr_box *visible, struct wlr_box *dest) {
    if (!(scale > 0) || !wlr_box_intersection(visible, &surface, &geometry)) return false;
    const double left = (visible->x - geometry.x) * scale, top = (visible->y - geometry.y) * scale;
    const double right = (visible->x + visible->width - geometry.x) * scale;
    const double bottom = (visible->y + visible->height - geometry.y) * scale;
    // Rounding both edges keeps neighbouring pieces seamless.
    dest->x = (int)lround(left);
    dest->y = (int)lround(top);
    dest->width = (int)lround(right) - dest->x;
    dest->height = (int)lround(bottom) - dest->y;
    if (dest->width < 1) dest->width = 1;
    if (dest->height < 1) dest->height = 1;
    return true;
}

static struct wlr_box current_geometry(const struct window_thumbnail *thumbnail) {
    struct wlr_box geometry = thumbnail->source.geometry
        ? thumbnail->source.geometry(thumbnail->source.data) : (struct wlr_box){0};
    struct wlr_surface *surface = thumbnail->source.surface;
    if (geometry.width <= 0 || geometry.height <= 0) {
        geometry = (struct wlr_box){.width = surface->current.width, .height = surface->current.height};
    }
    if (geometry.width > THUMBNAIL_MAX_SIDE) geometry.width = THUMBNAIL_MAX_SIDE;
    if (geometry.height > THUMBNAIL_MAX_SIDE) geometry.height = THUMBNAIL_MAX_SIDE;
    return geometry;
}

static void send_frame_done(struct wlr_surface *surface, int sx, int sy, void *data) {
    (void)sx;
    (void)sy;
    wlr_surface_send_frame_done(surface, data);
}

// The real window may be covered (overview backdrop) or see-through (switcher highlight), in which case the
// scene sends its surfaces no frame events. The thumbnail is on screen, so it keeps the client drawing.
static void piece_frame_done(struct wl_listener *listener, void *data) {
    (void)data; // the event's layout differs between wlroots releases; only the time is needed
    struct thumbnail_piece *piece = wl_container_of(listener, piece, frame_done);
    struct window_thumbnail *thumbnail = piece->owner;
    if (!thumbnail->live) return;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_surface_for_each_surface(thumbnail->source.surface, send_frame_done, &now);
}

static bool piece_accepts_input(struct wlr_scene_buffer *buffer, double *sx, double *sy) {
    (void)buffer;
    (void)sx;
    (void)sy;
    return false;
}

static void drop_piece(struct thumbnail_piece *piece) {
    if (!piece->buffer) return;
    wl_list_remove(&piece->frame_done.link);
    wlr_scene_node_destroy(&piece->buffer->node);
    piece->buffer = NULL;
}

struct sync_state {
    struct window_thumbnail *thumbnail;
    struct wlr_box geometry;
    size_t index;
};

static void sync_surface(struct wlr_surface *surface, int sx, int sy, void *data) {
    struct sync_state *state = data;
    struct window_thumbnail *thumbnail = state->thumbnail;
    if (state->index >= THUMBNAIL_MAX_PIECES || !surface->buffer) return;
    const struct wlr_surface_state *current = &surface->current;
    struct wlr_box visible, dest;
    const struct wlr_box local = {sx, sy, current->width, current->height};
    if (local.width <= 0 || local.height <= 0
            || !thumbnail_piece(local, state->geometry, thumbnail->scale, &visible, &dest)) return;
    struct wlr_fbox source;
    wlr_surface_get_buffer_source_box(surface, &source);
    if (current->transform == WL_OUTPUT_TRANSFORM_NORMAL) {
        // Crop the buffer to the visible part. Other transforms show the whole surface.
        const double fx = source.width / local.width, fy = source.height / local.height;
        source.x += (visible.x - local.x) * fx;
        source.y += (visible.y - local.y) * fy;
        source.width = visible.width * fx;
        source.height = visible.height * fy;
    } else if (visible.width != local.width || visible.height != local.height) {
        thumbnail_piece(local, local, thumbnail->scale, &visible, &dest);
        dest.x += (int)lround((local.x - state->geometry.x) * thumbnail->scale);
        dest.y += (int)lround((local.y - state->geometry.y) * thumbnail->scale);
    }
    struct thumbnail_piece *piece = &thumbnail->pieces[state->index];
    if (!piece->buffer) {
        piece->buffer = wlr_scene_buffer_create(thumbnail->tree, &surface->buffer->base);
        if (!piece->buffer) return;
        // A thumbnail is the compositor's own picture: pointer and touch never reach the client through it.
        piece->buffer->point_accepts_input = piece_accepts_input;
        piece->owner = thumbnail;
        piece->frame_done.notify = piece_frame_done;
        wl_signal_add(&piece->buffer->events.frame_done, &piece->frame_done);
    } else {
        wlr_scene_buffer_set_buffer(piece->buffer, &surface->buffer->base);
        wlr_scene_node_raise_to_top(&piece->buffer->node);
    }
    wlr_scene_buffer_set_source_box(piece->buffer, &source);
    wlr_scene_buffer_set_transform(piece->buffer, current->transform);
    wlr_scene_buffer_set_dest_size(piece->buffer, dest.width, dest.height);
    wlr_scene_node_set_position(&piece->buffer->node, dest.x, dest.y);
    state->index++;
}

static void sync(struct window_thumbnail *thumbnail) {
    if (!thumbnail->tree || !thumbnail->live || !thumbnail->placed) return;
    const struct wlr_box geometry = current_geometry(thumbnail);
    int width, height;
    if (!thumbnail_fit(geometry.width, geometry.height, thumbnail->box.width, thumbnail->box.height,
            thumbnail->upscale, &width, &height)) {
        wlr_scene_node_set_enabled(&thumbnail->tree->node, false);
        return;
    }
    thumbnail->scale = (double)width / geometry.width;
    thumbnail->drawn = (struct wlr_box){thumbnail->box.x + (thumbnail->box.width - width) / 2,
        thumbnail->box.y + (thumbnail->box.height - height) / 2, width, height};
    wlr_scene_node_set_position(&thumbnail->tree->node, thumbnail->drawn.x, thumbnail->drawn.y);
    struct sync_state state = {.thumbnail = thumbnail, .geometry = geometry};
    wlr_surface_for_each_surface(thumbnail->source.surface, sync_surface, &state);
    for (size_t i = state.index; i < thumbnail->piece_count; i++) drop_piece(&thumbnail->pieces[i]);
    thumbnail->piece_count = state.index;
}

static void lose_surface(struct window_thumbnail *thumbnail) {
    if (!thumbnail->live) return;
    thumbnail->live = false;
    wl_list_remove(&thumbnail->commit.link);
    wl_list_remove(&thumbnail->unmap.link);
    wl_list_remove(&thumbnail->destroy.link);
    for (size_t i = 0; i < thumbnail->piece_count; i++) drop_piece(&thumbnail->pieces[i]);
    thumbnail->piece_count = 0;
    if (thumbnail->source.gone) thumbnail->source.gone(thumbnail->source.data);
}

static void handle_commit(struct wl_listener *listener, void *data) {
    (void)data;
    struct window_thumbnail *thumbnail = wl_container_of(listener, thumbnail, commit);
    sync(thumbnail);
}

static void handle_unmap(struct wl_listener *listener, void *data) {
    (void)data;
    struct window_thumbnail *thumbnail = wl_container_of(listener, thumbnail, unmap);
    lose_surface(thumbnail);
}

static void handle_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct window_thumbnail *thumbnail = wl_container_of(listener, thumbnail, destroy);
    lose_surface(thumbnail);
}

// The parent tree may be torn down before the thumbnail is destroyed; the scene then frees the pieces itself.
static void handle_tree_destroy(struct wl_listener *listener, void *data) {
    (void)data;
    struct window_thumbnail *thumbnail = wl_container_of(listener, thumbnail, tree_destroy);
    for (size_t i = 0; i < thumbnail->piece_count; i++) {
        if (thumbnail->pieces[i].buffer) {
            wl_list_remove(&thumbnail->pieces[i].frame_done.link);
            thumbnail->pieces[i].buffer = NULL;
        }
    }
    thumbnail->piece_count = 0;
    wl_list_remove(&thumbnail->tree_destroy.link);
    thumbnail->tree = NULL;
}

struct window_thumbnail *window_thumbnail_create(struct wlr_scene_tree *parent,
        const struct window_thumbnail_source *source) {
    if (!parent || !source || !source->surface || !source->surface->mapped) return NULL;
    struct window_thumbnail *thumbnail = calloc(1, sizeof(*thumbnail));
    if (!thumbnail) return NULL;
    thumbnail->tree = wlr_scene_tree_create(parent);
    if (!thumbnail->tree) {
        free(thumbnail);
        return NULL;
    }
    thumbnail->source = *source;
    thumbnail->live = true;
    thumbnail->commit.notify = handle_commit;
    wl_signal_add(&source->surface->events.commit, &thumbnail->commit);
    thumbnail->unmap.notify = handle_unmap;
    wl_signal_add(&source->surface->events.unmap, &thumbnail->unmap);
    thumbnail->destroy.notify = handle_destroy;
    wl_signal_add(&source->surface->events.destroy, &thumbnail->destroy);
    thumbnail->tree_destroy.notify = handle_tree_destroy;
    wl_signal_add(&thumbnail->tree->node.events.destroy, &thumbnail->tree_destroy);
    return thumbnail;
}

void window_thumbnail_place(struct window_thumbnail *thumbnail, struct wlr_box box, bool upscale) {
    if (!thumbnail) return;
    thumbnail->box = box;
    thumbnail->upscale = upscale;
    thumbnail->placed = true;
    sync(thumbnail);
}

struct wlr_box window_thumbnail_box(const struct window_thumbnail *thumbnail) {
    return thumbnail && thumbnail->live ? thumbnail->drawn : (struct wlr_box){0};
}

void window_thumbnail_set_enabled(struct window_thumbnail *thumbnail, bool enabled) {
    if (thumbnail && thumbnail->tree) wlr_scene_node_set_enabled(&thumbnail->tree->node, enabled);
}

void window_thumbnail_raise(struct window_thumbnail *thumbnail) {
    if (thumbnail && thumbnail->tree) wlr_scene_node_raise_to_top(&thumbnail->tree->node);
}

bool window_thumbnail_live(const struct window_thumbnail *thumbnail) {
    return thumbnail && thumbnail->live;
}

void window_thumbnail_destroy(struct window_thumbnail *thumbnail) {
    if (!thumbnail) return;
    thumbnail->source.gone = NULL;
    lose_surface(thumbnail);
    if (thumbnail->tree) {
        wl_list_remove(&thumbnail->tree_destroy.link);
        wlr_scene_node_destroy(&thumbnail->tree->node);
    }
    free(thumbnail);
}
