#define _GNU_SOURCE
#include "kwin_screenshot.h"

#include <stdlib.h>

#if defined(MYTOP_HAVE_LOGIND)

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_ext_foreign_toplevel_list_v1.h>
#include <wlr/types/wlr_ext_image_capture_source_v1.h>
#include <wlr/types/wlr_ext_image_copy_capture_v1.h>
#include <drm_fourcc.h>
#include <pixman.h>
#include <time.h>
#include <wlr/interfaces/wlr_ext_image_capture_source_v1.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>

#include "caller_identity.h"
#include "screenshot_pick.h"
#include "ext-image-capture-source-v1-server-protocol.h"

extern char **environ;

#define SERVICE "org.kde.KWin.ScreenShot2"
#define PATH "/org/kde/KWin/ScreenShot2"
#define INTERFACE "org.kde.KWin.ScreenShot2"
#define VERSION 4u

#define ERROR_CANCELLED INTERFACE ".Error.Cancelled"
#define ERROR_INVALID_WINDOW INTERFACE ".Error.InvalidWindow"
#define ERROR_NO_ACTIVE_WINDOW INTERFACE ".Error.NoActiveWindow"
#define ERROR_INVALID_AREA INTERFACE ".Error.InvalidArea"
#define ERROR_INVALID_SCREEN INTERFACE ".Error.InvalidScreen"
#define ERROR_FILE_DESCRIPTOR INTERFACE ".Error.FileDescriptor"
#define ERROR_NO_AUTHORIZED INTERFACE ".Error.NoAuthorized"

enum {
    MAX_WAITING = 8,
    MAX_SCREENS = SHOT_MAX_SOURCES,
    MAX_WINDOW_IDS = 64,
    MAX_REFUSALS_LOGGED = 16,
    RUN_TIMEOUT_MS = 15000,
    NAME_MAX_LENGTH = 64,
    ID_LENGTH = 39, // {8-4-4-4-12}
};

struct shot_options {
    bool cursor, decoration, shadow, native;
};

struct shot_request {
    struct kwin_screenshot *owner;
    sd_bus_message *message;
    // CaptureInteractive: the person picks what is captured before anything is (tracker #1040, item 01).
    bool interactive;
    enum shot_pick_kind pick_kind;
    char caller_exe[256];
    sd_bus_track *caller; // the caller on the bus; its leaving cancels the request
    int fd;
    struct shot_options options;
    struct shot_plan plan;
    char source_names[SHOT_MAX_SOURCES][NAME_MAX_LENGTH];
    char screen[NAME_MAX_LENGTH]; // "screen" in the results, or empty
    // A window capture: the surface, watched so a closed window cancels the run.
    struct wlr_surface *surface;
    struct wl_listener surface_destroy;
    bool replied;
    struct shot_request *next;
};

struct window_id {
    struct wlr_surface *surface;
    char id[ID_LENGTH + 1];
    struct wl_listener destroy;
};

struct kwin_screenshot {
    struct kwin_screenshot_host host;
    struct wl_event_loop *loop;
    sd_bus *bus;
    bool own_bus; // opened here (not handed in by a test)
    sd_event *event;
    sd_bus_slot *slot;
    struct wl_event_source *bus_source;

    // The capture globals, seen only by the running helper.
    struct wlr_ext_output_image_capture_source_manager_v1 *output_sources;
    struct wlr_ext_image_copy_capture_manager_v1 *copy;
    struct wlr_ext_foreign_toplevel_list_v1 *toplevels;
    struct wl_global *toplevel_sources; // ext_foreign_toplevel_image_capture_source_manager_v1 (wlroots 0.19 has none)

    struct shot_request *queue;
    size_t waiting;

    struct shot_request *running;
    bool picking; // the running request waits for the person to pick
    pid_t pid;
    struct wl_client *client;
    struct wl_listener client_destroy;
    int status_fd;
    struct wl_event_source *status_source;
    char status[64];
    size_t status_length;
    struct wl_event_source *timeout;
    // A window capture: the window drawn alone, at `window_scale`, offset so its extents start at 0,0.
    struct wlr_ext_image_capture_source_v1 window_source;
    bool window_source_live, window_source_issued, window_frame_pending;
    struct wl_event_source *window_frame_timer;
    int window_origin_x, window_origin_y;
    double window_scale;
    struct wlr_ext_foreign_toplevel_handle_v1 *handle;

    struct window_id ids[MAX_WINDOW_IDS];
    size_t next_id;

    char refused[MAX_REFUSALS_LOGGED][256];
    size_t refused_count;
};

static void start_next(struct kwin_screenshot *screenshot);

// Replies. A request gets exactly one.

static void flush_bus(struct kwin_screenshot *screenshot) {
    if (screenshot->bus) sd_bus_flush(screenshot->bus);
}

static void reply_error(struct shot_request *request, const char *name, const char *text) {
    if (request->replied) return;
    request->replied = true;
    sd_bus_reply_method_errorf(request->message, name, "%s", text);
    flush_bus(request->owner);
}

static int append_entry(sd_bus_message *reply, const char *key, const char *type, ...) {
    va_list args;
    va_start(args, type);
    int r = sd_bus_message_open_container(reply, 'e', "sv");
    if (r >= 0) r = sd_bus_message_append(reply, "s", key);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'v', type);
    if (r >= 0) r = sd_bus_message_appendv(reply, type, args);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    va_end(args);
    return r;
}

static void reply_results(struct shot_request *request, uint32_t stride, uint32_t format, const char *window_id) {
    if (request->replied) return;
    request->replied = true;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(request->message, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "{sv}");
    if (r >= 0) r = append_entry(reply, "type", "s", "raw");
    if (r >= 0) r = append_entry(reply, "format", "u", format);
    if (r >= 0) r = append_entry(reply, "width", "u", request->plan.width);
    if (r >= 0) r = append_entry(reply, "height", "u", request->plan.height);
    if (r >= 0) r = append_entry(reply, "stride", "u", stride);
    if (r >= 0) r = append_entry(reply, "scale", "d", request->plan.scale);
    if (r >= 0 && request->screen[0]) r = append_entry(reply, "screen", "s", request->screen);
    if (r >= 0 && window_id) r = append_entry(reply, "windowId", "s", window_id);
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    if (r < 0) {
        wlr_log(WLR_ERROR, "Could not send a screenshot reply: %s", strerror(-r));
    }
    flush_bus(request->owner);
}

static void request_free(struct shot_request *request) {
    if (!request) return;
    if (!request->replied) reply_error(request, ERROR_CANCELLED, "The screenshot was cancelled");
    if (request->caller) {
        sd_bus_track_set_userdata(request->caller, NULL);
        sd_bus_track_unref(request->caller);
    }
    if (request->surface) wl_list_remove(&request->surface_destroy.link);
    if (request->fd >= 0) close(request->fd);
    sd_bus_message_unref(request->message);
    free(request);
}

