#include "window_capture.h"

#include <drm_fourcc.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <wlr/interfaces/wlr_ext_image_capture_source_v1.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_ext_foreign_toplevel_list_v1.h>
#include <wlr/types/wlr_ext_image_copy_capture_v1.h>
#include <wlr/types/wlr_xdg_shell.h>

#include "ext-image-capture-source-v1-server-protocol.h"

// Limit one primary buffer to 4K and one frame readback per timer interval.
enum { MAX_CAPTURE_WIDTH = 3840, MAX_CAPTURE_HEIGHT = 2160, CAPTURE_INTERVAL_MS = 34 };

struct window_capture {
    struct wl_display *display;
    struct wlr_ext_foreign_toplevel_list_v1 *list;
    struct wlr_ext_image_copy_capture_manager_v1 *copy;
    struct wl_global *manager;
    struct wl_event_source *timer;
    struct wl_client *client;
    struct wl_listener client_destroy;
    struct wlr_xdg_toplevel *target;
    struct wlr_ext_foreign_toplevel_handle_v1 *handle;
    struct wlr_ext_image_capture_source_v1 source;
    bool source_live, source_issued, pending, copied, revoke_pending;
    unsigned sessions;
    struct timespec timestamp;
    void (*ended)(void *data);
    void *data;
};

static struct wlr_texture *primary_texture(struct wlr_xdg_toplevel *target) {
    if (!target || !target->base->surface->mapped) {
        return NULL;
    }
    struct wlr_surface *surface = target->base->surface;
    struct wlr_texture *texture = wlr_surface_get_texture(surface);
    if (!texture || !texture->width || !texture->height
            || texture->width > MAX_CAPTURE_WIDTH || texture->height > MAX_CAPTURE_HEIGHT
            || surface->current.transform != WL_OUTPUT_TRANSFORM_NORMAL
            // A destination size can scale the full buffer. A source rectangle
            // may hide pixels that a raw buffer copy would expose.
            || surface->current.viewport.has_src
            || !wl_list_empty(&surface->current.subsurfaces_below)
            || !wl_list_empty(&surface->current.subsurfaces_above)
            || !wl_list_empty(&target->base->popups)) {
        return NULL;
    }
    // An xdg client can exclude pixels in its margins from its window geometry.
    const struct wlr_box geometry = target->base->geometry;
    if (geometry.x || geometry.y || geometry.width != surface->current.width
            || geometry.height != surface->current.height) {
        return NULL;
    }
    return texture;
}

bool window_capture_capable(struct wlr_xdg_toplevel *target) {
    return primary_texture(target) != NULL;
}

static bool copy_to_shm(struct wlr_ext_image_copy_capture_frame_v1 *frame, struct wlr_texture *texture) {
    struct wlr_buffer *buffer = frame->buffer;
    if (!buffer || buffer->width != (int)texture->width || buffer->height != (int)texture->height) {
        return false;
    }
    void *pixels;
    uint32_t format;
    size_t stride;
    if (!wlr_buffer_begin_data_ptr_access(buffer, WLR_BUFFER_DATA_PTR_ACCESS_WRITE,
            &pixels, &format, &stride)) {
        return false;
    }
    bool copied = format == DRM_FORMAT_ARGB8888 && stride == (size_t)texture->width * 4
        && wlr_texture_read_pixels(texture,
            &(struct wlr_texture_read_pixels_options){
                .data = pixels,
                .format = format,
                .stride = stride,
                .src_box = {.width = texture->width, .height = texture->height},
            });
    wlr_buffer_end_data_ptr_access(buffer);
    return copied;
}

