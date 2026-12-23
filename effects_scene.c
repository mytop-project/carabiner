// SPDX-License-Identifier: GPL-3.0-only
#include "effects_scene.h"

#include <drm_fourcc.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/render/pass.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>

// About 120 updates a second while something animates; nothing runs otherwise.
#define TICK_MS 8
// A maximise/tile morph waits this long for the client's new size before it gives up.
#define GEOMETRY_WAIT_MS 300
// KWin's maximize and squash durations, before the speed factor.
#define MAXIMIZE_MS 250
#define SQUASH_MS 250
#define DIM_MS 250
// KWin fadingpopups: in over animationTime(150), out over four times that.
#define POPUP_IN_MS 150
#define POPUP_OUT_MS 600

struct snapshot_item {
    struct wlr_scene_node *node;
    bool rect;
    double x, y, width, height;   // relative to the window's origin
    float opacity;
    float color[4];
};

struct snapshot {
    struct wlr_scene_tree *tree;
    struct wl_listener tree_destroy;   // the parent can go first (a popup's window closing)
    bool listening;
    struct effects_box base;      // the window box the items were taken at
    struct snapshot_item *items;
    size_t count, capacity;
};

enum anim_kind { ANIM_OPEN, ANIM_CLOSE, ANIM_MINIMIZE, ANIM_RESTORE, ANIM_MORPH, ANIM_POPUP_IN, ANIM_POPUP_OUT };

struct popup_watch {
    struct wl_list link;
    struct effects_scene *fx;
    struct wlr_xdg_popup *popup;
    struct wlr_scene_tree *tree;
    struct wl_listener map, unmap, destroy;
};

struct window_anim {
    struct wl_list link;
    struct effects_scene *fx;
    struct wlr_scene_tree *live;          // NULL once the window's tree is gone
    struct wl_listener live_destroy;
    struct snapshot snapshot;
    enum anim_kind kind;
    struct effects_timeline timeline;
    struct effects_box from, to;
    double opacity_from, opacity_to;
    bool live_hidden;                      // live buffers at opacity 0 until the end
    bool live_crossfade;                   // live buffers fade in 0 -> 1 (maximize)
    bool waiting;                          // morph waiting for the new size
    int64_t waiting_since;
};

struct dim {
    struct wl_list link;
    struct effects_scene *fx;
    struct wlr_scene_tree *live;
    struct wl_listener live_destroy;
    struct wlr_scene_buffer *node;
    double from, to, value;
    int64_t start_ms;
    uint32_t duration_ms;
};

struct slide {
    bool active;
    struct wlr_scene_tree *layers[4];
    struct snapshot outgoing[4][64];
    size_t outgoing_count[4];
    struct wlr_scene_tree *outgoing_root[4];
    size_t layer_count;
    struct effects_spring spring;
    int direction;
    double distance;
    int64_t last_ms;
};

struct effects_scene {
    struct wl_event_loop *loop;
    struct effects_scene_host host;
    struct effects_config config;
    bool override_set[EFFECT_COUNT], override_value[EFFECT_COUNT];
    void (*changed)(void *data, enum effect_id id);
    void *changed_data;
    struct wl_event_source *tick;
    struct wl_list anims;   // window_anim.link
    struct wl_list dims;    // dim.link
    struct wl_list popups;  // popup_watch.link
    struct slide slide;
    struct wlr_buffer *black;
};

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* A one-pixel black buffer for the dim overlay. */
struct pixel_buffer {
    struct wlr_buffer base;
    uint32_t pixel;
};

static void pixel_destroy(struct wlr_buffer *buffer) {
    struct pixel_buffer *pixel = wl_container_of(buffer, pixel, base);
    free(pixel);
}

static bool pixel_access(struct wlr_buffer *buffer, uint32_t flags, void **data, uint32_t *format, size_t *stride) {
    struct pixel_buffer *pixel = wl_container_of(buffer, pixel, base);
    if (flags & WLR_BUFFER_DATA_PTR_ACCESS_WRITE) return false;
    *data = &pixel->pixel;
    *format = DRM_FORMAT_ARGB8888;
    *stride = 4;
    return true;
}

static void pixel_end(struct wlr_buffer *buffer) {
    (void)buffer;
}

static const struct wlr_buffer_impl pixel_impl = {
    .destroy = pixel_destroy,
    .begin_data_ptr_access = pixel_access,
    .end_data_ptr_access = pixel_end,
};

static struct wlr_buffer *black_pixel(void) {
    struct pixel_buffer *pixel = calloc(1, sizeof(*pixel));
    if (!pixel) return NULL;
    pixel->pixel = 0xff000000u;
    wlr_buffer_init(&pixel->base, &pixel_impl, 1, 1);
    return &pixel->base;
}

static bool reject_input(struct wlr_scene_buffer *buffer, double *x, double *y) {
    (void)buffer;
    (void)x;
    (void)y;
    return false;
}

