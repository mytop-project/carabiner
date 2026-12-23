// mytop-screenshot OUTPUT FILE
// mytop-screenshot --raw WIDTH HEIGHT SCALE [--cursor] SOURCE...
//     SOURCE: --output NAME X Y W H | --toplevel X Y W H
//
// The first form saves one picture of a display as a PNG: Carabiner starts it when the Print key is pressed.
//
// The second form is for KDE tools' screenshot service (org.kde.KWin.ScreenShot2, kwin_screenshot.c). It draws a
// picture of WIDTH x HEIGHT pixels at SCALE pixels per logical unit, placing each source at its logical rectangle
// (relative to the picture's top left), and writes it as premultiplied ARGB32 rows (QImage format 6) to fd 4. Before
// writing it reports "ok WIDTH HEIGHT STRIDE 6" on fd 5, so the compositor can answer the caller first; on any
// failure fd 5 is closed without a report. A --toplevel source is the one window in the compositor's private
// toplevel list.
//
// Either way Carabiner hands this program a private Wayland connection (WAYLAND_SOCKET) that alone sees the capture
// protocols; no other client can use them. The pictures come from ext-image-copy-capture, so they show what the
// compositor draws.

#define _GNU_SOURCE
#include <cairo.h>
#include <errno.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

#include "ext-foreign-toplevel-list-v1-client-protocol.h"
#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"

#define IMAGE_FD 4
#define STATUS_FD 5
#define QIMAGE_ARGB32_PREMULTIPLIED 6
#define MAX_SIDE 16384

struct output_entry {
    struct wl_output *output;
    char *name;
    struct output_entry *next;
};

static struct {
    struct wl_display *display;
    struct wl_shm *shm;
    struct ext_output_image_capture_source_manager_v1 *source_manager;
    struct ext_foreign_toplevel_image_capture_source_manager_v1 *toplevel_source_manager;
    struct ext_foreign_toplevel_list_v1 *toplevel_list;
    struct ext_image_copy_capture_manager_v1 *copy_manager;
    struct output_entry *outputs;
    struct ext_foreign_toplevel_handle_v1 *toplevel;
    unsigned toplevel_count;
} state;

// One capture at a time.
static struct {
    uint32_t width, height, transform;
    bool have_xrgb, have_argb, session_done, frame_ready, frame_failed;
} capture;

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

static void toplevel_closed(void *d, struct ext_foreign_toplevel_handle_v1 *h) { (void)d; (void)h; }
static void toplevel_done(void *d, struct ext_foreign_toplevel_handle_v1 *h) { (void)d; (void)h; }
static void toplevel_title(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *t) {
    (void)d; (void)h; (void)t;
}
static void toplevel_app_id(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *a) {
    (void)d; (void)h; (void)a;
}
static void toplevel_identifier(void *d, struct ext_foreign_toplevel_handle_v1 *h, const char *i) {
    (void)d; (void)h; (void)i;
}
static const struct ext_foreign_toplevel_handle_v1_listener toplevel_listener = {
    .closed = toplevel_closed, .done = toplevel_done, .title = toplevel_title, .app_id = toplevel_app_id,
    .identifier = toplevel_identifier,
};

static void list_toplevel(void *d, struct ext_foreign_toplevel_list_v1 *l, struct ext_foreign_toplevel_handle_v1 *h) {
    (void)d; (void)l;
    ext_foreign_toplevel_handle_v1_add_listener(h, &toplevel_listener, NULL);
    state.toplevel = h;
    state.toplevel_count++;
}
static void list_finished(void *d, struct ext_foreign_toplevel_list_v1 *l) { (void)d; (void)l; }
static const struct ext_foreign_toplevel_list_v1_listener list_listener = {
    .toplevel = list_toplevel, .finished = list_finished,
};