static void request_surface_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct shot_request *request = wl_container_of(listener, request, surface_destroy);
    wl_list_remove(&request->surface_destroy.link);
    request->surface = NULL;
    // A run in progress then fails to draw the window and the caller gets Cancelled; a waiting request is refused
    // when its turn comes.
}

static void watch_surface(struct shot_request *request, struct wlr_surface *surface) {
    request->surface = surface;
    request->surface_destroy.notify = request_surface_destroyed;
    wl_signal_add(&surface->events.destroy, &request->surface_destroy);
}

// Window ids: KWin hands out a UUID per window; Lavender gives one to each window it captures and takes it back in
// CaptureWindow.

static void window_id_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct window_id *entry = wl_container_of(listener, entry, destroy);
    wl_list_remove(&entry->destroy.link);
    entry->surface = NULL;
    entry->id[0] = '\0';
}

static const char *window_id_for(struct kwin_screenshot *screenshot, struct wlr_surface *surface) {
    for (size_t i = 0; i < MAX_WINDOW_IDS; i++) {
        if (screenshot->ids[i].surface == surface) return screenshot->ids[i].id;
    }
    uint8_t bytes[16];
    if (getrandom(bytes, sizeof(bytes), 0) != (ssize_t)sizeof(bytes)) return NULL;
    bytes[6] = (uint8_t)((bytes[6] & 0x0f) | 0x40);
    bytes[8] = (uint8_t)((bytes[8] & 0x3f) | 0x80);
    struct window_id *entry = &screenshot->ids[screenshot->next_id];
    screenshot->next_id = (screenshot->next_id + 1) % MAX_WINDOW_IDS;
    if (entry->surface) window_id_destroyed(&entry->destroy, NULL);
    snprintf(entry->id, sizeof(entry->id),
        "{%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x}",
        bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7], bytes[8], bytes[9],
        bytes[10], bytes[11], bytes[12], bytes[13], bytes[14], bytes[15]);
    entry->surface = surface;
    entry->destroy.notify = window_id_destroyed;
    wl_signal_add(&surface->events.destroy, &entry->destroy);
    return entry->id;
}

static struct wlr_surface *surface_for_window_id(struct kwin_screenshot *screenshot, const char *id) {
    if (!id || strlen(id) != ID_LENGTH) return NULL;
    for (size_t i = 0; i < MAX_WINDOW_IDS; i++) {
        if (screenshot->ids[i].surface && strcmp(screenshot->ids[i].id, id) == 0) return screenshot->ids[i].surface;
    }
    return NULL;
}

// The helper run.

static void stop_run(struct kwin_screenshot *screenshot) {
    if (screenshot->picking) {
        // The pick on screen goes without calling back.
        screenshot->picking = false;
        if (screenshot->host.pick_cancel) screenshot->host.pick_cancel(screenshot->host.data);
    }
    if (screenshot->status_source) {
        wl_event_source_remove(screenshot->status_source);
        screenshot->status_source = NULL;
    }
    if (screenshot->status_fd >= 0) {
        close(screenshot->status_fd);
        screenshot->status_fd = -1;
    }
    if (screenshot->timeout) {
        wl_event_source_remove(screenshot->timeout);
        screenshot->timeout = NULL;
    }
    if (screenshot->client) {
        struct wl_client *client = screenshot->client;
        wl_list_remove(&screenshot->client_destroy.link);
        screenshot->client = NULL;
        wl_client_destroy(client);
    }
    if (screenshot->pid > 0) {
        kill(-screenshot->pid, SIGKILL);
        while (waitpid(screenshot->pid, NULL, 0) < 0 && errno == EINTR) {
        }
        screenshot->pid = 0;
    }
    if (screenshot->handle) {
        wlr_ext_foreign_toplevel_handle_v1_destroy(screenshot->handle);
        screenshot->handle = NULL;
    }
    if (screenshot->window_source_live) {
        wlr_ext_image_capture_source_v1_finish(&screenshot->window_source);
        free(screenshot->window_source.shm_formats);
        memset(&screenshot->window_source, 0, sizeof(screenshot->window_source));
        screenshot->window_source_live = false;
        screenshot->window_source_issued = false;
    }
    if (screenshot->window_frame_timer) {
        wl_event_source_remove(screenshot->window_frame_timer);
        screenshot->window_frame_timer = NULL;
    }
    screenshot->window_frame_pending = false;
    struct shot_request *request = screenshot->running;
    screenshot->running = NULL;
    screenshot->status_length = 0;
    request_free(request);
}

static void finish_run(struct kwin_screenshot *screenshot) {
    stop_run(screenshot);
    start_next(screenshot);
}

static void client_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct kwin_screenshot *screenshot = wl_container_of(listener, screenshot, client_destroy);
    wl_list_remove(&screenshot->client_destroy.link);
    screenshot->client = NULL;
    // The helper closes its connection when it exits, after writing the picture.
    finish_run(screenshot);
}

static int run_timed_out(void *data) {
    struct kwin_screenshot *screenshot = data;
    wlr_log(WLR_ERROR, "A screenshot took too long and was stopped");
    finish_run(screenshot);
    return 0;
}

static void handle_status_line(struct kwin_screenshot *screenshot) {
    struct shot_request *request = screenshot->running;
    if (!request || request->replied) return;
    uint32_t stride = 0, format = 0;
    if (screenshot->host.locked(screenshot->host.data)) {
        // The picture may hold what was on screen just before locking; it is not handed out.
        reply_error(request, ERROR_CANCELLED, "The session was locked");
        finish_run(screenshot);
        return;
    }
    if (!shot_parse_status(screenshot->status, &request->plan, &stride, &format)) {
        reply_error(request, ERROR_CANCELLED, "The screenshot could not be taken");
        finish_run(screenshot);
        return;
    }
    const char *window_id = request->plan.sources[0].screen == SHOT_WINDOW && request->surface
        ? window_id_for(screenshot, request->surface) : NULL;
    reply_results(request, stride, format, window_id);
    // The helper writes the pixels now and exits; its disconnect ends the run.
}