/* --- Snapshots ---------------------------------------------------------- */

static bool snapshot_push(struct snapshot *snapshot, struct snapshot_item item) {
    if (snapshot->count == snapshot->capacity) {
        const size_t capacity = snapshot->capacity ? snapshot->capacity * 2 : 8;
        if (capacity > 4096) return false;
        struct snapshot_item *items = realloc(snapshot->items, capacity * sizeof(*items));
        if (!items) return false;
        snapshot->items = items;
        snapshot->capacity = capacity;
    }
    snapshot->items[snapshot->count++] = item;
    return true;
}

// Copies the buffers and rectangles under `node`. The window's own tree and its first two
// levels (the xdg surface tree and the root surface) are taken even when the toolkit has
// just hidden them for the unmap; deeper nodes only when visible, so hidden popups and
// subsurfaces don't come back as ghosts.
static void snapshot_node(struct snapshot *snapshot, struct wlr_scene_node *node, int depth, int origin_x,
        int origin_y) {
    if (!node->enabled && depth > 2) return;
    int lx = 0, ly = 0;
    wlr_scene_node_coords(node, &lx, &ly);
    switch (node->type) {
    case WLR_SCENE_NODE_TREE: {
        struct wlr_scene_tree *tree = wl_container_of(node, tree, node);
        struct wlr_scene_node *child;
        wl_list_for_each(child, &tree->children, link) {
            snapshot_node(snapshot, child, depth + 1, origin_x, origin_y);
        }
        break;
    }
    case WLR_SCENE_NODE_BUFFER: {
        struct wlr_scene_buffer *source = wlr_scene_buffer_from_node(node);
        if (!source->buffer) break;
        int width = source->dst_width, height = source->dst_height;
        if (width <= 0 || height <= 0) {
            width = source->buffer->width;
            height = source->buffer->height;
            if (source->transform & WL_OUTPUT_TRANSFORM_90) {
                const int swap = width;
                width = height;
                height = swap;
            }
        }
        if (width <= 0 || height <= 0) break;
        struct wlr_scene_buffer *copy = wlr_scene_buffer_create(snapshot->tree, source->buffer);
        if (!copy) break;
        if (!wlr_fbox_empty(&source->src_box)) {
            wlr_scene_buffer_set_source_box(copy, &source->src_box);
        }
        wlr_scene_buffer_set_transform(copy, source->transform);
        wlr_scene_buffer_set_filter_mode(copy, WLR_SCALE_FILTER_BILINEAR);
        copy->point_accepts_input = reject_input;
        const struct snapshot_item item = {
            .node = &copy->node,
            .x = lx - origin_x, .y = ly - origin_y,
            .width = width, .height = height,
            .opacity = source->opacity,
        };
        if (!snapshot_push(snapshot, item)) wlr_scene_node_destroy(&copy->node);
        break;
    }
    case WLR_SCENE_NODE_RECT: {
        struct wlr_scene_rect *source = wlr_scene_rect_from_node(node);
        if (source->width <= 0 || source->height <= 0) break;
        struct wlr_scene_rect *copy = wlr_scene_rect_create(snapshot->tree, source->width, source->height,
            source->color);
        if (!copy) break;
        struct snapshot_item item = {
            .node = &copy->node, .rect = true,
            .x = lx - origin_x, .y = ly - origin_y,
            .width = source->width, .height = source->height,
            .opacity = 1.0f,
        };
        memcpy(item.color, source->color, sizeof(item.color));
        if (!snapshot_push(snapshot, item)) wlr_scene_node_destroy(&copy->node);
        break;
    }
    default:
        break;
    }
}

static void snapshot_tree_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct snapshot *snapshot = wl_container_of(listener, snapshot, tree_destroy);
    wl_list_remove(&snapshot->tree_destroy.link);
    snapshot->listening = false;
    snapshot->tree = NULL;   // its nodes went with it
    snapshot->count = 0;
}

static void snapshot_free(struct snapshot *snapshot) {
    if (snapshot->listening) wl_list_remove(&snapshot->tree_destroy.link);
    if (snapshot->tree) wlr_scene_node_destroy(&snapshot->tree->node);
    free(snapshot->items);
    memset(snapshot, 0, sizeof(*snapshot));
}

static struct effects_box box_of(struct wlr_box box) {
    return (struct effects_box){box.x, box.y, box.width, box.height};
}

