// SPDX-License-Identifier: GPL-3.0-only
#include "blur.h"

#include <math.h>
#include <pixman.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <wlr/render/allocator.h>
#include <wlr/render/pass.h>
#include <wlr/render/swapchain.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/util/box.h>
#include <wlr/util/log.h>

#include "effects_gl.h"
#include "kde-blur-server-protocol.h"
#include "kde-contrast-server-protocol.h"

#ifdef MYTOP_HAVE_GLES
#include <GLES2/gl2.h>
#endif

#define MAX_LEVELS 5
#define BLUR_VERSION 1
#define CONTRAST_VERSION 2

struct blur_params {
    bool requested;              // committed: the client asked for it and hasn't released it
    bool whole;                  // NULL region: the whole surface
    pixman_region32_t region;    // surface-local
};

// The offscreen buffers one blurred picture is drawn with.
struct blur_canvas {
    struct wlr_buffer *target;
    int target_width, target_height;
    struct wlr_buffer *levels[MAX_LEVELS];
    struct wlr_texture *level_textures[MAX_LEVELS];
    int level_width[MAX_LEVELS], level_height[MAX_LEVELS];
};

struct blur_surface {
    struct wl_list link;
    struct blur_manager *manager;
    struct wlr_surface *surface;
    struct wl_listener surface_destroy;
    struct wl_resource *blur_resource, *contrast_resource;
    struct blur_params blur, contrast;
    bool pending_blur_whole, pending_contrast_whole;
    pixman_region32_t pending_blur, pending_contrast;
    float contrast_value, intensity, saturation;
    float pending_contrast_value, pending_intensity, pending_saturation;
    float frost[4], pending_frost[4];
    // Drawing.
    struct wlr_scene_buffer *surface_node;   // the surface's own scene buffer (found by search)
    struct wl_listener surface_node_destroy;
    struct wlr_scene_buffer *node;           // our background, just under the surface
    struct wl_listener node_destroy;
    struct blur_canvas canvas;
    uint64_t hash;
    bool dirty;
};

// A blurred copy of one scene subtree for the compositor's own use (blur_backdrop_create).
struct blur_backdrop {
    struct wl_list link;       // blur_manager.backdrops
    struct blur_manager *manager;   // NULL once the manager is gone
    struct wlr_scene_node *source;
    struct wl_listener source_destroy;
    struct wlr_output *output;
    struct wl_listener output_destroy;
    struct wlr_scene_buffer *node;
    struct wl_listener node_destroy;
    struct wlr_box box;        // layout coordinates
    int strength;              // 0: BlurStrength
    struct blur_canvas canvas;
    uint64_t hash;
    bool dirty;
};

struct gl_programs {
    bool tried;
    bool ok;
    unsigned int down, up, final;
    int down_tex, down_half, down_offset;
    int up_tex, up_half, up_offset;
    int final_tex, final_source, final_matrix, final_offset, final_frost, final_noise;
};

struct blur_manager {
    struct wl_display *display;
    struct wlr_renderer *renderer;
    struct wlr_allocator *allocator;
    struct wlr_scene *scene;
    struct blur_host host;
    struct wl_global *blur_global, *contrast_global;
    struct wl_list surfaces;   // blur_surface.link
    struct wl_list backdrops;  // blur_backdrop.link
    struct gl_programs gl;     // 2D textures only; others skip blur
};

/* --- Surfaces ----------------------------------------------------------- */

static void drop_canvas(struct blur_canvas *canvas) {
    for (int i = 0; i < MAX_LEVELS; i++) {
        if (canvas->level_textures[i]) wlr_texture_destroy(canvas->level_textures[i]);
        if (canvas->levels[i]) wlr_buffer_drop(canvas->levels[i]);
        canvas->level_textures[i] = NULL;
        canvas->levels[i] = NULL;
        canvas->level_width[i] = canvas->level_height[i] = 0;
    }
    if (canvas->target) wlr_buffer_drop(canvas->target);
    canvas->target = NULL;
    canvas->target_width = canvas->target_height = 0;
}

static void hide_background(struct blur_surface *entry) {
    if (entry->node) {
        wlr_scene_node_set_enabled(&entry->node->node, false);
    }
    entry->hash = 0;
}

static void destroy_background(struct blur_surface *entry) {
    if (entry->node) {
        wl_list_remove(&entry->node_destroy.link);
        wlr_scene_node_destroy(&entry->node->node);
        entry->node = NULL;
    }
    drop_canvas(&entry->canvas);
    entry->hash = 0;
}

static void forget_surface_node(struct blur_surface *entry) {
    if (entry->surface_node) {
        wl_list_remove(&entry->surface_node_destroy.link);
        entry->surface_node = NULL;
    }
}

static void entry_free(struct blur_surface *entry) {
    destroy_background(entry);
    forget_surface_node(entry);
    if (entry->blur_resource) wl_resource_set_user_data(entry->blur_resource, NULL);
    if (entry->contrast_resource) wl_resource_set_user_data(entry->contrast_resource, NULL);
    pixman_region32_fini(&entry->blur.region);
    pixman_region32_fini(&entry->contrast.region);
    pixman_region32_fini(&entry->pending_blur);
    pixman_region32_fini(&entry->pending_contrast);
    wl_list_remove(&entry->surface_destroy.link);
    wl_list_remove(&entry->link);
    free(entry);
}

static void maybe_free(struct blur_surface *entry) {
    if (!entry->blur_resource && !entry->contrast_resource && !entry->blur.requested && !entry->contrast.requested) {
        entry_free(entry);
    }
}

static void surface_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct blur_surface *entry = wl_container_of(listener, entry, surface_destroy);
    entry_free(entry);
}

static void node_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct blur_surface *entry = wl_container_of(listener, entry, node_destroy);
    wl_list_remove(&entry->node_destroy.link);
    entry->node = NULL;
    entry->hash = 0;
}

static void surface_node_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct blur_surface *entry = wl_container_of(listener, entry, surface_node_destroy);
    wl_list_remove(&entry->surface_node_destroy.link);
    entry->surface_node = NULL;
}