static void copy_frame(struct wlr_ext_image_capture_source_v1 *source,
        struct wlr_ext_image_copy_capture_frame_v1 *frame,
        struct wlr_ext_image_capture_source_v1_frame_event *event) {
    (void)event;
    struct window_capture *capture = wl_container_of(source, capture, source);
    struct wlr_texture *texture = primary_texture(capture->target);
    if (!capture->client || capture->revoke_pending || capture->copied || !texture || texture->width != source->width
            || texture->height != source->height || !copy_to_shm(frame, texture)) {
        wlr_ext_image_copy_capture_frame_v1_fail(frame, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_UNKNOWN);
        return;
    }
    capture->copied = true;
    wlr_ext_image_copy_capture_frame_v1_ready(frame, WL_OUTPUT_TRANSFORM_NORMAL, &capture->timestamp);
}

static int emit_frame(void *data) {
    struct window_capture *capture = data;
    capture->pending = false;
    if (!capture->source_live || !capture->client) {
        return 0;
    }
    struct wlr_texture *texture = primary_texture(capture->target);
    if (capture->revoke_pending || !texture || texture->width != capture->source.width
            || texture->height != capture->source.height) {
        window_capture_revoke(capture);
        capture->ended(capture->data);
        return 0;
    }
    capture->copied = false;
    clock_gettime(CLOCK_MONOTONIC, &capture->timestamp);
    pixman_region32_t damage;
    pixman_region32_init_rect(&damage, 0, 0, capture->source.width, capture->source.height);
    struct wlr_ext_image_capture_source_v1_frame_event event = {.damage = &damage};
    wl_signal_emit_mutable(&capture->source.events.frame, &event);
    pixman_region32_fini(&damage);
    return 0;
}

static void schedule_frame(struct wlr_ext_image_capture_source_v1 *source) {
    struct window_capture *capture = wl_container_of(source, capture, source);
    if (!capture->pending) {
        capture->pending = wl_event_source_timer_update(capture->timer, CAPTURE_INTERVAL_MS) == 0;
    }
}

static void start_session(struct wlr_ext_image_capture_source_v1 *source, bool with_cursors) {
    struct window_capture *capture = wl_container_of(source, capture, source);
    if (capture->sessions < 2) {
        capture->sessions++;
    }
    if (capture->sessions > 1 || with_cursors) {
        // wlroots 0.19's start callback cannot refuse a session synchronously.
        capture->revoke_pending = true;
        capture->pending = wl_event_source_timer_update(capture->timer, 1) == 0;
    }
}

static void stop_session(struct wlr_ext_image_capture_source_v1 *source) {
    struct window_capture *capture = wl_container_of(source, capture, source);
    if (capture->sessions > 0) {
        capture->sessions--;
    }
    // A consumer gets one capture session. Source teardown also calls stop,
    // so only schedule revocation when the grant is still live.
    if (capture->source_live && capture->client && !capture->sessions && !capture->revoke_pending) {
        capture->revoke_pending = true;
        capture->pending = wl_event_source_timer_update(capture->timer, 1) == 0;
    }
}

static const struct wlr_ext_image_capture_source_v1_interface source_ops = {
    .start = start_session,
    .stop = stop_session,
    .schedule_frame = schedule_frame,
    .copy_frame = copy_frame,
};

static void create_source(struct wl_client *client, struct wl_resource *resource, uint32_t id,
        struct wl_resource *toplevel) {
    struct window_capture *capture = wl_resource_get_user_data(resource);
    if (client != capture->client || !capture->source_live || capture->source_issued
            || wlr_ext_foreign_toplevel_handle_v1_from_resource(toplevel) != capture->handle) {
        wlr_ext_image_capture_source_v1_create_resource(NULL, client, id);
        return;
    }
    capture->source_issued = wlr_ext_image_capture_source_v1_create_resource(&capture->source, client, id);
}

static void destroy_manager_resource(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct ext_foreign_toplevel_image_capture_source_manager_v1_interface manager_ops = {
    .create_source = create_source,
    .destroy = destroy_manager_resource,
};

static void bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct window_capture *capture = data;
    if (client != capture->client) {
        wl_client_post_implementation_error(client, "Window capture requires a private grant");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client,
        &ext_foreign_toplevel_image_capture_source_manager_v1_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &manager_ops, capture, NULL);
}