static int status_readable(int fd, uint32_t mask, void *data) {
    struct kwin_screenshot *screenshot = data;
    for (;;) {
        if (screenshot->status_length >= sizeof(screenshot->status) - 1) {
            reply_error(screenshot->running, ERROR_CANCELLED, "The screenshot could not be taken");
            finish_run(screenshot);
            return 0;
        }
        const ssize_t n = read(fd, screenshot->status + screenshot->status_length,
            sizeof(screenshot->status) - 1 - screenshot->status_length);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) break;
        if (n <= 0) {
            // The helper closed its report without a line: it failed.
            if (screenshot->running && !screenshot->running->replied) {
                reply_error(screenshot->running, ERROR_CANCELLED, "The screenshot could not be taken");
                finish_run(screenshot);
                return 0;
            }
            wl_event_source_remove(screenshot->status_source);
            screenshot->status_source = NULL;
            close(screenshot->status_fd);
            screenshot->status_fd = -1;
            return 0;
        }
        screenshot->status_length += (size_t)n;
        screenshot->status[screenshot->status_length] = '\0';
        if (memchr(screenshot->status, '\n', screenshot->status_length)) {
            handle_status_line(screenshot);
            return 0;
        }
    }
    (void)mask;
    return 0;
}

// Moves `fd` to a descriptor of at least 10, close-on-exec, so the dup2 calls into 3, 4 and 5 never meet it.
static int high_fd(int fd) {
    const int moved = fcntl(fd, F_DUPFD_CLOEXEC, 10);
    close(fd);
    return moved;
}

static int spawn_helper(pid_t *pid, char *const argv[], int socket_fd, int image_fd, int status_fd) {
    size_t count = 0;
    while (environ[count]) count++;
    char **environment = calloc(count + 2, sizeof(*environment));
    if (!environment) return ENOMEM;
    size_t used = 0;
    for (size_t i = 0; i < count; i++) {
        const char *entry = environ[i];
        if (strncmp(entry, "WAYLAND_DISPLAY=", 16) && strncmp(entry, "WAYLAND_SOCKET=", 15)
                && strncmp(entry, "DISPLAY=", 8) && strncmp(entry, "XAUTHORITY=", 11)) {
            environment[used++] = environ[i];
        }
    }
    environment[used++] = "WAYLAND_SOCKET=3";
    posix_spawn_file_actions_t files;
    posix_spawnattr_t attr;
    int result = posix_spawn_file_actions_init(&files);
    if (result) {
        free(environment);
        return result;
    }
    result = posix_spawn_file_actions_adddup2(&files, socket_fd, 3);
    if (!result) result = posix_spawn_file_actions_adddup2(&files, image_fd, 4);
    if (!result) result = posix_spawn_file_actions_adddup2(&files, status_fd, 5);
    if (!result) result = posix_spawnattr_init(&attr);
    if (!result) {
        sigset_t unblocked;
        sigemptyset(&unblocked);
        result = posix_spawnattr_setsigmask(&attr, &unblocked);
        if (!result) result = posix_spawnattr_setpgroup(&attr, 0);
        if (!result) result = posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETPGROUP);
        if (!result) result = posix_spawn(pid, argv[0], &files, &attr, argv, environment);
        posix_spawnattr_destroy(&attr);
    }
    posix_spawn_file_actions_destroy(&files);
    free(environment);
    return result;
}

static void add_number(char **argv, size_t *argc, char storage[][32], size_t *used, double value) {
    snprintf(storage[*used], 32, "%.4f", value);
    argv[(*argc)++] = storage[(*used)++];
}

struct extents {
    bool any;
    int x1, y1, x2, y2;
};

static void add_surface_extent(struct wlr_surface *surface, int sx, int sy, void *data) {
    struct extents *extents = data;
    const int width = surface->current.width, height = surface->current.height;
    if (width <= 0 || height <= 0 || !wlr_surface_has_buffer(surface)) return;
    if (!extents->any) {
        *extents = (struct extents){true, sx, sy, sx + width, sy + height};
        return;
    }
    if (sx < extents->x1) extents->x1 = sx;
    if (sy < extents->y1) extents->y1 = sy;
    if (sx + width > extents->x2) extents->x2 = sx + width;
    if (sy + height > extents->y2) extents->y2 = sy + height;
}

struct draw_context {
    pixman_image_t *target;
    int origin_x, origin_y;
    double scale;
    bool failed;
};

// Copies one surface's pixels (its viewport's part of the buffer) and composites them, scaled, onto the target.
static void draw_surface(struct wlr_surface *surface, int sx, int sy, void *data) {
    struct draw_context *context = data;
    struct wlr_texture *texture = wlr_surface_get_texture(surface);
    if (!texture || surface->current.width <= 0 || surface->current.height <= 0) return;
    struct wlr_fbox source;
    wlr_surface_get_buffer_source_box(surface, &source);
    int src_x = (int)floor(source.x), src_y = (int)floor(source.y);
    int src_w = (int)ceil(source.width), src_h = (int)ceil(source.height);
    if (src_x < 0) src_x = 0;
    if (src_y < 0) src_y = 0;
    if (src_x + src_w > (int)texture->width) src_w = (int)texture->width - src_x;
    if (src_y + src_h > (int)texture->height) src_h = (int)texture->height - src_y;
    if (src_w <= 0 || src_h <= 0 || src_w > SHOT_MAX_SIDE || src_h > SHOT_MAX_SIDE) return;
    uint32_t *pixels = malloc((size_t)src_w * (size_t)src_h * 4);
    if (!pixels) {
        context->failed = true;
        return;
    }
    if (!wlr_texture_read_pixels(texture, &(struct wlr_texture_read_pixels_options){
            .data = pixels,
            .format = DRM_FORMAT_ARGB8888,
            .stride = (uint32_t)src_w * 4,
            .src_box = {.x = src_x, .y = src_y, .width = src_w, .height = src_h},
        })) {
        free(pixels);
        context->failed = true;
        return;
    }
    pixman_image_t *image = pixman_image_create_bits(PIXMAN_a8r8g8b8, src_w, src_h, pixels, src_w * 4);
    const int x1 = (int)lround((sx - context->origin_x) * context->scale);
    const int y1 = (int)lround((sy - context->origin_y) * context->scale);
    const int x2 = (int)lround((sx - context->origin_x + surface->current.width) * context->scale);
    const int y2 = (int)lround((sy - context->origin_y + surface->current.height) * context->scale);
    // A buffer with a transform (rare for windows) is drawn untransformed, stretched to the surface's size.
    if (image && x2 > x1 && y2 > y1) {
        pixman_transform_t transform;
        pixman_transform_init_scale(&transform, pixman_double_to_fixed((double)src_w / (x2 - x1)),
            pixman_double_to_fixed((double)src_h / (y2 - y1)));
        pixman_image_set_transform(image, &transform);
        pixman_image_set_filter(image, PIXMAN_FILTER_BILINEAR, NULL, 0);
        pixman_image_composite32(PIXMAN_OP_OVER, image, NULL, context->target, 0, 0, 0, 0, x1, y1, x2 - x1, y2 - y1);
    }
    if (image) pixman_image_unref(image);
    free(pixels);
}