// Takes a snapshot of `live` into a new tree placed just above it in the same parent.
static bool snapshot_take(struct snapshot *snapshot, struct wlr_scene_tree *live, struct wlr_box box,
        struct wlr_scene_tree *parent) {
    memset(snapshot, 0, sizeof(*snapshot));
    if (!parent) parent = live->node.parent;
    if (!parent) return false;
    snapshot->tree = wlr_scene_tree_create(parent);
    if (!snapshot->tree) return false;
    snapshot->tree_destroy.notify = snapshot_tree_destroyed;
    wl_signal_add(&snapshot->tree->node.events.destroy, &snapshot->tree_destroy);
    snapshot->listening = true;
    if (parent == live->node.parent) wlr_scene_node_place_above(&snapshot->tree->node, &live->node);
    int origin_x = 0, origin_y = 0;
    wlr_scene_node_coords(&live->node, &origin_x, &origin_y);
    snapshot_node(snapshot, &live->node, 0, origin_x, origin_y);
    snapshot->base = box_of(box);
    if (snapshot->count == 0) {
        snapshot_free(snapshot);
        return false;
    }
    return true;
}

// Draws the snapshot at `box` (layout coordinates of its parent) with `opacity`.
static void snapshot_place(struct snapshot *snapshot, struct effects_box box, double opacity) {
    if (!snapshot->tree) return;
    const double sx = snapshot->base.width > 0 ? box.width / snapshot->base.width : 1.0;
    const double sy = snapshot->base.height > 0 ? box.height / snapshot->base.height : 1.0;
    if (opacity < 0) opacity = 0;
    if (opacity > 1) opacity = 1;
    wlr_scene_node_set_position(&snapshot->tree->node, (int)lround(box.x), (int)lround(box.y));
    for (size_t i = 0; i < snapshot->count; i++) {
        struct snapshot_item *item = &snapshot->items[i];
        const int x = (int)lround(item->x * sx), y = (int)lround(item->y * sy);
        const int width = (int)lround(item->width * sx), height = (int)lround(item->height * sy);
        const bool show = width > 0 && height > 0 && opacity > 0.0;
        wlr_scene_node_set_enabled(item->node, show);
        if (!show) continue;
        wlr_scene_node_set_position(item->node, x, y);
        if (item->rect) {
            struct wlr_scene_rect *rect = wlr_scene_rect_from_node(item->node);
            wlr_scene_rect_set_size(rect, width, height);
            const float color[4] = {
                item->color[0] * (float)opacity, item->color[1] * (float)opacity,
                item->color[2] * (float)opacity, item->color[3] * (float)opacity,
            };
            wlr_scene_rect_set_color(rect, color);
        } else {
            struct wlr_scene_buffer *buffer = wlr_scene_buffer_from_node(item->node);
            wlr_scene_buffer_set_dest_size(buffer, width, height);
            wlr_scene_buffer_set_opacity(buffer, item->opacity * (float)opacity);
        }
    }
}

static void set_live_opacity(struct wlr_scene_node *node, float opacity) {
    if (node->type == WLR_SCENE_NODE_TREE) {
        struct wlr_scene_tree *tree = wl_container_of(node, tree, node);
        struct wlr_scene_node *child;
        wl_list_for_each(child, &tree->children, link) {
            set_live_opacity(child, opacity);
        }
    } else if (node->type == WLR_SCENE_NODE_BUFFER) {
        struct wlr_scene_buffer *buffer = wlr_scene_buffer_from_node(node);
        // The dim overlay keeps its own opacity.
        if (buffer->point_accepts_input != reject_input) wlr_scene_buffer_set_opacity(buffer, opacity);
    }
}

/* --- Ticking ------------------------------------------------------------ */

static bool any_active(const struct effects_scene *fx) {
    return !wl_list_empty(&fx->anims) || fx->slide.active || !wl_list_empty(&fx->dims);
}

static int tick(void *data);

static void schedule(struct effects_scene *fx) {
    if (!fx->tick) {
        fx->tick = wl_event_loop_add_timer(fx->loop, tick, fx);
        if (!fx->tick) return;
    }
    wl_event_source_timer_update(fx->tick, TICK_MS);
}

static void anim_free(struct window_anim *anim) {
    if (anim->live) {
        set_live_opacity(&anim->live->node, 1.0f);
        wl_list_remove(&anim->live_destroy.link);
    }
    snapshot_free(&anim->snapshot);
    wl_list_remove(&anim->link);
    free(anim);
}

static void anim_live_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct window_anim *anim = wl_container_of(listener, anim, live_destroy);
    wl_list_remove(&anim->live_destroy.link);
    wl_list_init(&anim->live_destroy.link);
    anim->live = NULL;
    // A window destroyed while its morph waits has nothing left to morph into.
    if (anim->waiting || anim->kind == ANIM_OPEN || anim->kind == ANIM_RESTORE || anim->kind == ANIM_MORPH
            || anim->kind == ANIM_POPUP_IN) {
        anim_free(anim);
    }
}

static struct window_anim *find_anim(struct effects_scene *fx, struct wlr_scene_tree *live) {
    struct window_anim *anim;
    wl_list_for_each(anim, &fx->anims, link) {
        if (anim->live == live) return anim;
    }
    return NULL;
}