static void registry_global(void *data, struct wl_registry *registry, uint32_t name, const char *interface,
        uint32_t version) {
    (void)data;
    if (!strcmp(interface, wl_shm_interface.name)) {
        state.shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    } else if (!strcmp(interface, ext_output_image_capture_source_manager_v1_interface.name)) {
        state.source_manager = wl_registry_bind(registry, name,
            &ext_output_image_capture_source_manager_v1_interface, 1);
    } else if (!strcmp(interface, ext_foreign_toplevel_image_capture_source_manager_v1_interface.name)) {
        state.toplevel_source_manager = wl_registry_bind(registry, name,
            &ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1);
    } else if (!strcmp(interface, ext_foreign_toplevel_list_v1_interface.name)) {
        state.toplevel_list = wl_registry_bind(registry, name, &ext_foreign_toplevel_list_v1_interface, 1);
        ext_foreign_toplevel_list_v1_add_listener(state.toplevel_list, &list_listener, NULL);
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
    capture.width = w;
    capture.height = h;
}
static void session_shm_format(void *d, struct ext_image_copy_capture_session_v1 *s, uint32_t format) {
    (void)d; (void)s;
    if (format == WL_SHM_FORMAT_XRGB8888) capture.have_xrgb = true;
    if (format == WL_SHM_FORMAT_ARGB8888) capture.have_argb = true;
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
    capture.session_done = true;
}
static void session_stopped(void *d, struct ext_image_copy_capture_session_v1 *s) {
    (void)d; (void)s;
    capture.frame_failed = true;
}
static const struct ext_image_copy_capture_session_v1_listener session_listener = {
    .buffer_size = session_buffer_size, .shm_format = session_shm_format, .dmabuf_device = session_dmabuf_device,
    .dmabuf_format = session_dmabuf_format, .done = session_done, .stopped = session_stopped,
};

static void frame_transform(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t transform) {
    (void)d; (void)f;
    capture.transform = transform;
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
    capture.frame_ready = true;
}
static void frame_failed(void *d, struct ext_image_copy_capture_frame_v1 *f, uint32_t reason) {
    (void)d; (void)f; (void)reason;
    capture.frame_failed = true;
}
static const struct ext_image_copy_capture_frame_v1_listener frame_listener = {
    .transform = frame_transform, .damage = frame_damage, .presentation_time = frame_presentation_time,
    .ready = frame_ready, .failed = frame_failed,
};

// Returns `source` turned by the output transform (wl_output_transform) so it looks upright. Flips are not drawn.
static cairo_surface_t *upright(cairo_surface_t *source, uint32_t transform, cairo_format_t format) {
    const int w = cairo_image_surface_get_width(source), h = cairo_image_surface_get_height(source);
    const bool turned = (transform & 1u) != 0;   // 90 and 270, with or without a flip
    const int out_w = turned ? h : w, out_h = turned ? w : h;
    cairo_surface_t *target = cairo_image_surface_create(format, out_w, out_h);
    if (cairo_surface_status(target) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(target);
        return NULL;
    }
    cairo_t *cr = cairo_create(target);
    // The compositor reports how the frame must be transformed to look upright.
    switch (transform & 3u) {
    case 1: cairo_translate(cr, out_w, 0); cairo_rotate(cr, 3.14159265358979 / 2); break;
    case 2: cairo_translate(cr, out_w, out_h); cairo_rotate(cr, 3.14159265358979); break;
    case 3: cairo_translate(cr, 0, out_h); cairo_rotate(cr, 3.14159265358979 * 1.5); break;
    default: break;
    }
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_surface(cr, source, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    return target;
}

// Captures one source and returns it upright, or NULL. ARGB frames keep their alpha (windows with shadows); the
// display's frames are opaque.
static cairo_surface_t *capture_source(struct ext_image_capture_source_v1 *source, bool cursor) {
    memset(&capture, 0, sizeof(capture));
    struct ext_image_copy_capture_session_v1 *session = ext_image_copy_capture_manager_v1_create_session(
        state.copy_manager, source, cursor ? EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS : 0);
    ext_image_copy_capture_session_v1_add_listener(session, &session_listener, NULL);
    while (!capture.session_done && !capture.frame_failed && wl_display_dispatch(state.display) >= 0) {
    }
    if (capture.frame_failed || capture.width == 0 || capture.height == 0 || capture.width > MAX_SIDE
            || capture.height > MAX_SIDE || (!capture.have_xrgb && !capture.have_argb)) {
        ext_image_copy_capture_session_v1_destroy(session);
        return NULL;
    }
    const bool argb = capture.have_argb;
    const uint32_t format = argb ? WL_SHM_FORMAT_ARGB8888 : WL_SHM_FORMAT_XRGB8888;
    const int stride = (int)capture.width * 4;
    const size_t size = (size_t)stride * capture.height;
    int fd = memfd_create("mytop-screenshot", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, (off_t)size) < 0) {
        if (fd >= 0) close(fd);
        ext_image_copy_capture_session_v1_destroy(session);
        return NULL;
    }
    uint8_t *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        close(fd);
        ext_image_copy_capture_session_v1_destroy(session);
        return NULL;
    }
    struct wl_shm_pool *pool = wl_shm_create_pool(state.shm, fd, (int)size);
    struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, (int)capture.width, (int)capture.height, stride,
        format);
    struct ext_image_copy_capture_frame_v1 *frame = ext_image_copy_capture_session_v1_create_frame(session);
    ext_image_copy_capture_frame_v1_add_listener(frame, &frame_listener, NULL);
    ext_image_copy_capture_frame_v1_attach_buffer(frame, buffer);
    ext_image_copy_capture_frame_v1_damage_buffer(frame, 0, 0, (int)capture.width, (int)capture.height);
    ext_image_copy_capture_frame_v1_capture(frame);
    while (!capture.frame_ready && !capture.frame_failed && wl_display_dispatch(state.display) >= 0) {
    }
    cairo_surface_t *result = NULL;
    if (capture.frame_ready) {
        cairo_surface_t *image = cairo_image_surface_create_for_data(data,
            argb ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24, (int)capture.width, (int)capture.height, stride);
        result = upright(image, capture.transform, argb ? CAIRO_FORMAT_ARGB32 : CAIRO_FORMAT_RGB24);
        cairo_surface_destroy(image);
    }
    ext_image_copy_capture_frame_v1_destroy(frame);
    wl_buffer_destroy(buffer);
    wl_shm_pool_destroy(pool);
    ext_image_copy_capture_session_v1_destroy(session);
    munmap(data, size);
    close(fd);
    return result;
}