// Draws the window's surfaces, and nothing else, straight into the helper's shared-memory buffer.
static bool draw_window(struct kwin_screenshot *screenshot, struct wlr_buffer *target) {
    struct shot_request *request = screenshot->running;
    if (!request || !request->surface || !request->surface->mapped) return false;
    const int width = (int)screenshot->window_source.width, height = (int)screenshot->window_source.height;
    if (!target || target->width != width || target->height != height) return false;
    void *pixels = NULL;
    uint32_t pixel_format = 0;
    size_t stride = 0;
    if (!wlr_buffer_begin_data_ptr_access(target, WLR_BUFFER_DATA_PTR_ACCESS_WRITE, &pixels, &pixel_format,
            &stride)) {
        return false;
    }
    bool ok = false;
    if (pixel_format == DRM_FORMAT_ARGB8888 && stride == (size_t)width * 4) {
        memset(pixels, 0, stride * (size_t)height);
        struct draw_context context = {
            .target = pixman_image_create_bits(PIXMAN_a8r8g8b8, width, height, pixels, (int)stride),
            .origin_x = screenshot->window_origin_x,
            .origin_y = screenshot->window_origin_y,
            .scale = screenshot->window_scale,
        };
        if (context.target) {
            wlr_surface_for_each_surface(request->surface, draw_surface, &context);
            pixman_image_unref(context.target);
            ok = !context.failed;
        }
    }
    wlr_buffer_end_data_ptr_access(target);
    return ok;
}

static void window_copy_frame(struct wlr_ext_image_capture_source_v1 *source,
        struct wlr_ext_image_copy_capture_frame_v1 *frame,
        struct wlr_ext_image_capture_source_v1_frame_event *event) {
    (void)event;
    struct kwin_screenshot *screenshot = wl_container_of(source, screenshot, window_source);
    if (screenshot->host.locked(screenshot->host.data) || !draw_window(screenshot, frame->buffer)) {
        wlr_ext_image_copy_capture_frame_v1_fail(frame, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_UNKNOWN);
        return;
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_ext_image_copy_capture_frame_v1_ready(frame, WL_OUTPUT_TRANSFORM_NORMAL, &now);
}

static int window_emit_frame(void *data) {
    struct kwin_screenshot *screenshot = data;
    screenshot->window_frame_pending = false;
    if (!screenshot->window_source_live) return 0;
    pixman_region32_t damage;
    pixman_region32_init_rect(&damage, 0, 0, screenshot->window_source.width, screenshot->window_source.height);
    struct wlr_ext_image_capture_source_v1_frame_event event = {.damage = &damage};
    wl_signal_emit_mutable(&screenshot->window_source.events.frame, &event);
    pixman_region32_fini(&damage);
    return 0;
}

static void window_schedule_frame(struct wlr_ext_image_capture_source_v1 *source) {
    struct kwin_screenshot *screenshot = wl_container_of(source, screenshot, window_source);
    if (!screenshot->window_frame_pending && screenshot->window_frame_timer) {
        screenshot->window_frame_pending = wl_event_source_timer_update(screenshot->window_frame_timer, 1) == 0;
    }
}

static void window_start(struct wlr_ext_image_capture_source_v1 *source, bool with_cursors) {
    (void)source;
    (void)with_cursors; // a window picture never shows the pointer
}

static void window_stop(struct wlr_ext_image_capture_source_v1 *source) {
    (void)source;
}

static const struct wlr_ext_image_capture_source_v1_interface window_source_ops = {
    .start = window_start,
    .stop = window_stop,
    .schedule_frame = window_schedule_frame,
    .copy_frame = window_copy_frame,
};

static void create_window_source(struct wl_client *client, struct wl_resource *resource, uint32_t id,
        struct wl_resource *toplevel) {
    struct kwin_screenshot *screenshot = wl_resource_get_user_data(resource);
    if (!screenshot || client != screenshot->client || !screenshot->window_source_live
            || screenshot->window_source_issued || !screenshot->handle
            || wlr_ext_foreign_toplevel_handle_v1_from_resource(toplevel) != screenshot->handle) {
        wlr_ext_image_capture_source_v1_create_resource(NULL, client, id);
        return;
    }
    screenshot->window_source_issued =
        wlr_ext_image_capture_source_v1_create_resource(&screenshot->window_source, client, id);
}

static void destroy_manager_resource(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct ext_foreign_toplevel_image_capture_source_manager_v1_interface toplevel_manager_ops = {
    .create_source = create_window_source,
    .destroy = destroy_manager_resource,
};

static void bind_toplevel_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct kwin_screenshot *screenshot = data;
    if (client != screenshot->client) {
        wl_client_post_implementation_error(client, "Window capture is only for the screenshot helper");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client,
        &ext_foreign_toplevel_image_capture_source_manager_v1_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &toplevel_manager_ops, screenshot, NULL);
}

// Plans the picture from what the window's surfaces cover and gets its capture source ready.
static bool prepare_window(struct kwin_screenshot *screenshot, struct shot_request *request,
        const struct kwin_screenshot_window *window) {
    struct extents extents = {0};
    wlr_surface_for_each_surface(window->surface, add_surface_extent, &extents);
    if (!extents.any) return false;
    const int width = extents.x2 - extents.x1, height = extents.y2 - extents.y1;
    // With the shadow (KWin's default) the picture is everything the client draws. Without it, only the window's
    // own geometry.
    int area_x = extents.x1, area_y = extents.y1, area_width = width, area_height = height;
    if (!request->options.shadow && window->xdg && window->xdg->geometry.width > 0
            && window->xdg->geometry.height > 0) {
        area_x = window->xdg->geometry.x;
        area_y = window->xdg->geometry.y;
        area_width = window->xdg->geometry.width;
        area_height = window->xdg->geometry.height;
    }
    if (!shot_plan_window(area_width, area_height, window->scale, request->options.native, &request->plan)) {
        return false;
    }
    request->plan.sources[0].x = extents.x1 - area_x;
    request->plan.sources[0].y = extents.y1 - area_y;
    request->plan.sources[0].width = width;
    request->plan.sources[0].height = height;
    // The window is drawn at the scale of its screen, so the picture keeps its detail when native-resolution is on.
    const double scale = window->scale > 0 && window->scale <= 8 ? window->scale : 1.0;
    const double pixel_width = ceil(width * scale), pixel_height = ceil(height * scale);
    if (pixel_width > SHOT_MAX_SIDE || pixel_height > SHOT_MAX_SIDE) return false;
    wlr_ext_image_capture_source_v1_init(&screenshot->window_source, &window_source_ops);
    screenshot->window_source_live = true;
    screenshot->window_source.width = (uint32_t)pixel_width;
    screenshot->window_source.height = (uint32_t)pixel_height;
    screenshot->window_source.shm_formats = malloc(sizeof(uint32_t));
    if (!screenshot->window_source.shm_formats) return false;
    screenshot->window_source.shm_formats[0] = DRM_FORMAT_ARGB8888;
    screenshot->window_source.shm_formats_len = 1;
    screenshot->window_origin_x = extents.x1;
    screenshot->window_origin_y = extents.y1;
    screenshot->window_scale = scale;
    screenshot->window_frame_timer = wl_event_loop_add_timer(screenshot->loop, window_emit_frame, screenshot);
    if (!screenshot->window_frame_timer) return false;
    const struct wlr_ext_foreign_toplevel_handle_v1_state state = {
        .title = window->title ? window->title : "",
        .app_id = window->app_id ? window->app_id : "",
    };
    screenshot->handle = wlr_ext_foreign_toplevel_handle_v1_create(screenshot->toplevels, &state);
    return screenshot->handle != NULL;
}

static bool launch(struct kwin_screenshot *screenshot, struct shot_request *request) {
    char *argv[16 + SHOT_MAX_SOURCES * 6];
    char numbers[8 + SHOT_MAX_SOURCES * 4][32];
    size_t argc = 0, used = 0;
    argv[argc++] = (char *)screenshot->host.helper;
    argv[argc++] = "--raw";
    snprintf(numbers[used], 32, "%u", request->plan.width);
    argv[argc++] = numbers[used++];
    snprintf(numbers[used], 32, "%u", request->plan.height);
    argv[argc++] = numbers[used++];
    add_number(argv, &argc, numbers, &used, request->plan.scale);
    if (request->options.cursor) argv[argc++] = "--cursor";
    for (size_t i = 0; i < request->plan.source_count; i++) {
        const struct shot_source *source = &request->plan.sources[i];
        if (source->screen == SHOT_WINDOW) {
            argv[argc++] = "--toplevel";
        } else {
            argv[argc++] = "--output";
            argv[argc++] = request->source_names[i];
        }
        add_number(argv, &argc, numbers, &used, source->x);
        add_number(argv, &argc, numbers, &used, source->y);
        add_number(argv, &argc, numbers, &used, source->width);
        add_number(argv, &argc, numbers, &used, source->height);
    }
    argv[argc] = NULL;

    int sockets[2] = {-1, -1}, status[2] = {-1, -1};
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) < 0) return false;
    if (pipe2(status, O_CLOEXEC) < 0) {
        close(sockets[0]);
        close(sockets[1]);
        return false;
    }
    const int child_socket = high_fd(sockets[1]), child_status = high_fd(status[1]);
    const int child_image = fcntl(request->fd, F_DUPFD_CLOEXEC, 10);
    bool ok = child_socket >= 0 && child_status >= 0 && child_image >= 0;
    if (!ok) {
        close(sockets[0]);
    } else {
        screenshot->client = wl_client_create(screenshot->host.display, sockets[0]);
        if (!screenshot->client) {
            close(sockets[0]);
            ok = false;
        } else {
            screenshot->client_destroy.notify = client_destroyed;
            wl_client_add_destroy_listener(screenshot->client, &screenshot->client_destroy);
        }
    }
    int result = ok ? spawn_helper(&screenshot->pid, argv, child_socket, child_image, child_status) : EINVAL;
    if (child_socket >= 0) close(child_socket);
    if (child_status >= 0) close(child_status);
    if (child_image >= 0) close(child_image);
    if (result) {
        if (ok) wlr_log(WLR_ERROR, "Could not start the screenshot helper: %s", strerror(result));
        screenshot->pid = 0;
        close(status[0]);
        return false;
    }
    screenshot->status_fd = status[0];
    fcntl(screenshot->status_fd, F_SETFL, O_NONBLOCK);
    screenshot->status_source = wl_event_loop_add_fd(screenshot->loop, screenshot->status_fd, WL_EVENT_READABLE,
        status_readable, screenshot);
    screenshot->timeout = wl_event_loop_add_timer(screenshot->loop, run_timed_out, screenshot);
    if (!screenshot->status_source || !screenshot->timeout) return false;
    wl_event_source_timer_update(screenshot->timeout, RUN_TIMEOUT_MS);
    return true;
}