static void anim_apply(struct window_anim *anim, int64_t now) {
    const double t = effects_timeline_value(&anim->timeline, now);
    snapshot_place(&anim->snapshot, effects_box_lerp(anim->from, anim->to, t),
        effects_lerp(anim->opacity_from, anim->opacity_to, t));
    if (anim->live && anim->live_crossfade) {
        set_live_opacity(&anim->live->node, (float)t);
    }
}

static void dim_free(struct dim *dim) {
    if (dim->node) wlr_scene_node_destroy(&dim->node->node);
    if (dim->live) wl_list_remove(&dim->live_destroy.link);
    wl_list_remove(&dim->link);
    free(dim);
}

static void slide_finish(struct effects_scene *fx) {
    struct slide *slide = &fx->slide;
    if (!slide->active) return;
    for (size_t i = 0; i < slide->layer_count; i++) {
        for (size_t j = 0; j < slide->outgoing_count[i]; j++) {
            snapshot_free(&slide->outgoing[i][j]);
        }
        slide->outgoing_count[i] = 0;
        if (slide->outgoing_root[i]) wlr_scene_node_destroy(&slide->outgoing_root[i]->node);
        slide->outgoing_root[i] = NULL;
        if (slide->layers[i]) wlr_scene_node_set_position(&slide->layers[i]->node, 0, 0);
        slide->layers[i] = NULL;
    }
    slide->layer_count = 0;
    slide->active = false;
}

static void dims_settle(struct effects_scene *fx, bool finish) {
    const int64_t now = now_ms();
    struct dim *dim, *next;
    wl_list_for_each_safe(dim, next, &fx->dims, link) {
        double t = 1.0;
        if (!finish && dim->duration_ms) {
            t = (double)(now - dim->start_ms) / (double)dim->duration_ms;
            if (t > 1.0) t = 1.0;
            if (t < 0.0) t = 0.0;
        }
        dim->value = effects_lerp(dim->from, dim->to, effects_ease(EFFECTS_CURVE_LINEAR, t));
        if (dim->node) wlr_scene_buffer_set_opacity(dim->node, (float)dim->value);
        if (t >= 1.0 && dim->to <= 0.0) dim_free(dim);
    }
}

void effects_scene_finish_all(struct effects_scene *fx) {
    struct window_anim *anim, *next;
    wl_list_for_each_safe(anim, next, &fx->anims, link) {
        anim_free(anim);
    }
    slide_finish(fx);
}

static int tick(void *data) {
    struct effects_scene *fx = data;
    if (fx->host.locked && fx->host.locked(fx->host.data)) {
        effects_scene_finish_all(fx);
        dims_settle(fx, true);
        return 0;
    }
    const int64_t now = now_ms();
    struct window_anim *anim, *next;
    wl_list_for_each_safe(anim, next, &fx->anims, link) {
        if (anim->waiting) {
            if (now - anim->waiting_since > GEOMETRY_WAIT_MS) anim_free(anim);
            continue;
        }
        const bool copy_gone = !anim->snapshot.tree && (anim->kind == ANIM_CLOSE || anim->kind == ANIM_MINIMIZE
            || anim->kind == ANIM_POPUP_OUT);
        if (copy_gone || effects_timeline_done(&anim->timeline, now)) {
            anim_free(anim);
            continue;
        }
        anim_apply(anim, now);
    }
    struct slide *slide = &fx->slide;
    if (slide->active) {
        effects_spring_advance(&slide->spring, (double)(now - slide->last_ms));
        slide->last_ms = now;
        if (!effects_spring_moving(&slide->spring)) {
            slide_finish(fx);
        } else {
            const int offset = (int)lround(slide->spring.position);
            for (size_t i = 0; i < slide->layer_count; i++) {
                wlr_scene_node_set_position(&slide->layers[i]->node, offset, 0);
            }
        }
    }
    dims_settle(fx, false);
    // A dim that reached its value has nothing left to animate but stays.
    bool dims_moving = false;
    struct dim *dim;
    wl_list_for_each(dim, &fx->dims, link) {
        if (now - dim->start_ms < (int64_t)dim->duration_ms) dims_moving = true;
    }
    if (!wl_list_empty(&fx->anims) || slide->active || dims_moving) schedule(fx);
    return 0;
}

/* --- Public ------------------------------------------------------------- */

struct effects_scene *effects_scene_create(struct wl_event_loop *loop, const struct effects_scene_host *host) {
    struct effects_scene *fx = calloc(1, sizeof(*fx));
    if (!fx) return NULL;
    fx->loop = loop;
    if (host) fx->host = *host;
    wl_list_init(&fx->anims);
    wl_list_init(&fx->dims);
    wl_list_init(&fx->popups);
    fx->black = black_pixel();
    effects_config_load(&fx->config);
    return fx;
}