static struct blur_surface *entry_for(struct blur_manager *manager, struct wlr_surface *surface, bool create) {
    struct blur_surface *entry;
    wl_list_for_each(entry, &manager->surfaces, link) {
        if (entry->surface == surface) return entry;
    }
    if (!create) return NULL;
    entry = calloc(1, sizeof(*entry));
    if (!entry) return NULL;
    entry->manager = manager;
    entry->surface = surface;
    pixman_region32_init(&entry->blur.region);
    pixman_region32_init(&entry->contrast.region);
    pixman_region32_init(&entry->pending_blur);
    pixman_region32_init(&entry->pending_contrast);
    entry->pending_blur_whole = entry->pending_contrast_whole = true;
    entry->contrast_value = entry->intensity = entry->saturation = 1.0f;
    entry->pending_contrast_value = entry->pending_intensity = entry->pending_saturation = 1.0f;
    entry->surface_destroy.notify = surface_destroyed;
    wl_signal_add(&surface->events.destroy, &entry->surface_destroy);
    wl_list_insert(&manager->surfaces, &entry->link);
    return entry;
}

/* --- org_kde_kwin_blur ------------------------------------------------- */

static void blur_commit(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (!entry) return;
    entry->blur.requested = true;
    entry->blur.whole = entry->pending_blur_whole;
    pixman_region32_copy(&entry->blur.region, &entry->pending_blur);
    entry->dirty = true;
}

static void blur_set_region(struct wl_client *client, struct wl_resource *resource, struct wl_resource *region) {
    (void)client;
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (!entry) return;
    entry->pending_blur_whole = region == NULL;
    pixman_region32_clear(&entry->pending_blur);
    if (region) pixman_region32_copy(&entry->pending_blur, wlr_region_from_resource(region));
}

static void blur_release(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct org_kde_kwin_blur_interface blur_impl = {
    .commit = blur_commit,
    .set_region = blur_set_region,
    .release = blur_release,
};

static void blur_resource_destroyed(struct wl_resource *resource) {
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (!entry) return;
    entry->blur_resource = NULL;
    // As in KWin, the blur goes with its object.
    entry->blur.requested = false;
    hide_background(entry);
    maybe_free(entry);
}

static bool own_surface(struct wl_client *client, struct wl_resource *surface_resource) {
    return surface_resource && wl_resource_get_client(surface_resource) == client;
}

static void blur_manager_create_blur(struct wl_client *client, struct wl_resource *manager_resource, uint32_t id,
        struct wl_resource *surface_resource) {
    struct blur_manager *manager = wl_resource_get_user_data(manager_resource);
    struct wl_resource *resource = wl_resource_create(client, &org_kde_kwin_blur_interface,
        wl_resource_get_version(manager_resource), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    // A client may only blur behind its own surfaces; anything else gets an inert object.
    struct blur_surface *entry = NULL;
    if (manager && own_surface(client, surface_resource)) {
        entry = entry_for(manager, wlr_surface_from_resource(surface_resource), true);
    }
    wl_resource_set_implementation(resource, &blur_impl, entry, blur_resource_destroyed);
    if (!entry) return;
    if (entry->blur_resource) wl_resource_set_user_data(entry->blur_resource, NULL);
    entry->blur_resource = resource;
}

static void blur_manager_unset(struct wl_client *client, struct wl_resource *manager_resource,
        struct wl_resource *surface_resource) {
    struct blur_manager *manager = wl_resource_get_user_data(manager_resource);
    if (!manager || !own_surface(client, surface_resource)) return;
    struct blur_surface *entry = entry_for(manager, wlr_surface_from_resource(surface_resource), false);
    if (!entry) return;
    entry->blur.requested = false;
    hide_background(entry);
}

static const struct org_kde_kwin_blur_manager_interface blur_manager_impl = {
    .create = blur_manager_create_blur,
    .unset = blur_manager_unset,
};

static void blur_manager_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &org_kde_kwin_blur_manager_interface,
        version > BLUR_VERSION ? BLUR_VERSION : (int)version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &blur_manager_impl, data, NULL);
}

/* --- org_kde_kwin_contrast --------------------------------------------- */

static void contrast_commit(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (!entry) return;
    entry->contrast.requested = true;
    entry->contrast.whole = entry->pending_contrast_whole;
    pixman_region32_copy(&entry->contrast.region, &entry->pending_contrast);
    entry->contrast_value = entry->pending_contrast_value;
    entry->intensity = entry->pending_intensity;
    entry->saturation = entry->pending_saturation;
    memcpy(entry->frost, entry->pending_frost, sizeof(entry->frost));
    entry->dirty = true;
}

static void contrast_set_region(struct wl_client *client, struct wl_resource *resource, struct wl_resource *region) {
    (void)client;
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (!entry) return;
    entry->pending_contrast_whole = region == NULL;
    pixman_region32_clear(&entry->pending_contrast);
    if (region) pixman_region32_copy(&entry->pending_contrast, wlr_region_from_resource(region));
}

static float clamp_fixed(wl_fixed_t value, float max) {
    const float v = (float)wl_fixed_to_double(value);
    if (!(v >= 0.0f)) return 0.0f;
    return v > max ? max : v;
}

static void contrast_set_contrast(struct wl_client *client, struct wl_resource *resource, wl_fixed_t value) {
    (void)client;
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (entry) entry->pending_contrast_value = clamp_fixed(value, 4.0f);
}

static void contrast_set_intensity(struct wl_client *client, struct wl_resource *resource, wl_fixed_t value) {
    (void)client;
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (entry) entry->pending_intensity = clamp_fixed(value, 4.0f);
}

static void contrast_set_saturation(struct wl_client *client, struct wl_resource *resource, wl_fixed_t value) {
    (void)client;
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (entry) entry->pending_saturation = clamp_fixed(value, 4.0f);
}