// Plans a window capture from the window as it is now (a screen capture is already planned) and starts the helper.
// False when the error reply has been sent; the caller then ends the run.
static bool begin_capture(struct kwin_screenshot *screenshot, struct shot_request *request) {
    if (request->plan.source_count == 0) {
        struct kwin_screenshot_window window = {0};
        if (!request->surface
                || !screenshot->host.window_for_surface(screenshot->host.data, request->surface, &window)) {
            reply_error(request, ERROR_INVALID_WINDOW, "The window is gone");
            return false;
        }
        if (!prepare_window(screenshot, request, &window)) {
            reply_error(request, ERROR_INVALID_WINDOW, "The window cannot be captured");
            return false;
        }
    }
    if (!launch(screenshot, request)) {
        reply_error(request, ERROR_CANCELLED, "The screenshot could not be started");
        return false;
    }
    return true;
}

static void pick_done(void *token, struct wlr_surface *window, const char *screen);

static void start_next(struct kwin_screenshot *screenshot) {
    while (!screenshot->running && screenshot->queue) {
        struct shot_request *request = screenshot->queue;
        screenshot->queue = request->next;
        screenshot->waiting--;
        request->next = NULL;
        screenshot->running = request;
        if (screenshot->host.locked(screenshot->host.data)) {
            reply_error(request, ERROR_CANCELLED, "The session is locked");
            stop_run(screenshot);
            continue;
        }
        if (request->interactive) {
            // Nothing is captured until the person picks: no helper, no capture global, no pixels.
            screenshot->picking = true;
            if (!screenshot->host.pick_begin || !screenshot->host.pick_begin(screenshot->host.data,
                    request->pick_kind, request->caller_exe, pick_done, screenshot)) {
                screenshot->picking = false;
                reply_error(request, ERROR_CANCELLED, "Nothing can be picked now");
                stop_run(screenshot);
                continue;
            }
            return; // pick_done carries on
        }
        if (!begin_capture(screenshot, request)) stop_run(screenshot);
    }
}

// Bus side.

static bool read_options(sd_bus_message *m, struct shot_options *options) {
    *options = (struct shot_options){.shadow = true};
    if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return false;
    for (;;) {
        int r = sd_bus_message_enter_container(m, 'e', "sv");
        if (r < 0) return false;
        if (r == 0) break;
        const char *key = NULL;
        if (sd_bus_message_read(m, "s", &key) < 0) return false;
        const char *contents = NULL;
        char type = 0;
        if (sd_bus_message_peek_type(m, &type, &contents) < 0) return false;
        if (contents && strcmp(contents, "b") == 0) {
            int value = 0;
            if (sd_bus_message_read(m, "v", "b", &value) < 0) return false;
            if (strcmp(key, "include-cursor") == 0) options->cursor = value;
            else if (strcmp(key, "include-decoration") == 0) options->decoration = value;
            else if (strcmp(key, "include-shadow") == 0) options->shadow = value;
            else if (strcmp(key, "native-resolution") == 0) options->native = value;
            // hide-caller-windows (version 5) and unknown keys are ignored, as KWin ignores unknown keys.
        } else if (sd_bus_message_skip(m, "v") < 0) {
            return false;
        }
        if (sd_bus_message_exit_container(m) < 0) return false;
    }
    return sd_bus_message_exit_container(m) >= 0;
}