void effects_scene_destroy(struct effects_scene *fx) {
    if (!fx) return;
    effects_scene_finish_all(fx);
    struct dim *dim, *next;
    wl_list_for_each_safe(dim, next, &fx->dims, link) {
        dim_free(dim);
    }
    struct popup_watch *watch, *next_watch;
    wl_list_for_each_safe(watch, next_watch, &fx->popups, link) {
        wl_list_remove(&watch->map.link);
        wl_list_remove(&watch->unmap.link);
        wl_list_remove(&watch->destroy.link);
        wl_list_remove(&watch->link);
        free(watch);
    }
    if (fx->tick) wl_event_source_remove(fx->tick);
    if (fx->black) wlr_buffer_drop(fx->black);
    free(fx);
}

static bool loaded(const struct effects_scene *fx, enum effect_id id) {
    if (id >= EFFECT_COUNT) return false;
    return fx->override_set[id] ? fx->override_value[id] : fx->config.enabled[id];
}

static bool animates(const struct effects_scene *fx, enum effect_id id) {
    if (fx->host.locked && fx->host.locked(fx->host.data)) return false;
    return loaded(fx, id) && fx->config.duration_factor > 0.0;
}

void effects_scene_reload(struct effects_scene *fx) {
    if (!fx) return;
    effects_config_load(&fx->config);
    memset(fx->override_set, 0, sizeof(fx->override_set));
    if (!loaded(fx, EFFECT_DIMINACTIVE)) {
        struct dim *dim, *next;
        wl_list_for_each_safe(dim, next, &fx->dims, link) {
            dim_free(dim);
        }
    }
    if (fx->changed) fx->changed(fx->changed_data, EFFECT_COUNT);
}

const struct effects_config *effects_scene_config(const struct effects_scene *fx) {
    return &fx->config;
}

bool effects_scene_is_loaded(const struct effects_scene *fx, enum effect_id id) {
    return loaded(fx, id);
}

void effects_scene_set_loaded(struct effects_scene *fx, enum effect_id id, bool value) {
    if (id >= EFFECT_COUNT) return;
    fx->override_set[id] = true;
    fx->override_value[id] = value;
    if (id == EFFECT_ZOOM && value) {
        fx->override_set[EFFECT_MAGNIFIER] = true;
        fx->override_value[EFFECT_MAGNIFIER] = false;
    } else if (id == EFFECT_MAGNIFIER && value) {
        fx->override_set[EFFECT_ZOOM] = true;
        fx->override_value[EFFECT_ZOOM] = false;
    }
    if (id == EFFECT_DIMINACTIVE && !value) {
        struct dim *dim, *next;
        wl_list_for_each_safe(dim, next, &fx->dims, link) {
            dim_free(dim);
        }
    }
    if (fx->changed) fx->changed(fx->changed_data, id);
}

void effects_scene_set_changed_handler(struct effects_scene *fx, void (*changed)(void *data, enum effect_id id),
        void *data) {
    fx->changed = changed;
    fx->changed_data = data;
}

bool effects_scene_animating(const struct effects_scene *fx) {
    return any_active(fx);
}

static struct window_anim *anim_start(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box,
        enum anim_kind kind) {
    struct window_anim *old = find_anim(fx, tree);
    if (old) anim_free(old);
    struct window_anim *anim = calloc(1, sizeof(*anim));
    if (!anim) return NULL;
    anim->fx = fx;
    anim->kind = kind;
    if (!snapshot_take(&anim->snapshot, tree, box, NULL)) {
        free(anim);
        return NULL;
    }
    anim->live = tree;
    anim->live_destroy.notify = anim_live_destroyed;
    wl_signal_add(&tree->node.events.destroy, &anim->live_destroy);
    wl_list_insert(&fx->anims, &anim->link);
    anim->timeline.start_ms = now_ms();
    return anim;
}

static bool tree_visible(struct wlr_scene_tree *tree) {
    int x, y;
    return tree && wlr_scene_node_coords(&tree->node, &x, &y);
}

void effects_scene_window_opened(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box) {
    if (!fx || !animates(fx, EFFECT_SCALE) || fx->slide.active || !tree_visible(tree)) return;
    struct window_anim *anim = anim_start(fx, tree, box, ANIM_OPEN);
    if (!anim) return;
    const struct effects_box target = box_of(box);
    anim->from = effects_box_scaled(target, fx->config.scale_in);
    anim->to = target;
    anim->opacity_from = 0.0;
    anim->opacity_to = 1.0;
    anim->timeline.duration_ms = effects_duration_ms(&fx->config, fx->config.scale_duration_ms);
    anim->timeline.curve = EFFECTS_CURVE_OUT_CUBIC;
    anim->live_hidden = true;
    set_live_opacity(&tree->node, 0.0f);
    anim_apply(anim, anim->timeline.start_ms);
    schedule(fx);
}

