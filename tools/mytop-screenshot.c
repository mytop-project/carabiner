// mytop-screenshot OUTPUT FILE
//
// Saves one picture of a display as a PNG. Carabiner starts it when the Print
// key is pressed and hands it a private Wayland connection (WAYLAND_SOCKET)
// that sees the capture protocols; no other client can use them. The picture
// comes from ext-image-copy-capture, so it shows what is on the screen,
// including layer surfaces and the cursor-less desktop.

#define _GNU_SOURCE
#include <cairo.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"

struct output_entry {
    struct wl_output *output;
    char *name;
    struct output_entry *next;
};

static struct {
    struct wl_shm *shm;
    struct ext_output_image_capture_source_manager_v1 *source_manager;
    struct ext_image_copy_capture_manager_v1 *copy_manager;
    struct output_entry *outputs;
    uint32_t width, height;
    bool have_xrgb, have_argb, session_done, frame_ready, frame_failed;
    uint32_t transform;
} state;

static void output_geometry(void *d, struct wl_output *o, int32_t x, int32_t y, int32_t pw, int32_t ph, int32_t sp,
        const char *make, const char *model, int32_t t) {
    (void)d; (void)o; (void)x; (void)y; (void)pw; (void)ph; (void)sp; (void)make; (void)model; (void)t;
}
static void output_mode(void *d, struct wl_output *o, uint32_t f, int32_t w, int32_t h, int32_t r) {
    (void)d; (void)o; (void)f; (void)w; (void)h; (void)r;
}
static void output_done(void *d, struct wl_output *o) { (void)d; (void)o; }
static void output_scale(void *d, struct wl_output *o, int32_t s) { (void)d; (void)o; (void)s; }
static void output_name(void *data, struct wl_output *o, const char *name) {
    (void)o;
    struct output_entry *entry = data;
    free(entry->name);
    entry->name = strdup(name);
}
static void output_description(void *d, struct wl_output *o, const char *s) { (void)d; (void)o; (void)s; }

static const struct wl_output_listener output_listener = {
    .geometry = output_geometry, .mode = output_mode, .done = output_done, .scale = output_scale,
    .name = output_name, .description = output_description,
};

static void registry_global(void *data, struct wl_registry *registry, uint32_t name, const char *interface,
        uint32_t version) {
    (void)data;
    if (!strcmp(interface, wl_shm_interface.name)) {
        state.shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    } else if (!strcmp(interface, ext_output_image_capture_source_manager_v1_interface.name)) {
        state.source_manager = wl_registry_bind(registry, name,
            &ext_output_image_capture_source_manager_v1_interface, 1);
    } else if (!strcmp(interface, ext_image_copy_capture_manager_v1_interface.name)) {
        state.copy_manager = wl_registry_bind(registry, name, &ext_image_copy_capture_manager_v1_interface, 1);
    } else if (!strcmp(interface, wl_output_interface.name) && version >= 4) {
        struct output_entry *entry = calloc(1, sizeof(*entry));
        if (!entry) return;
        entry->output = wl_registry_bind(registry, name, &wl_output_interface, 4);
        wl_output_add_listener(entry->output, &output_listener, entry);
        entry->next = state.outputs;
        state.outputs = entry;
    }
}
static void registry_remove(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }
static const struct wl_registry_listener registry_listener = {registry_global, registry_remove};

static void session_buffer_size(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t w, uint32_t h) {
    (void)d; (void)s;
    state.width = w;
    state.height = h;
}
static void session_shm_format(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t format) {
    (void)d; (void)s;
    if (format == WL_SHM_FORMAT_XRGB8888) state.have_xrgb = true;
    if (format == WL_SHM_FORMAT_ARGB8888) state.have_argb = true;
}
static void session_dmabuf_device(void *d, struct ext_image_copy_capture_session_v1 *s, struct wl_array *dev) {
    (void)d; (void)s; (void)dev;
}
static void session_dmabuf_format(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t f,
        struct wl_array *m) {
    (void)d; (void)s; (void)f; (void)m;
}
static void session_done(void *d, struct ext_image_copy_capture_session_v1 *s) {
    (void)d; (void)s;
    state.session_done = true;
}
static void session_stopped(void *d, struct ext_image_copy_capture_session_v1 *s) {
    (void)d; (void)s;
    state.frame_failed = true;
}
static const struct ext_image_copy_capture_session_v1_listener session_listener = {
    .buffer_size = session_buffer_size, .shm_format = session_shm_format, .dmabuf_device = session_dmabuf_device,
    .dmabuf_format = session_dmabuf_format, .done = session_done, .stopped = session_stopped,
};

static void frame_transform(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t transform) {
    (void)d; (void)f;
    state.transform = transform;
}
static void frame_damage(void *d, struct ext_image_copy_capture_frame_v1 *f, int32_t x, int32_t y, int32_t w,
        int32_t h) {
    (void)d; (void)f; (void)x; (void)y; (void)w; (void)h;
}
static void frame_presentation_time(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t hi, uint32_t lo,
        uint32_t ns) {
    (void)d; (void)f; (void)hi; (void)lo; (void)ns;
}
static void frame_ready(void *d, struct ext_image_copy_capture_frame_v1 *f) {
    (void)d; (void)f;
    state.frame_ready = true;
}
static void frame_failed(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t reason) {
    (void)d; (void)f; (void)reason;
    state.frame_failed = true;
}
static const struct ext_image_copy_capture_frame_v1_listener frame_listener = {
    .transform = frame_transform, .damage = frame_damage, .presentation_time = frame_presentation_time,
    .ready = frame_ready, .failed = frame_failed,
};