static struct output_entry *find_output(const char *name) {
    for (struct output_entry *e = state.outputs; e; e = e->next) {
        if (e->name && name && !strcmp(e->name, name)) return e;
    }
    return NULL;
}

static bool connect_compositor(void) {
    state.display = wl_display_connect(NULL);
    if (!state.display) {
        fprintf(stderr, "Cannot connect to the compositor\n");
        return false;
    }
    struct wl_registry *registry = wl_display_get_registry(state.display);
    wl_registry_add_listener(registry, &registry_listener, NULL);
    wl_display_roundtrip(state.display);
    wl_display_roundtrip(state.display);
    if (!state.shm || !state.copy_manager) {
        fprintf(stderr, "The compositor does not offer screen capture to this client\n");
        return false;
    }
    return true;
}

static void notify(const char *summary, const char *body) {
    // Best effort, through the notification service when there is one.
    pid_t pid = fork();
    if (pid == 0) {
        execlp("notify-send", "notify-send", "-a", "Screenshot", "-i", "camera-photo", summary, body, (char *)NULL);
        _exit(127);
    }
}

static int save_png(const char *output_name, const char *path) {
    if (!connect_compositor() || !state.source_manager) return 1;
    struct output_entry *chosen = find_output(output_name);
    if (!chosen) chosen = state.outputs;
    if (!chosen) {
        fprintf(stderr, "No display to capture\n");
        return 1;
    }
    struct ext_image_capture_source_v1 *source =
        ext_output_image_capture_source_manager_v1_create_source(state.source_manager, chosen->output);
    cairo_surface_t *image = capture_source(source, false);
    if (!image) {
        fprintf(stderr, "The display cannot be captured\n");
        return 1;
    }
    const bool saved = cairo_surface_write_to_png(image, path) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(image);
    if (!saved) {
        fprintf(stderr, "Could not write %s\n", path);
        notify("Screenshot failed", "The picture could not be saved.");
        return 1;
    }
    notify("Screenshot saved", path);
    return 0;
}

static bool parse_double(const char *text, double *out) {
    if (!text || !*text) return false;
    char *end = NULL;
    errno = 0;
    const double value = strtod(text, &end);
    if (errno || !end || *end || !isfinite(value) || fabs(value) > 1e6) return false;
    *out = value;
    return true;
}

static bool parse_size(const char *text, uint32_t *out) {
    double value = 0;
    if (!parse_double(text, &value) || value < 1 || value > MAX_SIDE || value != floor(value)) return false;
    *out = (uint32_t)value;
    return true;
}

static bool write_all(int fd, const uint8_t *data, size_t size) {
    while (size > 0) {
        const ssize_t n = write(fd, data, size);
        if (n > 0) {
            data += n;
            size -= (size_t)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && errno == EAGAIN) {
            // The caller's pipe may be non-blocking: wait until it reads.
            struct pollfd pfd = {.fd = fd, .events = POLLOUT};
            if (poll(&pfd, 1, -1) < 0 && errno != EINTR) return false;
        } else {
            return false;
        }
    }
    return true;
}