void effects_scene_window_closing(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box) {
    if (!fx || !animates(fx, EFFECT_SCALE) || fx->slide.active || !tree || !tree->node.parent) return;
    struct window_anim *previous = find_anim(fx, tree);
    // A window closing while it opens leaves from where the opening got to (KWin cancels the
    // scale-in and starts the scale-out from the current frame).
    if (previous) anim_free(previous);
    struct window_anim *anim = anim_start(fx, tree, box, ANIM_CLOSE);
    if (!anim) return;
    // The closing copy no longer follows the window.
    wl_list_remove(&anim->live_destroy.link);
    wl_list_init(&anim->live_destroy.link);
    anim->live = NULL;
    const struct effects_box origin = box_of(box);
    anim->from = origin;
    anim->to = effects_box_scaled(origin, fx->config.scale_out);
    anim->opacity_from = 1.0;
    anim->opacity_to = 0.0;
    anim->timeline.duration_ms = effects_duration_ms(&fx->config, fx->config.scale_duration_ms);
    anim->timeline.curve = EFFECTS_CURVE_IN_CUBIC;
    anim_apply(anim, anim->timeline.start_ms);
    schedule(fx);
}

static struct effects_box icon_box(const struct wlr_box *icon, struct effects_box *storage) {
    (void)storage;
    return icon ? box_of(*icon) : (struct effects_box){0};
}

void effects_scene_window_minimizing(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box,
        const struct wlr_box *icon) {
    if (!fx || !animates(fx, EFFECT_SQUASH) || fx->slide.active || !tree_visible(tree)) return;
    struct window_anim *anim = anim_start(fx, tree, box, ANIM_MINIMIZE);
    if (!anim) return;
    wl_list_remove(&anim->live_destroy.link);
    wl_list_init(&anim->live_destroy.link);
    anim->live = NULL;
    struct effects_box storage;
    const struct effects_box ib = icon_box(icon, &storage);
    anim->from = box_of(box);
    anim->to = effects_squash_target(anim->from, icon ? &ib : NULL);
    anim->opacity_from = 1.0;
    anim->opacity_to = 0.0;
    anim->timeline.duration_ms = effects_duration_ms(&fx->config, SQUASH_MS);
    anim->timeline.curve = EFFECTS_CURVE_IN_CUBIC;
    anim_apply(anim, anim->timeline.start_ms);
    schedule(fx);
}

void effects_scene_window_restored(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box,
        const struct wlr_box *icon) {
    if (!fx || !animates(fx, EFFECT_SQUASH) || fx->slide.active || !tree_visible(tree)) return;
    struct window_anim *anim = anim_start(fx, tree, box, ANIM_RESTORE);
    if (!anim) return;
    struct effects_box storage;
    const struct effects_box ib = icon_box(icon, &storage);
    anim->to = box_of(box);
    anim->from = effects_squash_target(anim->to, icon ? &ib : NULL);
    anim->opacity_from = 0.0;
    anim->opacity_to = 1.0;
    anim->timeline.duration_ms = effects_duration_ms(&fx->config, SQUASH_MS);
    anim->timeline.curve = EFFECTS_CURVE_OUT_CUBIC;
    anim->live_hidden = true;
    set_live_opacity(&tree->node, 0.0f);
    anim_apply(anim, anim->timeline.start_ms);
    schedule(fx);
}

void effects_scene_window_geometry_changing(struct effects_scene *fx, struct wlr_scene_tree *tree,
        struct wlr_box box) {
    if (!fx || !animates(fx, EFFECT_MAXIMIZE) || fx->slide.active || !tree_visible(tree)) return;
    struct window_anim *current = find_anim(fx, tree);
    // An opening or restoring window finishes that first; a morph already waiting keeps its old frame.
    if (current && (current->kind != ANIM_MORPH || current->waiting)) return;
    struct window_anim *anim = anim_start(fx, tree, box, ANIM_MORPH);
    if (!anim) return;
    anim->waiting = true;
    anim->waiting_since = now_ms();
    anim->from = box_of(box);
    wlr_scene_node_set_enabled(&anim->snapshot.tree->node, false);
    schedule(fx);
}

