#define _POSIX_C_SOURCE 200809L
#include "headless_host.h"

#include <fcntl.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>
#include <wayland-server-protocol.h>

struct headless_host {
    struct wl_client *client;
    struct wl_global *privileged[6];
    size_t count;
    struct wl_listener destroy;
    void (*disconnected)(void *);
    void *data;
    bool closing;
};

static void client_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct headless_host *host = wl_container_of(listener, host, destroy);
    wl_list_remove(&host->destroy.link);
    host->client = NULL;
    if (!host->closing && host->disconnected) host->disconnected(host->data);
}

struct headless_host *headless_host_create(struct wl_display *display, int fd,
        struct wl_global *const *privileged, size_t count, void (*disconnected)(void *), void *data) {
    /* fd ownership is transferred for every candidate descriptor >= 3. */
    if (fd < 3) return NULL;
    struct sockaddr_storage peer;
    socklen_t peer_size = sizeof(peer);
    int type;
    socklen_t type_size = sizeof(type);
    if (!display || !privileged || count == 0 || count > sizeof(((struct headless_host *)0)->privileged) / sizeof(struct wl_global *) || getpeername(fd, (struct sockaddr *)&peer, &peer_size) < 0
            || peer.ss_family != AF_UNIX
            || getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &type_size) < 0
            || type != SOCK_STREAM
            || fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
        close(fd);
        return NULL;
    }
    for (size_t i = 0; i < count; i++) {
        if (!privileged[i]) { close(fd); return NULL; }
    }
    struct headless_host *host = calloc(1, sizeof(*host));
    if (!host) {
        close(fd);
        return NULL;
    }
    host->client = wl_client_create(display, fd);
    if (!host->client) {
        close(fd);
        free(host);
        return NULL;
    }
    host->count = count;
    for (size_t i = 0; i < count; i++) host->privileged[i] = privileged[i];
    host->disconnected = disconnected;
    host->data = data;
    host->destroy.notify = client_destroyed;
    wl_client_add_destroy_listener(host->client, &host->destroy);
    return host;
}

bool headless_host_filter_global(const struct headless_host *host,
        const struct wl_client *client, const struct wl_global *global,
        bool locked, bool *visible) {
    if (!host || !global || !visible) return false;
    const bool trusted = host->client && client == host->client;
    for (size_t i = 0; i < host->count; i++) {
        if (global == host->privileged[i]) {
            *visible = trusted && !locked;
            return true;
        }
    }
    if (!trusted) return false;
    const struct wl_interface *interface = wl_global_get_interface(global);
    *visible = !locked && (interface == &wl_compositor_interface
        || interface == &wl_output_interface || interface == &wl_shm_interface
        || interface == &wl_seat_interface);
    return true;
}

bool headless_host_admitted(const struct headless_host *host) {
    return host && host->client && !host->closing;
}

bool headless_host_is_client(const struct headless_host *host, const struct wl_client *client) {
    return headless_host_admitted(host) && client == host->client;
}

void headless_host_revoke(struct headless_host *host) {
    if (host && host->client) wl_client_destroy(host->client);
}

void headless_host_destroy(struct headless_host *host) {
    if (!host) return;
    host->closing = true;
    headless_host_revoke(host);
    free(host);
}