void window_capture_revoke(struct window_capture *capture) {
    if (!capture) {
        return;
    }
    capture->target = NULL;
    capture->pending = false;
    capture->revoke_pending = false;
    wl_event_source_timer_update(capture->timer, 0);
    if (capture->source_live) {
        capture->source_live = false;
        wlr_ext_image_capture_source_v1_finish(&capture->source);
    }
    if (capture->handle) {
        wlr_ext_foreign_toplevel_handle_v1_destroy(capture->handle);
        capture->handle = NULL;
    }
    if (capture->client) {
        struct wl_client *client = capture->client;
        capture->client = NULL;
        wl_list_remove(&capture->client_destroy.link);
        wl_client_destroy(client);
    }
}

static void client_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct window_capture *capture = wl_container_of(listener, capture, client_destroy);
    capture->client = NULL;
    wl_list_remove(&capture->client_destroy.link);
    window_capture_revoke(capture);
    capture->ended(capture->data);
}

bool window_capture_grant(struct window_capture *capture, struct wlr_xdg_toplevel *target, int fd) {
    struct wlr_texture *texture = primary_texture(target);
    if (!capture || capture->client || !texture) {
        close(fd);
        return false;
    }
    wlr_ext_image_capture_source_v1_init(&capture->source, &source_ops);
    capture->source_live = true;
    capture->source_issued = false;
    capture->sessions = 0;
    capture->source.width = texture->width;
    capture->source.height = texture->height;
    capture->source.shm_formats = malloc(sizeof(uint32_t));
    if (!capture->source.shm_formats) {
        goto failure;
    }
    capture->source.shm_formats[0] = DRM_FORMAT_ARGB8888;
    capture->source.shm_formats_len = 1;
    const struct wlr_ext_foreign_toplevel_handle_v1_state metadata = {
        .title = target->title ? target->title : "Window",
        .app_id = target->app_id ? target->app_id : "",
    };
    capture->handle = wlr_ext_foreign_toplevel_handle_v1_create(capture->list, &metadata);
    if (!capture->handle) {
        goto failure;
    }
    capture->client = wl_client_create(capture->display, fd);
    if (!capture->client) {
        goto failure;
    }
    capture->target = target;
    capture->client_destroy.notify = client_destroyed;
    wl_client_add_destroy_listener(capture->client, &capture->client_destroy);
    return true;

failure:
    close(fd);
    window_capture_revoke(capture);
    return false;
}

struct window_capture *window_capture_create(struct wl_display *display,
        void (*ended)(void *data), void *data) {
    struct window_capture *capture = calloc(1, sizeof(*capture));
    if (!capture) {
        return NULL;
    }
    capture->display = display;
    capture->ended = ended;
    capture->data = data;
    capture->timer = wl_event_loop_add_timer(wl_display_get_event_loop(display), emit_frame, capture);
    capture->list = wlr_ext_foreign_toplevel_list_v1_create(display, 1);
    capture->copy = wlr_ext_image_copy_capture_manager_v1_create(display, 1);
    capture->manager = wl_global_create(display, &ext_foreign_toplevel_image_capture_source_manager_v1_interface,
        1, capture, bind_manager);
    if (!capture->timer || !capture->list || !capture->copy || !capture->manager) {
        // The caller aborts before opening a display socket. wlroots owns its globals.
        if (capture->manager) {
            wl_global_destroy(capture->manager);
        }
        if (capture->timer) {
            wl_event_source_remove(capture->timer);
        }
        free(capture);
        return NULL;
    }
    return capture;
}

void window_capture_destroy(struct window_capture *capture) {
    if (capture) {
        window_capture_revoke(capture);
        wl_global_destroy(capture->manager);
        wl_event_source_remove(capture->timer);
        free(capture);
    }
}

bool window_capture_controls_global(const struct window_capture *capture, const struct wl_global *global) {
    return capture && (global == capture->manager || global == capture->list->global
        || global == capture->copy->global);
}

bool window_capture_is_client(const struct window_capture *capture, const struct wl_client *client) {
    return capture && client && client == capture->client;
}
