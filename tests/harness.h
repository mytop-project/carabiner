// Shared pieces for the protocol tests that need only libwayland: a server
// display, clients connected over socketpairs inside the same process, and a
// pump that moves both sides forward without threads.

#pragma once

#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <wayland-client.h>
#include <wayland-server-core.h>

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

#define REQUIRE(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: required check failed: %s\n", __FILE__, __LINE__, #condition); \
            exit(1); \
        } \
    } while (0)

#define HARNESS_MAX_GLOBALS 32
#define HARNESS_MAX_CLIENTS 6

struct harness_global {
    uint32_t name, version;
    char interface[96];
};

struct harness_client {
    struct wl_client *server_side;
    struct wl_display *display;
    struct wl_registry *registry;
    struct harness_global globals[HARNESS_MAX_GLOBALS];
    size_t global_count;
};

static struct wl_display *harness_display;
static struct wl_event_loop *harness_loop;
static struct harness_client *harness_clients[HARNESS_MAX_CLIENTS];
static size_t harness_client_count;

static void harness_global_added(void *data, struct wl_registry *registry, uint32_t name,
        const char *interface, uint32_t version) {
    (void)registry;
    struct harness_client *client = data;
    if (client->global_count < HARNESS_MAX_GLOBALS) {
        struct harness_global *global = &client->globals[client->global_count++];
        global->name = name;
        global->version = version;
        snprintf(global->interface, sizeof(global->interface), "%s", interface);
    }
}

static void harness_global_removed(void *data, struct wl_registry *registry, uint32_t name) {
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener harness_registry_listener = {
    .global = harness_global_added,
    .global_remove = harness_global_removed,
};

static void harness_pump(void) {
    for (int round = 0; round < 12; round++) {
        for (size_t i = 0; i < harness_client_count; i++) {
            if (wl_display_get_error(harness_clients[i]->display) == 0) {
                wl_display_flush(harness_clients[i]->display);
            }
        }
        wl_event_loop_dispatch(harness_loop, 0);
        wl_display_flush_clients(harness_display);
        for (size_t i = 0; i < harness_client_count; i++) {
            struct wl_display *display = harness_clients[i]->display;
            if (wl_display_get_error(display) != 0) {
                continue;
            }
            while (wl_display_prepare_read(display) != 0) {
                wl_display_dispatch_pending(display);
            }
            wl_display_flush(display);
            struct pollfd pfd = {.fd = wl_display_get_fd(display), .events = POLLIN};
            if (poll(&pfd, 1, 0) > 0) {
                wl_display_read_events(display);
            } else {
                wl_display_cancel_read(display);
            }
            wl_display_dispatch_pending(display);
        }
    }
}

// `slot`, when given, receives the server-side client before any globals are
// advertised, so a global filter can recognise it.
static struct harness_client *harness_connect(struct wl_client **slot) {
    int fds[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) == 0);
    struct harness_client *client = calloc(1, sizeof(*client));
    REQUIRE(client != NULL);
    client->server_side = wl_client_create(harness_display, fds[0]);
    REQUIRE(client->server_side != NULL);
    if (slot) {
        *slot = client->server_side;
    }
    client->display = wl_display_connect_to_fd(fds[1]);
    REQUIRE(client->display != NULL);
    client->registry = wl_display_get_registry(client->display);
    wl_registry_add_listener(client->registry, &harness_registry_listener, client);
    REQUIRE(harness_client_count < HARNESS_MAX_CLIENTS);
    harness_clients[harness_client_count++] = client;
    harness_pump();
    return client;
}

static const struct harness_global *harness_find(const struct harness_client *client, const char *interface) {
    for (size_t i = 0; i < client->global_count; i++) {
        if (strcmp(client->globals[i].interface, interface) == 0) {
            return &client->globals[i];
        }
    }
    return NULL;
}

static void *harness_bind(struct harness_client *client, const struct wl_interface *interface, uint32_t version) {
    const struct harness_global *global = harness_find(client, interface->name);
    if (!global) {
        return NULL;
    }
    return wl_registry_bind(client->registry, global->name, interface, version);
}

static void harness_start(void) {
    harness_display = wl_display_create();
    REQUIRE(harness_display != NULL);
    harness_loop = wl_display_get_event_loop(harness_display);
}

static int harness_finish(const char *name) {
    for (size_t i = 0; i < harness_client_count; i++) {
        if (wl_display_get_error(harness_clients[i]->display) == 0) {
            wl_display_disconnect(harness_clients[i]->display);
        }
    }
    wl_event_loop_dispatch(harness_loop, 0);
    wl_display_destroy_clients(harness_display);
    return failures ? (fprintf(stderr, "%s: %d check(s) failed\n", name, failures), 1)
                    : (printf("%s: all checks passed\n", name), 0);
}