static void contrast_release(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static float channel(int32_t value) {
    if (value < 0) return 0.0f;
    if (value > 255) return 1.0f;
    return (float)value / 255.0f;
}

static void contrast_set_frost(struct wl_client *client, struct wl_resource *resource, int32_t red, int32_t green,
        int32_t blue, int32_t alpha) {
    (void)client;
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (!entry) return;
    entry->pending_frost[0] = channel(red);
    entry->pending_frost[1] = channel(green);
    entry->pending_frost[2] = channel(blue);
    entry->pending_frost[3] = channel(alpha);
}

static void contrast_unset_frost(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (entry) memset(entry->pending_frost, 0, sizeof(entry->pending_frost));
}

static const struct org_kde_kwin_contrast_interface contrast_impl = {
    .commit = contrast_commit,
    .set_region = contrast_set_region,
    .set_contrast = contrast_set_contrast,
    .set_intensity = contrast_set_intensity,
    .set_saturation = contrast_set_saturation,
    .release = contrast_release,
    .set_frost = contrast_set_frost,
    .unset_frost = contrast_unset_frost,
};

static void contrast_resource_destroyed(struct wl_resource *resource) {
    struct blur_surface *entry = wl_resource_get_user_data(resource);
    if (!entry) return;
    entry->contrast_resource = NULL;
    entry->contrast.requested = false;
    hide_background(entry);
    maybe_free(entry);
}

static void contrast_manager_create(struct wl_client *client, struct wl_resource *manager_resource, uint32_t id,
        struct wl_resource *surface_resource) {
    struct blur_manager *manager = wl_resource_get_user_data(manager_resource);
    struct wl_resource *resource = wl_resource_create(client, &org_kde_kwin_contrast_interface,
        wl_resource_get_version(manager_resource), id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    struct blur_surface *entry = NULL;
    if (manager && own_surface(client, surface_resource)) {
        entry = entry_for(manager, wlr_surface_from_resource(surface_resource), true);
    }
    wl_resource_set_implementation(resource, &contrast_impl, entry, contrast_resource_destroyed);
    if (!entry) return;
    if (entry->contrast_resource) wl_resource_set_user_data(entry->contrast_resource, NULL);
    entry->contrast_resource = resource;
}

static void contrast_manager_unset(struct wl_client *client, struct wl_resource *manager_resource,
        struct wl_resource *surface_resource) {
    struct blur_manager *manager = wl_resource_get_user_data(manager_resource);
    if (!manager || !own_surface(client, surface_resource)) return;
    struct blur_surface *entry = entry_for(manager, wlr_surface_from_resource(surface_resource), false);
    if (!entry) return;
    entry->contrast.requested = false;
    hide_background(entry);
}

static const struct org_kde_kwin_contrast_manager_interface contrast_manager_impl = {
    .create = contrast_manager_create,
    .unset = contrast_manager_unset,
};

static void contrast_manager_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &org_kde_kwin_contrast_manager_interface,
        version > CONTRAST_VERSION ? CONTRAST_VERSION : (int)version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &contrast_manager_impl, data, NULL);
}

/* --- Manager ------------------------------------------------------------ */

struct blur_manager *blur_manager_create(struct wl_display *display, struct wlr_renderer *renderer,
        struct wlr_allocator *allocator, struct wlr_scene *scene, const struct blur_host *host) {
    struct blur_manager *manager = calloc(1, sizeof(*manager));
    if (!manager) return NULL;
    manager->display = display;
    manager->renderer = renderer;
    manager->allocator = allocator;
    manager->scene = scene;
    if (host) manager->host = *host;
    wl_list_init(&manager->surfaces);
    wl_list_init(&manager->backdrops);
    manager->blur_global = wl_global_create(display, &org_kde_kwin_blur_manager_interface, BLUR_VERSION, manager,
        blur_manager_bind);
    manager->contrast_global = wl_global_create(display, &org_kde_kwin_contrast_manager_interface,
        CONTRAST_VERSION, manager, contrast_manager_bind);
    if (!manager->blur_global || !manager->contrast_global) {
        blur_manager_destroy(manager);
        return NULL;
    }
    return manager;
}

void blur_manager_destroy(struct blur_manager *manager) {
    if (!manager) return;
    struct blur_surface *entry, *next;
    wl_list_for_each_safe(entry, next, &manager->surfaces, link) {
        entry_free(entry);
    }
    // The overview may still hold backdrops; they become empty shells it frees later.
    struct blur_backdrop *backdrop, *next_backdrop;
    wl_list_for_each_safe(backdrop, next_backdrop, &manager->backdrops, link) {
        drop_canvas(&backdrop->canvas);
        wl_list_remove(&backdrop->link);
        wl_list_init(&backdrop->link);
        backdrop->manager = NULL;
    }
    if (manager->blur_global) wl_global_destroy(manager->blur_global);
    if (manager->contrast_global) wl_global_destroy(manager->contrast_global);
    free(manager);
}

void blur_manager_refresh(struct blur_manager *manager) {
    if (!manager) return;
    struct blur_surface *entry;
    wl_list_for_each(entry, &manager->surfaces, link) {
        entry->hash = 0;
        entry->dirty = true;
    }
    struct blur_backdrop *backdrop;
    wl_list_for_each(backdrop, &manager->backdrops, link) {
        backdrop->hash = 0;
        backdrop->dirty = true;
    }
}

/* --- Finding what's under a surface ------------------------------------- */

static bool reject_input(struct wlr_scene_buffer *buffer, double *x, double *y) {
    (void)buffer;
    (void)x;
    (void)y;
    return false;
}

static struct wlr_scene_buffer *find_surface_node(struct wlr_scene_node *node, struct wlr_surface *surface) {
    if (node->type == WLR_SCENE_NODE_TREE) {
        struct wlr_scene_tree *tree = wl_container_of(node, tree, node);
        struct wlr_scene_node *child;
        wl_list_for_each(child, &tree->children, link) {
            struct wlr_scene_buffer *found = find_surface_node(child, surface);
            if (found) return found;
        }
    } else if (node->type == WLR_SCENE_NODE_BUFFER) {
        struct wlr_scene_buffer *buffer = wlr_scene_buffer_from_node(node);
        struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(buffer);
        if (scene_surface && scene_surface->surface == surface) return buffer;
    }
    return NULL;
}

static void buffer_size(struct wlr_scene_buffer *buffer, int *width, int *height) {
    *width = buffer->dst_width;
    *height = buffer->dst_height;
    if ((*width <= 0 || *height <= 0) && buffer->buffer) {
        *width = buffer->buffer->width;
        *height = buffer->buffer->height;
        if (buffer->transform & WL_OUTPUT_TRANSFORM_90) {
            const int swap = *width;
            *width = *height;
            *height = swap;
        }
    }
}

static uint64_t mix(uint64_t hash, uint64_t value) {
    hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    return hash;
}