static void log_refusal(struct kwin_screenshot *screenshot, const struct caller_identity *caller, const char *why) {
    const char *exe = caller && caller->exe[0] ? caller->exe : "an unknown program";
    for (size_t i = 0; i < screenshot->refused_count; i++) {
        if (strcmp(screenshot->refused[i], exe) == 0) return;
    }
    if (screenshot->refused_count < MAX_REFUSALS_LOGGED) {
        snprintf(screenshot->refused[screenshot->refused_count++], sizeof(screenshot->refused[0]), "%s", exe);
    }
    char who[320] = "unknown caller";
    if (caller) caller_identity_describe(caller, who, sizeof(who));
    wlr_log(WLR_INFO, "Screenshot refused for %s: %s", who, why);
}

// True when the caller may capture; otherwise the refusal has been sent.
static bool check_caller(struct kwin_screenshot *screenshot, sd_bus_message *m, struct caller_identity *out) {
    if (screenshot->host.locked(screenshot->host.data)) {
        sd_bus_reply_method_errorf(m, ERROR_NO_AUTHORIZED, "The session is locked");
        return false;
    }
    struct caller_identity local;
    struct caller_identity *caller = out ? out : &local;
    if (!caller_identity_from_message(m, caller)) {
        char why[96];
        snprintf(why, sizeof(why), "the bus could not say who asked (%s)", strerror(-caller_identity_last_error()));
        log_refusal(screenshot, NULL, why);
        sd_bus_reply_method_errorf(m, ERROR_NO_AUTHORIZED, "The caller could not be identified");
        return false;
    }
    if (!caller_identity_is_trustworthy(caller, (uint32_t)geteuid())) {
        log_refusal(screenshot, caller, "not a usable identity");
        sd_bus_reply_method_errorf(m, ERROR_NO_AUTHORIZED, "The caller could not be identified");
        return false;
    }
    char why[160] = "";
    const bool allowed = screenshot->host.caller_allowed
        ? screenshot->host.caller_allowed(screenshot->host.data, caller->exe, why, sizeof(why))
        : screenshot_policy_allows(screenshot_policy_system(), caller->exe, INTERFACE, why, sizeof(why));
    if (!allowed) {
        log_refusal(screenshot, caller, why);
        sd_bus_reply_method_errorf(m, ERROR_NO_AUTHORIZED, "This program may not take screenshots");
        return false;
    }
    return true;
}

static struct shot_request *new_request(struct kwin_screenshot *screenshot, sd_bus_message *m) {
    struct shot_request *request = calloc(1, sizeof(*request));
    if (!request) return NULL;
    request->owner = screenshot;
    request->message = sd_bus_message_ref(m);
    request->fd = -1;
    return request;
}

// Reads the options and the pipe, both at the end of every call. False when the error reply has been sent.
static bool read_options_and_pipe(sd_bus_message *m, struct shot_request *request) {
    if (!read_options(m, &request->options)) {
        sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a{sv} options");
        return false;
    }
    int fd = -1;
    if (sd_bus_message_read(m, "h", &fd) < 0 || fd < 0) {
        sd_bus_reply_method_errorf(m, ERROR_FILE_DESCRIPTOR, "No file descriptor was given");
        return false;
    }
    request->fd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
    if (request->fd < 0) {
        sd_bus_reply_method_errorf(m, ERROR_FILE_DESCRIPTOR, "The file descriptor cannot be used");
        return false;
    }
    return true;
}

static int enqueue(struct kwin_screenshot *screenshot, struct shot_request *request) {
    if (screenshot->waiting >= MAX_WAITING) {
        reply_error(request, ERROR_CANCELLED, "Too many screenshots are waiting");
        request_free(request);
        return 1;
    }
    struct shot_request **tail = &screenshot->queue;
    while (*tail) tail = &(*tail)->next;
    *tail = request;
    screenshot->waiting++;
    start_next(screenshot);
    return 1;
}

static size_t current_screens(struct kwin_screenshot *screenshot, struct shot_screen *screens) {
    return screenshot->host.screens(screenshot->host.data, screens, MAX_SCREENS);
}

static void name_sources(struct shot_request *request, const struct shot_screen *screens) {
    for (size_t i = 0; i < request->plan.source_count; i++) {
        const size_t index = request->plan.sources[i].screen;
        if (index != SHOT_WINDOW) {
            snprintf(request->source_names[i], NAME_MAX_LENGTH, "%s", screens[index].name ? screens[index].name : "");
        }
    }
}

static int fail_request(struct shot_request *request, const char *name, const char *text) {
    reply_error(request, name, text);
    request_free(request);
    return 1;
}

enum screen_kind { WORKSPACE, NAMED_SCREEN, ACTIVE_SCREEN, AREA };

static int capture_screens(sd_bus_message *m, struct kwin_screenshot *screenshot, enum screen_kind kind) {
    if (!check_caller(screenshot, m, NULL)) return 1;
    const char *name = NULL;
    int32_t x = 0, y = 0;
    uint32_t width = 0, height = 0;
    if (kind == NAMED_SCREEN && sd_bus_message_read(m, "s", &name) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a screen name");
    }
    if (kind == AREA && sd_bus_message_read(m, "iiuu", &x, &y, &width, &height) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected an area");
    }
    struct shot_request *request = new_request(screenshot, m);
    if (!request) return -ENOMEM;
    if (!read_options_and_pipe(m, request)) {
        request->replied = true;
        request_free(request);
        return 1;
    }
    struct shot_screen screens[MAX_SCREENS];
    const size_t count = current_screens(screenshot, screens);
    bool planned = false;
    switch (kind) {
    case WORKSPACE:
        planned = shot_plan_workspace(screens, count, request->options.native, &request->plan);
        if (!planned) return fail_request(request, ERROR_CANCELLED, "There is no screen to capture");
        break;
    case NAMED_SCREEN:
    case ACTIVE_SCREEN: {
        if (kind == ACTIVE_SCREEN) name = screenshot->host.active_screen(screenshot->host.data);
        const size_t index = shot_find_screen(screens, count, name);
        if (index == SIZE_MAX) return fail_request(request, ERROR_INVALID_SCREEN, "Invalid screen requested");
        planned = shot_plan_screen(screens, count, index, request->options.native, &request->plan);
        if (!planned) return fail_request(request, ERROR_INVALID_SCREEN, "Invalid screen requested");
        snprintf(request->screen, sizeof(request->screen), "%s", screens[index].name);
        break;
    }
    case AREA:
        if (width == 0 || height == 0 || width > SHOT_MAX_SIDE || height > SHOT_MAX_SIDE) {
            return fail_request(request, ERROR_INVALID_AREA, "Invalid area requested");
        }
        planned = shot_plan_area(screens, count, (struct shot_rect){x, y, (int)width, (int)height},
            request->options.native, &request->plan);
        if (!planned) return fail_request(request, ERROR_INVALID_AREA, "Invalid area requested");
        break;
    }
    name_sources(request, screens);
    return enqueue(screenshot, request);
}

