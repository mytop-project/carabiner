// A small xdg-shell client for tests/run-window-rules.sh (tracker #1040, item 02): opens one toplevel with the app
// id given, shows a first buffer, and prints the size of the last configure the compositor sent after it mapped
// ("configured W H"). With a size given it then draws itself at that size instead, as a person resizing would leave
// it, before closing. Usage: window-rules-client APP_ID [WIDTH HEIGHT]
#define _GNU_SOURCE
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

#include "xdg-shell-client.h"

static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct xdg_wm_base *wm_base;
static int32_t pending_width, pending_height, last_width, last_height;
static uint32_t pending_serial;
static bool configured, closed;

static void global(void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
    (void)data;
    (void)version;
    if (strcmp(interface, wl_compositor_interface.name) == 0) {
        compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 4);
    } else if (strcmp(interface, wl_shm_interface.name) == 0) {
        shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    } else if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
        wm_base = wl_registry_bind(registry, name, &xdg_wm_base_interface, 1);
    }
}

static void global_remove(void *data, struct wl_registry *registry, uint32_t name) {
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener registry_listener = {global, global_remove};

static void ping(void *data, struct xdg_wm_base *base, uint32_t serial) {
    (void)data;
    xdg_wm_base_pong(base, serial);
}

static const struct xdg_wm_base_listener wm_base_listener = {ping};

static void surface_configure(void *data, struct xdg_surface *surface, uint32_t serial) {
    (void)data;
    (void)surface;
    pending_serial = serial;
    configured = true;
    if (pending_width > 0 && pending_height > 0) {
        last_width = pending_width;
        last_height = pending_height;
    }
}

static const struct xdg_surface_listener surface_listener = {surface_configure};

static void toplevel_configure(void *data, struct xdg_toplevel *toplevel, int32_t width, int32_t height,
        struct wl_array *states) {
    (void)data;
    (void)toplevel;
    (void)states;
    pending_width = width;
    pending_height = height;
}

static void toplevel_close(void *data, struct xdg_toplevel *toplevel) {
    (void)data;
    (void)toplevel;
    closed = true;
}

static const struct xdg_toplevel_listener toplevel_listener = {.configure = toplevel_configure,
    .close = toplevel_close};

static struct wl_buffer *make_buffer(int width, int height) {
    const int stride = width * 4;
    const size_t size = (size_t)stride * (size_t)height;
    const int fd = memfd_create("window-rules-client", MFD_CLOEXEC);
    if (fd < 0 || ftruncate(fd, (off_t)size) != 0) return NULL;
    uint32_t *pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (pixels == MAP_FAILED) return NULL;
    for (size_t i = 0; i < size / 4; i++) pixels[i] = 0xff3070c0u;
    munmap(pixels, size);
    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)size);
    struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    return buffer;
}

static void draw(struct wl_surface *surface, struct xdg_surface *xdg, int width, int height) {
    struct wl_buffer *buffer = make_buffer(width, height);
    if (!buffer) {
        fprintf(stderr, "could not make a %dx%d buffer\n", width, height);
        exit(1);
    }
    if (configured) {
        xdg_surface_ack_configure(xdg, pending_serial);
        configured = false;
    }
    xdg_surface_set_window_geometry(xdg, 0, 0, width, height);
    wl_surface_attach(surface, buffer, 0, 0);
    wl_surface_damage_buffer(surface, 0, 0, width, height);
    wl_surface_commit(surface);
}

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

// Dispatches for `ms`, acknowledging and answering every configure at the size it asks for (or the current one).
static void run_for(struct wl_display *display, struct wl_surface *surface, struct xdg_surface *xdg, uint64_t ms,
        int *width, int *height) {
    const uint64_t end = now_ms() + ms;
    while (now_ms() < end && !closed) {
        wl_display_flush(display);
        wl_display_roundtrip(display);
        if (configured) {
            if (pending_width > 0 && pending_height > 0) {
                *width = pending_width;
                *height = pending_height;
            }
            draw(surface, xdg, *width, *height);
        }
        usleep(20000);
    }
}

int main(int argc, char **argv) {
    if (argc != 2 && argc != 4) {
        fprintf(stderr, "usage: %s APP_ID [WIDTH HEIGHT]\n", argv[0]);
        return 2;
    }
    struct wl_display *display = wl_display_connect(NULL);
    if (!display) {
        fprintf(stderr, "no Wayland display\n");
        return 1;
    }
    struct wl_registry *registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &registry_listener, NULL);
    wl_display_roundtrip(display);
    if (!compositor || !shm || !wm_base) {
        fprintf(stderr, "missing globals\n");
        return 1;
    }
    xdg_wm_base_add_listener(wm_base, &wm_base_listener, NULL);
    struct wl_surface *surface = wl_compositor_create_surface(compositor);
    struct xdg_surface *xdg = xdg_wm_base_get_xdg_surface(wm_base, surface);
    xdg_surface_add_listener(xdg, &surface_listener, NULL);
    struct xdg_toplevel *toplevel = xdg_surface_get_toplevel(xdg);
    xdg_toplevel_add_listener(toplevel, &toplevel_listener, NULL);
    xdg_toplevel_set_app_id(toplevel, argv[1]);
    xdg_toplevel_set_title(toplevel, argv[1]);
    wl_surface_commit(surface);
    while (!configured && wl_display_dispatch(display) >= 0) {
    }
    int width = pending_width > 0 ? pending_width : 200, height = pending_height > 0 ? pending_height : 150;
    last_width = last_height = 0;
    draw(surface, xdg, width, height);
    // Map, then wait for what the rules ask of the mapped window.
    run_for(display, surface, xdg, 1500, &width, &height);
    printf("configured %d %d\n", last_width, last_height);
    fflush(stdout);
    if (argc == 4) {
        width = atoi(argv[2]);
        height = atoi(argv[3]);
        draw(surface, xdg, width, height);
        const uint64_t end = now_ms() + 800;
        while (now_ms() < end) {
            wl_display_roundtrip(display);
            usleep(20000);
        }
    }
    xdg_toplevel_destroy(toplevel);
    xdg_surface_destroy(xdg);
    wl_surface_destroy(surface);
    wl_display_roundtrip(display);
    wl_display_disconnect(display);
    return 0;
}