static uint64_t bits_of(double value) {
    uint64_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

struct walk {
    struct wlr_scene_node *stop;   // our background node: everything after it is above
    struct wlr_box area;           // layout coordinates
    bool stopped;
    uint64_t hash;
    // Drawing (NULL while only hashing).
    struct wlr_render_pass *pass;
    struct wlr_renderer *renderer;
    double scale;
};

static void walk_node(struct walk *walk, struct wlr_scene_node *node) {
    if (walk->stopped) return;
    if (node == walk->stop) {
        walk->stopped = true;
        return;
    }
    if (!node->enabled) return;
    if (node->type == WLR_SCENE_NODE_TREE) {
        struct wlr_scene_tree *tree = wl_container_of(node, tree, node);
        struct wlr_scene_node *child;
        wl_list_for_each(child, &tree->children, link) {
            walk_node(walk, child);
            if (walk->stopped) return;
        }
        return;
    }
    int x = 0, y = 0;
    wlr_scene_node_coords(node, &x, &y);
    struct wlr_box box = {x, y, 0, 0};
    if (node->type == WLR_SCENE_NODE_RECT) {
        struct wlr_scene_rect *rect = wlr_scene_rect_from_node(node);
        box.width = rect->width;
        box.height = rect->height;
        struct wlr_box hit;
        if (!wlr_box_intersection(&hit, &box, &walk->area)) return;
        walk->hash = mix(walk->hash, (uintptr_t)node);
        walk->hash = mix(walk->hash, ((uint64_t)(uint32_t)x << 32) | (uint32_t)y);
        walk->hash = mix(walk->hash, ((uint64_t)(uint32_t)rect->width << 32) | (uint32_t)rect->height);
        for (int i = 0; i < 4; i++) walk->hash = mix(walk->hash, bits_of(rect->color[i]));
        if (walk->pass) {
            const struct wlr_box dst = {
                (int)lround((x - walk->area.x) * walk->scale), (int)lround((y - walk->area.y) * walk->scale),
                (int)lround(rect->width * walk->scale), (int)lround(rect->height * walk->scale),
            };
            wlr_render_pass_add_rect(walk->pass, &(struct wlr_render_rect_options){
                .box = dst,
                .color = {rect->color[0], rect->color[1], rect->color[2], rect->color[3]},
                .blend_mode = WLR_RENDER_BLEND_MODE_PREMULTIPLIED,
            });
        }
        return;
    }
    if (node->type != WLR_SCENE_NODE_BUFFER) return;
    struct wlr_scene_buffer *buffer = wlr_scene_buffer_from_node(node);
    if (!buffer->buffer || buffer->opacity <= 0.0f) return;
    buffer_size(buffer, &box.width, &box.height);
    struct wlr_box hit;
    if (box.width <= 0 || box.height <= 0 || !wlr_box_intersection(&hit, &box, &walk->area)) return;
    walk->hash = mix(walk->hash, (uintptr_t)node);
    walk->hash = mix(walk->hash, (uintptr_t)buffer->buffer);
    walk->hash = mix(walk->hash, ((uint64_t)(uint32_t)x << 32) | (uint32_t)y);
    walk->hash = mix(walk->hash, ((uint64_t)(uint32_t)box.width << 32) | (uint32_t)box.height);
    walk->hash = mix(walk->hash, bits_of(buffer->opacity));
    walk->hash = mix(walk->hash, (uint64_t)buffer->transform);
    walk->hash = mix(walk->hash, bits_of(buffer->src_box.x) ^ bits_of(buffer->src_box.width));
    struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(buffer);
    // A client may draw into the same buffer again; its commit count changes then.
    if (scene_surface) walk->hash = mix(walk->hash, scene_surface->surface->current.seq);
    if (!walk->pass) return;
    struct wlr_texture *texture = NULL;
    bool own_texture = false;
    struct wlr_client_buffer *client_buffer = wlr_client_buffer_get(buffer->buffer);
    if (client_buffer && client_buffer->texture) {
        texture = client_buffer->texture;
    } else {
        texture = wlr_texture_from_buffer(walk->renderer, buffer->buffer);
        own_texture = texture != NULL;
    }
    if (!texture) return;
    const struct wlr_box dst = {
        (int)lround((x - walk->area.x) * walk->scale), (int)lround((y - walk->area.y) * walk->scale),
        (int)lround(box.width * walk->scale), (int)lround(box.height * walk->scale),
    };
    const float alpha = buffer->opacity;
    wlr_render_pass_add_texture(walk->pass, &(struct wlr_render_texture_options){
        .texture = texture,
        .src_box = buffer->src_box,
        .dst_box = dst,
        .alpha = &alpha,
        .transform = buffer->transform,
        .filter_mode = WLR_SCALE_FILTER_BILINEAR,
        .blend_mode = WLR_RENDER_BLEND_MODE_PREMULTIPLIED,
    });
    // The GLES2 renderer issues the draw right away; GL keeps a deleted texture alive until
    // the draws that use it are done.
    if (own_texture) wlr_texture_destroy(texture);
}

/* --- GL ------------------------------------------------------------------ */

#ifdef MYTOP_HAVE_GLES

static const char vertex_source[] =
    "attribute vec2 pos;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    v_uv = pos;\n"
    "    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

// KWin's blur shaders (src/plugins/blur/shaders/downsample.frag, upsample.frag): dual Kawase.
static const char down_source[] =
    "precision highp float;\n"
    "uniform sampler2D tex;\n"
    "uniform vec2 half_pixel;\n"
    "uniform float offset;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec4 sum = texture2D(tex, v_uv) * 4.0;\n"
    "    sum += texture2D(tex, v_uv - half_pixel.xy * offset);\n"
    "    sum += texture2D(tex, v_uv + half_pixel.xy * offset);\n"
    "    sum += texture2D(tex, v_uv + vec2(half_pixel.x, -half_pixel.y) * offset);\n"
    "    sum += texture2D(tex, v_uv - vec2(half_pixel.x, -half_pixel.y) * offset);\n"
    "    gl_FragColor = sum / 8.0;\n"
    "}\n";

static const char up_source[] =
    "precision highp float;\n"
    "uniform sampler2D tex;\n"
    "uniform vec2 half_pixel;\n"
    "uniform float offset;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec4 sum = texture2D(tex, v_uv + vec2(-half_pixel.x * 2.0, 0.0) * offset);\n"
    "    sum += texture2D(tex, v_uv + vec2(-half_pixel.x, half_pixel.y) * offset) * 2.0;\n"
    "    sum += texture2D(tex, v_uv + vec2(0.0, half_pixel.y * 2.0) * offset);\n"
    "    sum += texture2D(tex, v_uv + vec2(half_pixel.x, half_pixel.y) * offset) * 2.0;\n"
    "    sum += texture2D(tex, v_uv + vec2(half_pixel.x * 2.0, 0.0) * offset);\n"
    "    sum += texture2D(tex, v_uv + vec2(half_pixel.x, -half_pixel.y) * offset) * 2.0;\n"
    "    sum += texture2D(tex, v_uv + vec2(0.0, -half_pixel.y * 2.0) * offset);\n"
    "    sum += texture2D(tex, v_uv + vec2(-half_pixel.x, -half_pixel.y) * offset) * 2.0;\n"
    "    gl_FragColor = sum / 12.0;\n"
    "}\n";

// The last step: the part of the blurred image under the surface, recoloured (saturation or
// contrast, then frost) with KWin's light noise against banding.
static const char final_source[] =
    "precision highp float;\n"
    "uniform sampler2D tex;\n"
    "uniform vec4 source;\n"
    "uniform mat3 matrix;\n"
    "uniform vec3 color_offset;\n"
    "uniform vec4 frost;\n"
    "uniform float noise;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec4 c = texture2D(tex, source.xy + v_uv * source.zw);\n"
    "    vec3 rgb = matrix * c.rgb + color_offset;\n"
    "    rgb = mix(rgb, frost.rgb, frost.a);\n"
    "    float n = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);\n"
    "    rgb += (n - 0.5) * noise;\n"
    "    gl_FragColor = vec4(clamp(rgb, 0.0, 1.0), 1.0);\n"
    "}\n";

static bool build_programs(struct gl_programs *gl) {
    if (gl->tried) return gl->ok;
    gl->tried = true;
    const char *down[] = {down_source}, *up[] = {up_source}, *final[] = {final_source};
    gl->down = effects_gl_program(vertex_source, down, 1);
    gl->up = effects_gl_program(vertex_source, up, 1);
    gl->final = effects_gl_program(vertex_source, final, 1);
    if (!gl->down || !gl->up || !gl->final) return false;
    gl->down_tex = glGetUniformLocation(gl->down, "tex");
    gl->down_half = glGetUniformLocation(gl->down, "half_pixel");
    gl->down_offset = glGetUniformLocation(gl->down, "offset");
    gl->up_tex = glGetUniformLocation(gl->up, "tex");
    gl->up_half = glGetUniformLocation(gl->up, "half_pixel");
    gl->up_offset = glGetUniformLocation(gl->up, "offset");
    gl->final_tex = glGetUniformLocation(gl->final, "tex");
    gl->final_source = glGetUniformLocation(gl->final, "source");
    gl->final_matrix = glGetUniformLocation(gl->final, "matrix");
    gl->final_offset = glGetUniformLocation(gl->final, "color_offset");
    gl->final_frost = glGetUniformLocation(gl->final, "frost");
    gl->final_noise = glGetUniformLocation(gl->final, "noise");
    gl->ok = true;
    return true;
}

static bool bind_texture(struct wlr_texture *texture) {
    unsigned int target, name;
    if (!effects_gl_texture(texture, &target, &name) || target != GL_TEXTURE_2D) return false;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, name);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return true;
}