void effects_scene_window_committed(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box) {
    if (!fx) return;
    struct dim *dim;
    wl_list_for_each(dim, &fx->dims, link) {
        if (dim->live == tree && dim->node) {
            wlr_scene_buffer_set_dest_size(dim->node, box.width > 0 ? box.width : 1, box.height > 0 ? box.height : 1);
        }
    }
    struct window_anim *anim = find_anim(fx, tree);
    if (!anim || !anim->waiting) return;
    const struct effects_box now = box_of(box);
    if (fabs(now.x - anim->from.x) < 1 && fabs(now.y - anim->from.y) < 1
            && fabs(now.width - anim->from.width) < 1 && fabs(now.height - anim->from.height) < 1) {
        return;
    }
    anim->waiting = false;
    anim->to = now;
    anim->opacity_from = 1.0;
    anim->opacity_to = 0.0;
    anim->live_crossfade = true;
    anim->timeline.start_ms = now_ms();
    anim->timeline.duration_ms = effects_duration_ms(&fx->config, MAXIMIZE_MS);
    anim->timeline.curve = EFFECTS_CURVE_OUT_CUBIC;
    wlr_scene_node_set_enabled(&anim->snapshot.tree->node, true);
    anim_apply(anim, anim->timeline.start_ms);
    schedule(fx);
}

static void dim_live_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct dim *dim = wl_container_of(listener, dim, live_destroy);
    wl_list_remove(&dim->live_destroy.link);
    dim->live = NULL;
    dim->node = NULL;   // destroyed with the window's tree
    wl_list_remove(&dim->link);
    free(dim);
}

void effects_scene_window_activated(struct effects_scene *fx, struct wlr_scene_tree *tree, struct wlr_box box,
        bool active, bool dimmable) {
    if (!fx || !tree) return;
    struct dim *dim = NULL, *each;
    wl_list_for_each(each, &fx->dims, link) {
        if (each->live == tree) {
            dim = each;
            break;
        }
    }
    const bool want = loaded(fx, EFFECT_DIMINACTIVE) && dimmable && !active;
    const double strength = fx->config.dim_strength / 100.0;
    // KWin clamps the strength to 0.1 .. 0.9.
    const double target = want ? (strength < 0.1 ? 0.1 : strength > 0.9 ? 0.9 : strength) : 0.0;
    if (!dim) {
        if (!want || !fx->black) return;
        dim = calloc(1, sizeof(*dim));
        if (!dim) return;
        dim->fx = fx;
        dim->live = tree;
        dim->node = wlr_scene_buffer_create(tree, fx->black);
        if (!dim->node) {
            free(dim);
            return;
        }
        dim->node->point_accepts_input = reject_input;
        wlr_scene_node_raise_to_top(&dim->node->node);
        wlr_scene_node_set_position(&dim->node->node, 0, 0);
        wlr_scene_buffer_set_dest_size(dim->node, box.width > 0 ? box.width : 1, box.height > 0 ? box.height : 1);
        wlr_scene_buffer_set_opacity(dim->node, 0.0f);
        dim->live_destroy.notify = dim_live_destroyed;
        wl_signal_add(&tree->node.events.destroy, &dim->live_destroy);
        wl_list_insert(&fx->dims, &dim->link);
    } else if (dim->node) {
        wlr_scene_node_raise_to_top(&dim->node->node);
    }
    dim->from = dim->value;
    dim->to = target;
    dim->start_ms = now_ms();
    dim->duration_ms = fx->config.duration_factor > 0.0 ? effects_duration_ms(&fx->config, DIM_MS) : 0;
    schedule(fx);
}

void effects_scene_desktop_switching(struct effects_scene *fx, struct wlr_scene_tree *const *layers,
        size_t layer_count, int direction, struct wlr_box layout) {
    if (!fx) return;
    // Window animations end first so the slide copies settled frames.
    struct window_anim *anim, *next;
    wl_list_for_each_safe(anim, next, &fx->anims, link) {
        anim_free(anim);
    }
    slide_finish(fx);
    if (!animates(fx, EFFECT_SLIDE) || direction == 0 || layout.width <= 0) return;
    struct slide *slide = &fx->slide;
    if (layer_count > 4) layer_count = 4;
    slide->distance = (double)layout.width + fx->config.slide_hgap;
    slide->direction = direction > 0 ? 1 : -1;
    for (size_t i = 0; i < layer_count; i++) {
        struct wlr_scene_tree *layer = layers[i];
        slide->layers[i] = layer;
        slide->outgoing_count[i] = 0;
        slide->outgoing_root[i] = layer ? wlr_scene_tree_create(layer) : NULL;
        if (!slide->outgoing_root[i]) continue;
        wlr_scene_node_lower_to_bottom(&slide->outgoing_root[i]->node);
        // The outgoing desktop sits one desktop away inside the moving layer, so it slides out
        // as the layer slides the new desktop in.
        wlr_scene_node_set_position(&slide->outgoing_root[i]->node, (int)lround(-slide->direction * slide->distance), 0);
        struct wlr_scene_node *child;
        wl_list_for_each(child, &layer->children, link) {
            if (child == &slide->outgoing_root[i]->node || !child->enabled || child->type != WLR_SCENE_NODE_TREE) {
                continue;
            }
            if (slide->outgoing_count[i] >= 64) break;
            struct wlr_scene_tree *tree = wl_container_of(child, tree, node);
            struct snapshot *snapshot = &slide->outgoing[i][slide->outgoing_count[i]];
            const struct wlr_box box = {child->x, child->y, 0, 0};
            if (!snapshot_take(snapshot, tree, box, slide->outgoing_root[i])) continue;
            snapshot->base.width = 0;   // copies keep their size
            snapshot_place(snapshot, (struct effects_box){child->x, child->y, 0, 0}, 1.0);
            slide->outgoing_count[i]++;
        }
    }
    slide->layer_count = layer_count;
    effects_spring_init(&slide->spring, 300.0 / fx->config.duration_factor, 1.1);
    slide->spring.position = slide->direction * slide->distance;
    slide->spring.anchor = 0.0;
    slide->last_ms = now_ms();
    slide->active = true;
    for (size_t i = 0; i < layer_count; i++) {
        if (slide->layers[i]) {
            wlr_scene_node_set_position(&slide->layers[i]->node, (int)lround(slide->spring.position), 0);
        }
    }
    schedule(fx);
}