static int method_workspace(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return capture_screens(m, userdata, WORKSPACE);
}

static int method_screen(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return capture_screens(m, userdata, NAMED_SCREEN);
}

static int method_active_screen(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return capture_screens(m, userdata, ACTIVE_SCREEN);
}

static int method_area(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return capture_screens(m, userdata, AREA);
}

static int capture_window(sd_bus_message *m, struct kwin_screenshot *screenshot, bool active) {
    if (!check_caller(screenshot, m, NULL)) return 1;
    const char *handle = NULL;
    if (!active && sd_bus_message_read(m, "s", &handle) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a window handle");
    }
    struct shot_request *request = new_request(screenshot, m);
    if (!request) return -ENOMEM;
    if (!read_options_and_pipe(m, request)) {
        request->replied = true;
        request_free(request);
        return 1;
    }
    struct kwin_screenshot_window window = {0};
    if (active) {
        if (!screenshot->host.active_window(screenshot->host.data, &window) || !window.surface) {
            return fail_request(request, ERROR_NO_ACTIVE_WINDOW, "No active window");
        }
    } else {
        struct wlr_surface *surface = surface_for_window_id(screenshot, handle);
        if (!surface || !screenshot->host.window_for_surface(screenshot->host.data, surface, &window)) {
            return fail_request(request, ERROR_INVALID_WINDOW, "Invalid window requested");
        }
    }
    // The plan is made when the capture starts, from the window as it is then.
    watch_surface(request, window.surface);
    return enqueue(screenshot, request);
}

static int method_window(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return capture_window(m, userdata, false);
}

static int method_active_window(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return capture_window(m, userdata, true);
}

// The caller left the bus: nobody is waiting for the picture, so the request goes, pick and helper included.
static int caller_left(sd_bus_track *track, void *userdata) {
    (void)track;
    struct shot_request *request = userdata;
    if (!request) return 0;
    struct kwin_screenshot *screenshot = request->owner;
    request->replied = true; // there is no one to answer
    if (screenshot->running == request) {
        finish_run(screenshot);
        return 0;
    }
    for (struct shot_request **link = &screenshot->queue; *link; link = &(*link)->next) {
        if (*link == request) {
            *link = request->next;
            screenshot->waiting--;
            request_free(request);
            break;
        }
    }
    return 0;
}

// The pick ended: a window, a screen, or neither (cancelled). The capture is planned now, from what was picked.
static void pick_done(void *token, struct wlr_surface *window, const char *screen) {
    struct kwin_screenshot *screenshot = token;
    struct shot_request *request = screenshot->running;
    if (!screenshot->picking || !request || !request->interactive) return;
    screenshot->picking = false;
    if (screenshot->host.locked(screenshot->host.data)) {
        reply_error(request, ERROR_CANCELLED, "The session is locked");
        finish_run(screenshot);
        return;
    }
    if (window) {
        struct kwin_screenshot_window info = {0};
        if (!screenshot->host.window_for_surface(screenshot->host.data, window, &info) || !info.surface) {
            reply_error(request, ERROR_INVALID_WINDOW, "The window is gone");
            finish_run(screenshot);
            return;
        }
        watch_surface(request, info.surface);
        request->plan.source_count = 0;
    } else if (screen) {
        struct shot_screen screens[MAX_SCREENS];
        const size_t count = current_screens(screenshot, screens);
        const size_t index = shot_find_screen(screens, count, screen);
        if (index == SIZE_MAX
                || !shot_plan_screen(screens, count, index, request->options.native, &request->plan)) {
            reply_error(request, ERROR_INVALID_SCREEN, "The screen is gone");
            finish_run(screenshot);
            return;
        }
        snprintf(request->screen, sizeof(request->screen), "%s", screens[index].name);
        name_sources(request, screens);
    } else {
        reply_error(request, ERROR_CANCELLED, "The screenshot was cancelled");
        finish_run(screenshot);
        return;
    }
    if (!begin_capture(screenshot, request)) finish_run(screenshot);
}

static int method_interactive(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_screenshot *screenshot = userdata;
    struct caller_identity caller;
    if (!check_caller(screenshot, m, &caller)) return 1;
    uint32_t kind = 0;
    if (sd_bus_message_read(m, "u", &kind) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a kind");
    }
    struct shot_request *request = new_request(screenshot, m);
    if (!request) return -ENOMEM;
    if (!read_options_and_pipe(m, request)) {
        request->replied = true;
        request_free(request);
        return 1;
    }
    if (kind != SHOT_PICK_WINDOW && kind != SHOT_PICK_SCREEN) {
        return fail_request(request, SD_BUS_ERROR_INVALID_ARGS, "The kind is 0 (window) or 1 (screen)");
    }
    if (!screenshot->host.pick_begin) {
        return fail_request(request, ERROR_CANCELLED, "Interactive selection is not available");
    }
    request->interactive = true;
    request->pick_kind = (enum shot_pick_kind)kind;
    snprintf(request->caller_exe, sizeof(request->caller_exe), "%s", caller.exe);
    // On a bus (not a direct peer connection in the tests) the caller is followed, so its leaving ends the pick.
    if (sd_bus_message_get_sender(m)
            && (sd_bus_track_new(screenshot->bus, &request->caller, caller_left, request) < 0
                || sd_bus_track_add_sender(request->caller, m) < 0)) {
        return fail_request(request, ERROR_CANCELLED, "The caller cannot be followed");
    }
    return enqueue(screenshot, request);
}

static int property_version(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)userdata; (void)error;
    return sd_bus_message_append(reply, "u", VERSION);
}

static const sd_bus_vtable screenshot_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("Version", "u", property_version, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_METHOD("CaptureWindow", "sa{sv}h", "a{sv}", method_window, 0),
    SD_BUS_METHOD("CaptureActiveWindow", "a{sv}h", "a{sv}", method_active_window, 0),
    SD_BUS_METHOD("CaptureArea", "iiuua{sv}h", "a{sv}", method_area, 0),
    SD_BUS_METHOD("CaptureScreen", "sa{sv}h", "a{sv}", method_screen, 0),
    SD_BUS_METHOD("CaptureActiveScreen", "a{sv}h", "a{sv}", method_active_screen, 0),
    SD_BUS_METHOD("CaptureInteractive", "ua{sv}h", "a{sv}", method_interactive, 0),
    SD_BUS_METHOD("CaptureWorkspace", "a{sv}h", "a{sv}", method_workspace, 0),
    SD_BUS_VTABLE_END,
};