static void draw_quad(void) {
    static const GLfloat quad[8] = {0, 0, 1, 0, 0, 1, 1, 1};
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    glEnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
}

static bool kawase_pass(struct blur_manager *manager, unsigned int program, int tex_uniform, int half_uniform,
        int offset_uniform, struct wlr_texture *source, int source_width, int source_height,
        struct wlr_buffer *target, int target_width, int target_height, float offset) {
    const GLuint fbo = effects_gl_buffer_fbo(manager->renderer, target);
    if (!fbo || !bind_texture(source)) return false;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, target_width, target_height);
    glUseProgram(program);
    glUniform1i(tex_uniform, 0);
    glUniform2f(half_uniform, 0.5f / (float)source_width, 0.5f / (float)source_height);
    glUniform1f(offset_uniform, offset);
    draw_quad();
    return true;
}

#endif

static bool ensure_level(struct blur_manager *manager, struct blur_canvas *entry, int index, int width, int height,
        const struct wlr_drm_format *format) {
    if (entry->levels[index] && entry->level_width[index] == width && entry->level_height[index] == height) {
        return true;
    }
    if (entry->level_textures[index]) wlr_texture_destroy(entry->level_textures[index]);
    if (entry->levels[index]) wlr_buffer_drop(entry->levels[index]);
    entry->level_textures[index] = NULL;
    entry->levels[index] = wlr_allocator_create_buffer(manager->allocator, width, height, format);
    if (!entry->levels[index]) return false;
    entry->level_textures[index] = wlr_texture_from_buffer(manager->renderer, entry->levels[index]);
    if (!entry->level_textures[index]) {
        wlr_buffer_drop(entry->levels[index]);
        entry->levels[index] = NULL;
        return false;
    }
    entry->level_width[index] = width;
    entry->level_height[index] = height;
    return true;
}

// What render_background draws from and with.
struct blur_job {
    struct wlr_scene_node *root;   // walk the scene from here...
    struct wlr_scene_node *stop;   // ...up to this node (NULL: the whole subtree)
    int strength;                  // 0: BlurStrength from the settings
    const struct blur_surface *look;   // contrast and frost from this surface, or NULL
};

