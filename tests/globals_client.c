// Prints the interface of every global the compositor shows this connection, one per line, then holds the
// connection for the given milliseconds (default 0) and exits. Connects through WAYLAND_SOCKET when set, otherwise
// WAYLAND_DISPLAY. Used by run-private-reconnect.sh (tracker #1040).
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <wayland-client.h>

static void global_added(void *data, struct wl_registry *registry, uint32_t name, const char *interface,
        uint32_t version) {
    (void)data; (void)registry; (void)name; (void)version;
    printf("%s\n", interface);
}

static void global_removed(void *data, struct wl_registry *registry, uint32_t name) {
    (void)data; (void)registry; (void)name;
}

static const struct wl_registry_listener listener = {.global = global_added, .global_remove = global_removed};

int main(int argc, char **argv) {
    struct wl_display *display = wl_display_connect(NULL);
    if (!display) {
        fprintf(stderr, "globals: could not connect\n");
        return 1;
    }
    struct wl_registry *registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &listener, NULL);
    if (wl_display_roundtrip(display) < 0) {
        fprintf(stderr, "globals: the roundtrip failed\n");
        return 1;
    }
    fflush(stdout);
    const long hold = argc > 1 ? strtol(argv[1], NULL, 10) : 0;
    if (hold > 0) {
        struct timespec wait = {.tv_sec = hold / 1000, .tv_nsec = (hold % 1000) * 1000000L};
        nanosleep(&wait, NULL);
    }
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return 0;
}
