#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <wayland-server-core.h>

/* Admission for the trusted local host of a virtual-only compositor.
 * Ownership is a connected Unix stream endpoint inherited from its launcher,
 * not UID, guessed socket names or an environment variable. The normal
 * public socket must not reveal the host's capture global. */
struct headless_host;
struct headless_host *headless_host_create(struct wl_display *display, int fd,
    struct wl_global *const *privileged, size_t count, void (*disconnected)(void *), void *data);
void headless_host_destroy(struct headless_host *host);
bool headless_host_admitted(const struct headless_host *host);
bool headless_host_is_client(const struct headless_host *host, const struct wl_client *client);

/* True means this module decided the visibility; otherwise continue the
 * compositor's ordinary global filtering. During lock all host globals
 * are hidden; revoke also disconnects existing resources. */
bool headless_host_filter_global(const struct headless_host *host,
    const struct wl_client *client, const struct wl_global *global,
    bool locked, bool *visible);
void headless_host_revoke(struct headless_host *host);