// Draws a background into `canvas` covering `area` (layout coordinates, the surface's region
// bounds) at `scale`, reading from `capture` (area plus margin, clipped to the output).
static bool render_background(struct blur_manager *manager, struct blur_canvas *entry, const struct blur_job *job,
        struct wlr_output *output, struct wlr_box area, struct wlr_box capture, double scale,
        const pixman_region32_t *mask, bool do_blur, bool do_contrast) {
#ifdef MYTOP_HAVE_GLES
    static const float no_frost[4] = {0, 0, 0, 0};
    const float *frost = job->look ? job->look->frost : no_frost;
    if (!job->look) do_contrast = false;
    if (!output->swapchain) return false;
    const struct wlr_drm_format *format = &output->swapchain->format;
    const struct effects_config *config = manager->host.config ? manager->host.config(manager->host.data) : NULL;
    struct effects_blur_params params = {1, 1.5f, 10};
    effects_blur_params(job->strength > 0 ? job->strength : config ? config->blur_strength : 15, &params);
    const int levels = do_blur ? (params.iterations < MAX_LEVELS - 1 ? params.iterations : MAX_LEVELS - 1) : 0;

    int width = (int)lround(capture.width * scale), height = (int)lround(capture.height * scale);
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192) return false;
    for (int i = 0; i <= levels; i++) {
        if (!ensure_level(manager, entry, i, width, height, format)) return false;
        width = (width + 1) / 2;
        height = (height + 1) / 2;
        if (width < 1) width = 1;
        if (height < 1) height = 1;
    }
    const int target_width = (int)lround(area.width * scale), target_height = (int)lround(area.height * scale);
    if (target_width <= 0 || target_height <= 0) return false;
    if (!entry->target || entry->target_width != target_width || entry->target_height != target_height) {
        if (entry->target) wlr_buffer_drop(entry->target);
        entry->target = wlr_allocator_create_buffer(manager->allocator, target_width, target_height, format);
        if (!entry->target) return false;
        entry->target_width = target_width;
        entry->target_height = target_height;
    }

    // 1. What is under the surface, drawn by wlroots' renderer from the scene.
    struct wlr_render_pass *pass = wlr_renderer_begin_buffer_pass(manager->renderer, entry->levels[0], NULL);
    if (!pass) return false;
    wlr_render_pass_add_rect(pass, &(struct wlr_render_rect_options){
        .box = {0, 0, entry->level_width[0], entry->level_height[0]},
        .color = {0, 0, 0, 1},
        .blend_mode = WLR_RENDER_BLEND_MODE_NONE,
    });
    struct walk walk = {
        .stop = job->stop, .area = capture, .pass = pass, .renderer = manager->renderer, .scale = scale,
    };
    walk_node(&walk, job->root);
    if (!wlr_render_pass_submit(pass)) return false;

    // 2. Blur and recolour in wlroots' GL context.
    struct effects_gl_context gl;
    if (!effects_gl_begin(manager->renderer, &gl)) return false;
    bool ok = build_programs(&manager->gl);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    for (int i = 0; ok && i < levels; i++) {
        ok = kawase_pass(manager, manager->gl.down, manager->gl.down_tex, manager->gl.down_half,
            manager->gl.down_offset, entry->level_textures[i], entry->level_width[i], entry->level_height[i],
            entry->levels[i + 1], entry->level_width[i + 1], entry->level_height[i + 1], params.offset);
    }
    for (int i = levels; ok && i > 0; i--) {
        ok = kawase_pass(manager, manager->gl.up, manager->gl.up_tex, manager->gl.up_half, manager->gl.up_offset,
            entry->level_textures[i], entry->level_width[i], entry->level_height[i],
            entry->levels[i - 1], entry->level_width[i - 1], entry->level_height[i - 1], params.offset);
    }
    if (ok) {
        const GLuint fbo = effects_gl_buffer_fbo(manager->renderer, entry->target);
        ok = fbo && bind_texture(entry->level_textures[0]);
        if (ok) {
            float matrix[9], offset[3] = {0, 0, 0};
            if (do_contrast) {
                effects_contrast_matrix(job->look->contrast_value, job->look->intensity, job->look->saturation,
                    matrix, offset);
            } else {
                effects_saturation_matrix(config ? config->blur_saturation / 100.0 : 1.5, matrix);
            }
            if (do_blur && do_contrast) {
                // Blur's own saturation first, then the surface's contrast.
                float saturation[9], combined[9];
                effects_saturation_matrix(config ? config->blur_saturation / 100.0 : 1.5, saturation);
                for (int r = 0; r < 3; r++) {
                    for (int c = 0; c < 3; c++) {
                        combined[r * 3 + c] = matrix[r * 3] * saturation[c] + matrix[r * 3 + 1] * saturation[3 + c]
                            + matrix[r * 3 + 2] * saturation[6 + c];
                    }
                }
                memcpy(matrix, combined, sizeof(matrix));
            }
            const GLfloat columns[9] = {
                matrix[0], matrix[3], matrix[6], matrix[1], matrix[4], matrix[7], matrix[2], matrix[5], matrix[8],
            };
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glViewport(0, 0, target_width, target_height);
            glClearColor(0, 0, 0, 0);
            glClear(GL_COLOR_BUFFER_BIT);
            glUseProgram(manager->gl.final);
            glUniform1i(manager->gl.final_tex, 0);
            glUniform4f(manager->gl.final_source,
                (float)((area.x - capture.x) / (double)capture.width), (float)((area.y - capture.y) / (double)capture.height),
                (float)(area.width / (double)capture.width), (float)(area.height / (double)capture.height));
            glUniformMatrix3fv(manager->gl.final_matrix, 1, GL_FALSE, columns);
            glUniform3f(manager->gl.final_offset, offset[0], offset[1], offset[2]);
            glUniform4f(manager->gl.final_frost, frost[0], frost[1], frost[2], do_contrast ? frost[3] : 0.0f);
            glUniform1f(manager->gl.final_noise, do_blur && config ? (float)config->blur_noise / 255.0f : 0.0f);
            // Only the region the client asked for; the rest of the box stays clear.
            glEnable(GL_SCISSOR_TEST);
            int count = 0;
            const pixman_box32_t *rects = pixman_region32_rectangles((pixman_region32_t *)mask, &count);
            for (int i = 0; i < count; i++) {
                const int x1 = (int)lround((rects[i].x1 - area.x) * scale), y1 = (int)lround((rects[i].y1 - area.y) * scale);
                const int x2 = (int)lround((rects[i].x2 - area.x) * scale), y2 = (int)lround((rects[i].y2 - area.y) * scale);
                if (x2 <= x1 || y2 <= y1) continue;
                glScissor(x1, y1, x2 - x1, y2 - y1);
                draw_quad();
            }
            glDisable(GL_SCISSOR_TEST);
        }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glFlush();
    ok = ok && glGetError() == GL_NO_ERROR;
    effects_gl_end(&gl);
    return ok;
#else
    (void)manager;
    (void)entry;
    (void)job;
    (void)output;
    (void)area;
    (void)capture;
    (void)scale;
    (void)mask;
    (void)do_blur;
    (void)do_contrast;
    return false;
#endif
}

static bool loaded(struct blur_manager *manager, enum effect_id id) {
    return manager->host.loaded && manager->host.loaded(manager->host.data, id);
}