// Writes `source` to `path`, turned by the output transform (wl_output_transform).
static bool write_png(cairo_surface_t *source, uint32_t transform, const char *path) {
    const int w = cairo_image_surface_get_width(source), h = cairo_image_surface_get_height(source);
    const bool turned = (transform & 1u) != 0;   // 90 and 270, with or without a flip
    const int out_w = turned ? h : w, out_h = turned ? w : h;
    cairo_surface_t *target = cairo_image_surface_create(CAIRO_FORMAT_RGB24, out_w, out_h);
    cairo_t *cr = cairo_create(target);
    // The compositor reports how the frame must be transformed to look upright.
    switch (transform & 3u) {
    case 1: cairo_translate(cr, out_w, 0); cairo_rotate(cr, 3.14159265358979 / 2); break;
    case 2: cairo_translate(cr, out_w, out_h); cairo_rotate(cr, 3.14159265358979); break;
    case 3: cairo_translate(cr, 0, out_h); cairo_rotate(cr, 3.14159265358979 * 1.5); break;
    default: break;
    }
    cairo_set_source_surface(cr, source, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    const bool ok = cairo_surface_write_to_png(target, path) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(target);
    return ok;
}

static void notify(const char *summary, const char *body) {
    // Best effort, through the notification service when there is one.
    pid_t pid = fork();
    if (pid == 0) {
        execlp("notify-send", "notify-send", "-a", "Screenshot", "-i", "camera-photo", summary, body, (char *)NULL);
        _exit(127);
    }
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Usage: mytop-screenshot OUTPUT FILE\n");
        return 2;
    }
    alarm(8);   // a stuck capture ends instead of waiting forever
    struct wl_display *display = wl_display_connect(NULL);
    if (!display) {
        fprintf(stderr, "Cannot connect to the compositor\n");
        return 1;
    }
    struct wl_registry *registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &registry_listener, NULL);
    wl_display_roundtrip(display);
    wl_display_roundtrip(display);
    if (!state.shm || !state.source_manager || !state.copy_manager) {
        fprintf(stderr, "The compositor does not offer screen capture to this client\n");
        return 1;
    }
    struct output_entry *chosen = state.outputs;
    for (struct output_entry *e = state.outputs; e; e = e->next) {
        if (e->name && !strcmp(e->name, argv[1])) {
            chosen = e;
            break;
        }
    }
    if (!chosen) {
        fprintf(stderr, "No display to capture\n");
        return 1;
    }
    struct ext_image_capture_source_v1 *source =
        ext_output_image_capture_source_manager_v1_create_source(state.source_manager, chosen->output);
    struct ext_image_copy_capture_session_v1 *session =
        ext_image_copy_capture_manager_v1_create_session(state.copy_manager, source, 0);
    ext_image_copy_capture_session_v1_add_listener(session, &session_listener, NULL);
    while (!state.session_done && !state.frame_failed && wl_display_dispatch(display) >= 0) {
    }
    if (state.frame_failed || state.width == 0 || state.height == 0 || (!state.have_xrgb && !state.have_argb)) {
        fprintf(stderr, "The display cannot be captured\n");
        return 1;
    }
    const uint32_t format = state.have_xrgb ? WL_SHM_FORMAT_XRGB8888 : WL_SHM_FORMAT_ARGB8888;
    const int stride = (int)state.width * 4;
    const size_t size = (size_t)stride * state.height;
    int fd = memfd_create("mytop-screenshot", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, (off_t)size) < 0) {
        perror("shared memory");
        return 1;
    }
    uint8_t *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        perror("mmap");
        return 1;
    }
    struct wl_shm_pool *pool = wl_shm_create_pool(state.shm, fd, (int)size);
    struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, (int)state.width, (int)state.height, stride, format);
    struct ext_image_copy_capture_frame_v1 *frame = ext_image_copy_capture_session_v1_create_frame(session);
    ext_image_copy_capture_frame_v1_add_listener(frame, &frame_listener, NULL);
    ext_image_copy_capture_frame_v1_attach_buffer(frame, buffer);
    ext_image_copy_capture_frame_v1_damage_buffer(frame, 0, 0, (int)state.width, (int)state.height);
    ext_image_copy_capture_frame_v1_capture(frame);
    while (!state.frame_ready && !state.frame_failed && wl_display_dispatch(display) >= 0) {
    }
    if (!state.frame_ready) {
        fprintf(stderr, "The capture failed\n");
        return 1;
    }
    cairo_surface_t *image = cairo_image_surface_create_for_data(data,
        format == WL_SHM_FORMAT_ARGB8888 ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24,
        (int)state.width, (int)state.height, stride);
    const bool saved = write_png(image, state.transform, argv[2]);
    cairo_surface_destroy(image);
    if (!saved) {
        fprintf(stderr, "Could not write %s\n", argv[2]);
        notify("Screenshot failed", "The picture could not be saved.");
        return 1;
    }
    notify("Screenshot saved", argv[2]);
    return 0;
}