/* --- Popups (KWin fadingpopups) ----------------------------------------- */

static void popup_mapped(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup_watch *watch = wl_container_of(listener, watch, map);
    struct effects_scene *fx = watch->fx;
    if (!animates(fx, EFFECT_FADINGPOPUPS) || fx->slide.active || !tree_visible(watch->tree)) return;
    struct window_anim *old = find_anim(fx, watch->tree);
    if (old) anim_free(old);
    struct window_anim *anim = calloc(1, sizeof(*anim));
    if (!anim) return;
    anim->fx = fx;
    anim->kind = ANIM_POPUP_IN;
    anim->live = watch->tree;
    anim->live_destroy.notify = anim_live_destroyed;
    wl_signal_add(&watch->tree->node.events.destroy, &anim->live_destroy);
    anim->live_crossfade = true;   // the popup itself fades in; nothing is copied
    anim->timeline.start_ms = now_ms();
    anim->timeline.duration_ms = effects_duration_ms(&fx->config, POPUP_IN_MS);
    anim->timeline.curve = EFFECTS_CURVE_LINEAR;
    wl_list_insert(&fx->anims, &anim->link);
    set_live_opacity(&watch->tree->node, 0.0f);
    schedule(fx);
}

static void popup_unmapped(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup_watch *watch = wl_container_of(listener, watch, unmap);
    struct effects_scene *fx = watch->fx;
    struct window_anim *old = find_anim(fx, watch->tree);
    if (old) anim_free(old);
    if (!animates(fx, EFFECT_FADINGPOPUPS) || fx->slide.active || !watch->tree->node.parent) return;
    // A popup whose window is hidden or gone has nothing on screen to fade.
    int x, y;
    if (!wlr_scene_node_coords(&watch->tree->node.parent->node, &x, &y)) return;
    const struct wlr_box box = {watch->tree->node.x, watch->tree->node.y, 0, 0};
    struct window_anim *anim = calloc(1, sizeof(*anim));
    if (!anim) return;
    anim->fx = fx;
    anim->kind = ANIM_POPUP_OUT;
    if (!snapshot_take(&anim->snapshot, watch->tree, box, NULL)) {
        free(anim);
        return;
    }
    wl_list_init(&anim->live_destroy.link);
    anim->from = anim->to = (struct effects_box){box.x, box.y, 0, 0};
    anim->opacity_from = 1.0;
    anim->opacity_to = 0.0;
    anim->timeline.start_ms = now_ms();
    anim->timeline.duration_ms = effects_duration_ms(&fx->config, POPUP_OUT_MS);
    anim->timeline.curve = EFFECTS_CURVE_OUT_QUART;
    wl_list_insert(&fx->anims, &anim->link);
    anim_apply(anim, anim->timeline.start_ms);
    schedule(fx);
}

static void popup_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct popup_watch *watch = wl_container_of(listener, watch, destroy);
    wl_list_remove(&watch->map.link);
    wl_list_remove(&watch->unmap.link);
    wl_list_remove(&watch->destroy.link);
    wl_list_remove(&watch->link);
    free(watch);
}

void effects_scene_popup_created(struct effects_scene *fx, struct wlr_xdg_popup *popup, struct wlr_scene_tree *tree) {
    if (!fx || !popup || !tree) return;
    struct popup_watch *watch = calloc(1, sizeof(*watch));
    if (!watch) return;
    watch->fx = fx;
    watch->popup = popup;
    watch->tree = tree;
    watch->map.notify = popup_mapped;
    watch->unmap.notify = popup_unmapped;
    watch->destroy.notify = popup_destroyed;
    wl_signal_add(&popup->base->surface->events.map, &watch->map);
    wl_signal_add(&popup->base->surface->events.unmap, &watch->unmap);
    wl_signal_add(&popup->events.destroy, &watch->destroy);
    wl_list_insert(&fx->popups, &watch->link);
}