static void update_entry(struct blur_manager *manager, struct blur_surface *entry, struct wlr_output *output,
        struct wlr_box output_box) {
    const bool do_blur = entry->blur.requested && loaded(manager, EFFECT_BLUR);
    const bool do_contrast = entry->contrast.requested && loaded(manager, EFFECT_CONTRAST);
    if ((!do_blur && !do_contrast) || !entry->surface->mapped) {
        hide_background(entry);
        return;
    }
    if (!entry->surface_node) {
        struct wlr_scene_buffer *found = find_surface_node(&manager->scene->tree.node, entry->surface);
        if (!found) {
            hide_background(entry);
            return;
        }
        entry->surface_node = found;
        entry->surface_node_destroy.notify = surface_node_destroyed;
        wl_signal_add(&found->node.events.destroy, &entry->surface_node_destroy);
    }
    struct wlr_scene_buffer *surface_node = entry->surface_node;
    int sx = 0, sy = 0;
    if (!wlr_scene_node_coords(&surface_node->node, &sx, &sy) || !surface_node->node.parent) {
        hide_background(entry);
        return;
    }
    // The region the client asked for, clipped to its surface, in layout coordinates.
    const int width = entry->surface->current.width, height = entry->surface->current.height;
    pixman_region32_t region;
    pixman_region32_init(&region);
    if ((do_blur && entry->blur.whole) || (do_contrast && entry->contrast.whole)) {
        pixman_region32_init_rect(&region, 0, 0, (unsigned)(width > 0 ? width : 0), (unsigned)(height > 0 ? height : 0));
    } else {
        if (do_blur) pixman_region32_union(&region, &region, &entry->blur.region);
        if (do_contrast) pixman_region32_union(&region, &region, &entry->contrast.region);
        pixman_region32_intersect_rect(&region, &region, 0, 0, (unsigned)(width > 0 ? width : 0),
            (unsigned)(height > 0 ? height : 0));
    }
    pixman_region32_translate(&region, sx, sy);
    const pixman_box32_t *extents = pixman_region32_extents(&region);
    struct wlr_box area = {extents->x1, extents->y1, extents->x2 - extents->x1, extents->y2 - extents->y1};
    struct wlr_box on_output;
    if (area.width <= 0 || area.height <= 0) {
        pixman_region32_fini(&region);
        hide_background(entry);
        return;
    }
    if (!wlr_box_intersection(&on_output, &area, &output_box)) {
        pixman_region32_fini(&region);
        return;   // another display draws it
    }
    // Our background node, just under the surface in the same tree.
    struct wlr_scene_tree *parent = surface_node->node.parent;
    if (entry->node && entry->node->node.parent != parent) destroy_background(entry);
    if (!entry->node) {
        entry->node = wlr_scene_buffer_create(parent, NULL);
        if (!entry->node) {
            pixman_region32_fini(&region);
            return;
        }
        entry->node->point_accepts_input = reject_input;
        entry->node_destroy.notify = node_destroyed;
        wl_signal_add(&entry->node->node.events.destroy, &entry->node_destroy);
        entry->hash = 0;
    }
    // Under the surface and every subsurface of it (the parent is the surface's own tree).
    wlr_scene_node_lower_to_bottom(&entry->node->node);
    wlr_scene_node_set_position(&entry->node->node, surface_node->node.x + (area.x - sx),
        surface_node->node.y + (area.y - sy));
    const struct effects_config *config = manager->host.config ? manager->host.config(manager->host.data) : NULL;
    struct effects_blur_params params = {1, 1.5f, 10};
    effects_blur_params(config ? config->blur_strength : 15, &params);
    const int margin = do_blur ? params.expand : 0;
    struct wlr_box grown = {area.x - margin, area.y - margin, area.width + 2 * margin, area.height + 2 * margin};
    struct wlr_box capture;
    // Read only from what this display shows; a part over another display repeats the edge.
    if (!wlr_box_intersection(&capture, &grown, &output_box)) capture = on_output;

    // Redraw only when something under it, or the request, changed.
    struct walk walk = {.stop = &entry->node->node, .area = capture};
    walk.hash = mix(0x51ed270b2f6c3e1bull, ((uint64_t)(uint32_t)area.x << 32) | (uint32_t)area.y);
    walk.hash = mix(walk.hash, ((uint64_t)(uint32_t)area.width << 32) | (uint32_t)area.height);
    walk.hash = mix(walk.hash, bits_of(output->scale));
    walk.hash = mix(walk.hash, (uint64_t)do_blur << 1 | (uint64_t)do_contrast);
    walk.hash = mix(walk.hash, config ? (uint64_t)config->blur_strength << 16 | (uint64_t)config->blur_noise << 8
        | (uint64_t)(uint32_t)config->blur_saturation : 0);
    walk.hash = mix(walk.hash, bits_of(entry->contrast_value) ^ bits_of(entry->intensity * 3.0f)
        ^ bits_of(entry->saturation * 7.0f));
    walk.hash = mix(walk.hash, bits_of(entry->frost[0] + entry->frost[1] * 2 + entry->frost[2] * 4 + entry->frost[3] * 8));
    int rect_count = 0;
    const pixman_box32_t *rects = pixman_region32_rectangles(&region, &rect_count);
    for (int i = 0; i < rect_count; i++) {
        walk.hash = mix(walk.hash, ((uint64_t)(uint32_t)rects[i].x1 << 32) | (uint32_t)rects[i].y1);
        walk.hash = mix(walk.hash, ((uint64_t)(uint32_t)rects[i].x2 << 32) | (uint32_t)rects[i].y2);
    }
    walk_node(&walk, &manager->scene->tree.node);
    if (!walk.stopped) {
        // The background isn't in the scene under the root (another layer moved it); try next frame.
        pixman_region32_fini(&region);
        return;
    }
    if (walk.hash == entry->hash && !entry->dirty) {
        wlr_scene_node_set_enabled(&entry->node->node, true);
        pixman_region32_fini(&region);
        return;
    }
    const struct blur_job job = {
        .root = &manager->scene->tree.node, .stop = &entry->node->node, .look = entry,
    };
    const bool drawn = render_background(manager, &entry->canvas, &job, output, area, capture, output->scale,
        &region, do_blur, do_contrast);
    pixman_region32_fini(&region);
    entry->dirty = false;
    if (!drawn) {
        // Draw flat rather than show a stale or broken background.
        hide_background(entry);
        entry->hash = walk.hash;
        return;
    }
    entry->hash = walk.hash;
    wlr_scene_buffer_set_buffer_with_damage(entry->node, entry->canvas.target, NULL);
    wlr_scene_buffer_set_dest_size(entry->node, area.width, area.height);
    wlr_scene_node_set_enabled(&entry->node->node, true);
}

static void update_backdrop(struct blur_manager *manager, struct blur_backdrop *backdrop, struct wlr_output *output,
        struct wlr_box output_box);

void blur_manager_output_frame(struct blur_manager *manager, struct wlr_output *output) {
    if (!manager || !output || (wl_list_empty(&manager->surfaces) && wl_list_empty(&manager->backdrops))) return;
    if (!effects_gl_available(manager->renderer)) return;
    struct wlr_box output_box = {0};
    struct wlr_scene_output *view = wlr_scene_get_scene_output(manager->scene, output);
    if (!view) return;
    int width = 0, height = 0;
    wlr_output_effective_resolution(output, &width, &height);
    output_box = (struct wlr_box){view->x, view->y, width, height};
    struct blur_surface *entry, *next;
    wl_list_for_each_safe(entry, next, &manager->surfaces, link) {
        update_entry(manager, entry, output, output_box);
    }
    struct blur_backdrop *backdrop, *next_backdrop;
    wl_list_for_each_safe(backdrop, next_backdrop, &manager->backdrops, link) {
        if (backdrop->output == output) update_backdrop(manager, backdrop, output, output_box);
    }
}

/* --- Backdrops for the compositor's own views ---------------------------- */