static int bus_ready(int fd, uint32_t mask, void *data) {
    (void)fd;
    (void)mask;
    struct kwin_screenshot *screenshot = data;
    while (sd_event_run(screenshot->event, 0) > 0) {
    }
    return 0;
}

bool kwin_screenshot_filter_global(const struct kwin_screenshot *screenshot, const struct wl_client *client,
        const struct wl_global *global, bool *visible) {
    if (!screenshot) return false;
    const bool ours = (screenshot->output_sources && global == screenshot->output_sources->global)
        || (screenshot->copy && global == screenshot->copy->global)
        || (screenshot->toplevels && global == screenshot->toplevels->global)
        || (screenshot->toplevel_sources && global == screenshot->toplevel_sources);
    const bool helper = screenshot->client && client == screenshot->client;
    if (!ours && !helper) return false;
    const bool unlocked = !screenshot->host.locked(screenshot->host.data);
    if (helper) {
        const struct wl_interface *interface = wl_global_get_interface(global);
        *visible = unlocked && (ours || strcmp(interface->name, "wl_output") == 0
            || strcmp(interface->name, "wl_shm") == 0);
    } else {
        *visible = false;
    }
    return true;
}

static struct kwin_screenshot *create(const struct kwin_screenshot_host *host, sd_bus *bus) {
    if (!host || !host->display || !host->renderer || !host->helper || host->helper[0] != '/'
            || !host->locked || !host->screens || !host->active_screen || !host->active_window
            || !host->window_for_surface) {
        return NULL;
    }
    if (access(host->helper, X_OK) != 0) {
        wlr_log(WLR_INFO, "No screenshot helper at %s; " SERVICE " is not offered", host->helper);
        return NULL;
    }
    struct kwin_screenshot *screenshot = calloc(1, sizeof(*screenshot));
    if (!screenshot) return NULL;
    screenshot->host = *host;
    screenshot->loop = wl_display_get_event_loop(host->display);
    screenshot->status_fd = -1;
    screenshot->output_sources = wlr_ext_output_image_capture_source_manager_v1_create(host->display, 1);
    screenshot->copy = wlr_ext_image_copy_capture_manager_v1_create(host->display, 1);
    screenshot->toplevels = wlr_ext_foreign_toplevel_list_v1_create(host->display, 1);
    screenshot->toplevel_sources = wl_global_create(host->display,
        &ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1, screenshot, bind_toplevel_manager);
    if (!screenshot->output_sources || !screenshot->copy || !screenshot->toplevels || !screenshot->toplevel_sources) {
        wlr_log(WLR_ERROR, "Could not create the screenshot capture globals");
        free(screenshot);
        return NULL;
    }

    int r = 0;
    if (bus) {
        screenshot->bus = sd_bus_ref(bus);
    } else {
        r = sd_bus_open_user(&screenshot->bus);
        screenshot->own_bus = r >= 0;
    }
    if (r < 0 || sd_event_new(&screenshot->event) < 0 || sd_bus_attach_event(screenshot->bus, screenshot->event, 0) < 0
            || sd_bus_add_object_vtable(screenshot->bus, &screenshot->slot, PATH, INTERFACE, screenshot_vtable,
                screenshot) < 0) {
        wlr_log(WLR_INFO, "No session bus for " SERVICE);
        kwin_screenshot_destroy(screenshot);
        return NULL;
    }
    r = bus ? 0 : sd_bus_request_name(screenshot->bus, SERVICE, 0);
    if (r < 0) {
        wlr_log(WLR_INFO, "Not serving " SERVICE " (%s); another process may own it", strerror(-r));
        kwin_screenshot_destroy(screenshot);
        return NULL;
    }
    screenshot->bus_source = wl_event_loop_add_fd(screenshot->loop, sd_event_get_fd(screenshot->event),
        WL_EVENT_READABLE, bus_ready, screenshot);
    if (!screenshot->bus_source) {
        kwin_screenshot_destroy(screenshot);
        return NULL;
    }
    bus_ready(-1, 0, screenshot);
    wlr_log(WLR_INFO, "Serving " SERVICE " for programs that system desktop files allow");
    return screenshot;
}

struct kwin_screenshot *kwin_screenshot_create(const struct kwin_screenshot_host *host) {
    return create(host, NULL);
}

struct kwin_screenshot *kwin_screenshot_create_on_bus(const struct kwin_screenshot_host *host, void *sd_bus_handle) {
    return sd_bus_handle ? create(host, sd_bus_handle) : NULL;
}

void kwin_screenshot_destroy(struct kwin_screenshot *screenshot) {
    if (!screenshot) return;
    stop_run(screenshot);
    while (screenshot->queue) {
        struct shot_request *request = screenshot->queue;
        screenshot->queue = request->next;
        request_free(request);
    }
    for (size_t i = 0; i < MAX_WINDOW_IDS; i++) {
        if (screenshot->ids[i].surface) window_id_destroyed(&screenshot->ids[i].destroy, NULL);
    }
    // The manager global's user data is this struct; remove it so no late bind reaches freed memory.
    if (screenshot->toplevel_sources) wl_global_destroy(screenshot->toplevel_sources);
    if (screenshot->bus_source) wl_event_source_remove(screenshot->bus_source);
    sd_bus_slot_unref(screenshot->slot);
    if (screenshot->bus) {
        sd_bus_detach_event(screenshot->bus);
        if (screenshot->own_bus) {
            sd_bus_flush_close_unref(screenshot->bus);
        } else {
            sd_bus_unref(screenshot->bus);
        }
    }
    sd_event_unref(screenshot->event);
    // The capture globals belong to the display and go with it.
    free(screenshot);
}

#else // !MYTOP_HAVE_LOGIND

struct kwin_screenshot *kwin_screenshot_create(const struct kwin_screenshot_host *host) {
    (void)host;
    return NULL;
}

struct kwin_screenshot *kwin_screenshot_create_on_bus(const struct kwin_screenshot_host *host, void *sd_bus_handle) {
    (void)host;
    (void)sd_bus_handle;
    return NULL;
}

void kwin_screenshot_destroy(struct kwin_screenshot *screenshot) {
    (void)screenshot;
}

bool kwin_screenshot_filter_global(const struct kwin_screenshot *screenshot, const struct wl_client *client,
        const struct wl_global *global, bool *visible) {
    (void)screenshot; (void)client; (void)global; (void)visible;
    return false;
}

#endif