// Draws `image` into the canvas at the logical rectangle, scaled to fill it.
static void place(cairo_t *cr, cairo_surface_t *image, double scale, double x, double y, double w, double h) {
    const int iw = cairo_image_surface_get_width(image), ih = cairo_image_surface_get_height(image);
    if (iw <= 0 || ih <= 0 || w <= 0 || h <= 0) return;
    cairo_save(cr);
    cairo_translate(cr, x * scale, y * scale);
    cairo_scale(cr, w * scale / iw, h * scale / ih);
    cairo_set_source_surface(cr, image, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_rectangle(cr, 0, 0, iw, ih);
    cairo_fill(cr);
    cairo_restore(cr);
}

static int raw(int argc, char **argv) {
    // argv: --raw WIDTH HEIGHT SCALE [--cursor] SOURCE...
    signal(SIGPIPE, SIG_IGN);
    uint32_t width = 0, height = 0;
    double scale = 0;
    if (argc < 5 || !parse_size(argv[2], &width) || !parse_size(argv[3], &height) || !parse_double(argv[4], &scale)
            || scale <= 0 || scale > 8) {
        fprintf(stderr, "Usage: mytop-screenshot --raw WIDTH HEIGHT SCALE [--cursor] SOURCE...\n");
        return 2;
    }
    int next = 5;
    bool cursor = false;
    if (next < argc && !strcmp(argv[next], "--cursor")) {
        cursor = true;
        next++;
    }
    if (!connect_compositor()) return 1;
    cairo_surface_t *canvas = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)width, (int)height);
    if (cairo_surface_status(canvas) != CAIRO_STATUS_SUCCESS
            || cairo_image_surface_get_stride(canvas) != (int)width * 4) {
        fprintf(stderr, "Cannot make a %ux%u picture\n", width, height);
        return 1;
    }
    cairo_t *cr = cairo_create(canvas);
    unsigned placed = 0;
    while (next < argc) {
        const bool toplevel = !strcmp(argv[next], "--toplevel");
        const bool output = !strcmp(argv[next], "--output");
        const int values_at = next + (output ? 2 : 1);
        double x, y, w, h;
        if ((!toplevel && !output) || values_at + 4 > argc || !parse_double(argv[values_at], &x)
                || !parse_double(argv[values_at + 1], &y) || !parse_double(argv[values_at + 2], &w)
                || !parse_double(argv[values_at + 3], &h)) {
            fprintf(stderr, "Bad source near %s\n", argv[next]);
            return 2;
        }
        struct ext_image_capture_source_v1 *source = NULL;
        if (output) {
            struct output_entry *entry = find_output(argv[next + 1]);
            if (!entry || !state.source_manager) {
                fprintf(stderr, "No display named %s\n", argv[next + 1]);
                return 1;
            }
            source = ext_output_image_capture_source_manager_v1_create_source(state.source_manager, entry->output);
        } else {
            if (!state.toplevel_source_manager || state.toplevel_count != 1 || !state.toplevel) {
                fprintf(stderr, "The window to capture is not offered\n");
                return 1;
            }
            source = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(
                state.toplevel_source_manager, state.toplevel);
        }
        cairo_surface_t *image = capture_source(source, cursor);
        ext_image_capture_source_v1_destroy(source);
        if (!image) {
            fprintf(stderr, "A source could not be captured\n");
            return 1;
        }
        place(cr, image, scale, x, y, w, h);
        cairo_surface_destroy(image);
        placed++;
        next = values_at + 4;
    }
    cairo_destroy(cr);
    cairo_surface_flush(canvas);
    if (placed == 0) return 2;

    char report[96];
    const int length = snprintf(report, sizeof(report), "ok %u %u %u %d\n", width, height, width * 4,
        QIMAGE_ARGB32_PREMULTIPLIED);
    if (!write_all(STATUS_FD, (const uint8_t *)report, (size_t)length)) return 1;
    close(STATUS_FD);
    const bool written = write_all(IMAGE_FD, cairo_image_surface_get_data(canvas), (size_t)width * 4 * height);
    close(IMAGE_FD);
    cairo_surface_destroy(canvas);
    return written ? 0 : 1;
}

int main(int argc, char **argv) {
    alarm(14);   // a stuck capture ends instead of waiting forever; the compositor gives up at 15 s
    if (argc >= 2 && !strcmp(argv[1], "--raw")) {
        return raw(argc, argv);
    }
    if (argc != 3) {
        fprintf(stderr, "Usage: mytop-screenshot OUTPUT FILE\n");
        return 2;
    }
    return save_png(argv[1], argv[2]);
}