static void backdrop_hide(struct blur_backdrop *backdrop) {
    if (backdrop->node) wlr_scene_node_set_enabled(&backdrop->node->node, false);
    backdrop->hash = 0;
}

static void backdrop_node_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct blur_backdrop *backdrop = wl_container_of(listener, backdrop, node_destroy);
    wl_list_remove(&backdrop->node_destroy.link);
    wl_list_init(&backdrop->node_destroy.link);
    backdrop->node = NULL;
    backdrop->hash = 0;
}

static void backdrop_source_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct blur_backdrop *backdrop = wl_container_of(listener, backdrop, source_destroy);
    wl_list_remove(&backdrop->source_destroy.link);
    wl_list_init(&backdrop->source_destroy.link);
    backdrop->source = NULL;
    backdrop_hide(backdrop);
}

static void backdrop_output_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct blur_backdrop *backdrop = wl_container_of(listener, backdrop, output_destroy);
    wl_list_remove(&backdrop->output_destroy.link);
    wl_list_init(&backdrop->output_destroy.link);
    backdrop->output = NULL;
    backdrop_hide(backdrop);
}

static void update_backdrop(struct blur_manager *manager, struct blur_backdrop *backdrop, struct wlr_output *output,
        struct wlr_box output_box) {
    if (!backdrop->node || !backdrop->source || !loaded(manager, EFFECT_BLUR)) {
        backdrop_hide(backdrop);
        return;
    }
    struct wlr_box area;
    if (!wlr_box_intersection(&area, &backdrop->box, &output_box)) {
        backdrop_hide(backdrop);
        return;
    }
    // Keep the picture at `box` in layout coordinates wherever its parent is.
    int px = 0, py = 0;
    if (backdrop->node->node.parent) wlr_scene_node_coords(&backdrop->node->node.parent->node, &px, &py);
    wlr_scene_node_set_position(&backdrop->node->node, area.x - px, area.y - py);
    const struct effects_config *config = manager->host.config ? manager->host.config(manager->host.data) : NULL;
    const int strength = backdrop->strength > 0 ? backdrop->strength : config ? config->blur_strength : 15;
    struct effects_blur_params params = {1, 1.5f, 10};
    effects_blur_params(strength, &params);
    struct wlr_box grown = {area.x - params.expand, area.y - params.expand, area.width + 2 * params.expand,
        area.height + 2 * params.expand};
    struct wlr_box capture;
    if (!wlr_box_intersection(&capture, &grown, &output_box)) capture = area;

    struct walk walk = {.stop = NULL, .area = capture};
    walk.hash = mix(0x2b7e151628aed2a6ull, ((uint64_t)(uint32_t)area.x << 32) | (uint32_t)area.y);
    walk.hash = mix(walk.hash, ((uint64_t)(uint32_t)area.width << 32) | (uint32_t)area.height);
    walk.hash = mix(walk.hash, bits_of(output->scale));
    walk.hash = mix(walk.hash, (uint64_t)(uint32_t)strength << 32 | (config ? (uint64_t)config->blur_noise << 16
        | (uint64_t)(uint16_t)config->blur_saturation : 0));
    // A hidden source (the desktop layer under a full-screen window) still shows in the backdrop.
    const bool enabled = backdrop->source->enabled;
    backdrop->source->enabled = true;
    walk_node(&walk, backdrop->source);
    if (walk.hash == backdrop->hash && !backdrop->dirty) {
        backdrop->source->enabled = enabled;
        wlr_scene_node_set_enabled(&backdrop->node->node, true);
        return;
    }
    pixman_region32_t region;
    pixman_region32_init_rect(&region, area.x, area.y, (unsigned)area.width, (unsigned)area.height);
    const struct blur_job job = {.root = backdrop->source, .stop = NULL, .strength = strength, .look = NULL};
    const bool drawn = render_background(manager, &backdrop->canvas, &job, output, area, capture, output->scale,
        &region, true, false);
    backdrop->source->enabled = enabled;
    pixman_region32_fini(&region);
    backdrop->dirty = false;
    backdrop->hash = walk.hash;
    if (!drawn) {
        backdrop_hide(backdrop);
        backdrop->hash = walk.hash;
        return;
    }
    wlr_scene_buffer_set_buffer_with_damage(backdrop->node, backdrop->canvas.target, NULL);
    wlr_scene_buffer_set_dest_size(backdrop->node, area.width, area.height);
    wlr_scene_node_set_enabled(&backdrop->node->node, true);
}

struct blur_backdrop *blur_backdrop_create(struct blur_manager *manager, struct wlr_scene_tree *parent,
        struct wlr_scene_node *source, struct wlr_output *output, struct wlr_box box, int strength) {
    if (!manager || !parent || !source || !output || box.width <= 0 || box.height <= 0) return NULL;
    if (!effects_gl_available(manager->renderer) || !loaded(manager, EFFECT_BLUR)) return NULL;
    struct blur_backdrop *backdrop = calloc(1, sizeof(*backdrop));
    if (!backdrop) return NULL;
    backdrop->node = wlr_scene_buffer_create(parent, NULL);
    if (!backdrop->node) {
        free(backdrop);
        return NULL;
    }
    backdrop->manager = manager;
    backdrop->source = source;
    backdrop->output = output;
    backdrop->box = box;
    backdrop->strength = strength > 15 ? 15 : strength;
    backdrop->dirty = true;
    backdrop->node->point_accepts_input = reject_input;
    // Nothing to show until the first frame draws it.
    wlr_scene_node_set_enabled(&backdrop->node->node, false);
    backdrop->node_destroy.notify = backdrop_node_destroyed;
    wl_signal_add(&backdrop->node->node.events.destroy, &backdrop->node_destroy);
    backdrop->source_destroy.notify = backdrop_source_destroyed;
    wl_signal_add(&source->events.destroy, &backdrop->source_destroy);
    backdrop->output_destroy.notify = backdrop_output_destroyed;
    wl_signal_add(&output->events.destroy, &backdrop->output_destroy);
    wl_list_insert(&manager->backdrops, &backdrop->link);
    wlr_output_schedule_frame(output);
    return backdrop;
}

void blur_backdrop_destroy(struct blur_backdrop *backdrop) {
    if (!backdrop) return;
    wl_list_remove(&backdrop->source_destroy.link);
    wl_list_remove(&backdrop->output_destroy.link);
    if (backdrop->node) {
        wl_list_remove(&backdrop->node_destroy.link);
        wlr_scene_node_destroy(&backdrop->node->node);
    }
    drop_canvas(&backdrop->canvas);
    wl_list_remove(&backdrop->link);
    free(backdrop);
}
