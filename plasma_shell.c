// SPDX-License-Identifier: GPL-3.0-only
/* KDE shell metadata adapter. The compositor owns placement and focus. */
#include "plasma_shell.h"
#include "plasma-shell-server-protocol.h"

#include <stdlib.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_compositor.h>

struct plasma_shell {
    struct wl_global *global;
    struct plasma_shell_host host;
    struct wl_list surfaces;
};

struct plasma_surface {
    struct plasma_shell *shell;
    struct wl_resource *resource;
    struct wlr_surface *surface;
    struct wl_list link;
    struct wl_listener destroy_surface;
    uint32_t role;
    int x, y;
    bool positioned;
};

// Roles the shell positions itself: applet popups, the volume and brightness
// OSD, notifications and tooltips. They stay out of the task list and the
// window switcher, and the compositor places them where the shell asks.
static bool role_is_shell_popup(uint32_t role) {
    return role == ORG_KDE_PLASMA_SURFACE_ROLE_APPLETPOPUP
        || role == ORG_KDE_PLASMA_SURFACE_ROLE_ONSCREENDISPLAY
        || role == ORG_KDE_PLASMA_SURFACE_ROLE_NOTIFICATION
        || role == ORG_KDE_PLASMA_SURFACE_ROLE_CRITICALNOTIFICATION
        || role == ORG_KDE_PLASMA_SURFACE_ROLE_TOOLTIP;
}

static struct plasma_surface *find_surface(struct plasma_shell *shell,
        const struct wlr_surface *surface) {
    if (!shell) return NULL;
    struct plasma_surface *entry;
    wl_list_for_each(entry, &shell->surfaces, link) {
        if (entry->surface == surface) return entry;
    }
    return NULL;
}

bool plasma_shell_is_applet_popup(struct plasma_shell *shell, const struct wlr_surface *surface) {
    const struct plasma_surface *entry = find_surface(shell, surface);
    return entry && role_is_shell_popup(entry->role);
}

bool plasma_shell_applet_position(struct plasma_shell *shell, const struct wlr_surface *surface,
        int *x, int *y) {
    const struct plasma_surface *entry = find_surface(shell, surface);
    if (!entry || !entry->positioned || !role_is_shell_popup(entry->role)) return false;
    *x = entry->x;
    *y = entry->y;
    return true;
}

static void destroy_metadata(struct wl_resource *resource) {
    struct plasma_surface *entry = wl_resource_get_user_data(resource);
    wl_list_remove(&entry->link);
    wl_list_remove(&entry->destroy_surface.link);
    free(entry);
}

/* The client created the org_kde_plasma_surface, so only the client may destroy it. Destroying it here
 * when its wl_surface goes first would send delete_id for an object the client still holds, and the
 * client's own destroy request would then end its connection ("invalid object"). Like KWin, keep the
 * resource as an inert placeholder until the client destroys it. */
static void surface_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct plasma_surface *entry = wl_container_of(listener, entry, destroy_surface);
    wl_list_remove(&entry->link);
    wl_list_init(&entry->link);
    wl_list_remove(&entry->destroy_surface.link);
    wl_list_init(&entry->destroy_surface.link);
    entry->surface = NULL;
}

static void destroy_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void position_request(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y) {
    (void)client;
    struct plasma_surface *entry = wl_resource_get_user_data(resource);
    if (!entry->surface) return;
    entry->positioned = true;
    entry->x = x;
    entry->y = y;
    if (role_is_shell_popup(entry->role)) {
        entry->shell->host.changed(entry->shell->host.data, entry->surface);
    }
}

static void role_request(struct wl_client *client, struct wl_resource *resource, uint32_t role) {
    (void)client;
    struct plasma_surface *entry = wl_resource_get_user_data(resource);
    if (!entry->surface || entry->role == role) return;
    const bool was_applet = role_is_shell_popup(entry->role);
    entry->role = role;
    if (was_applet || role_is_shell_popup(role)) {
        entry->shell->host.changed(entry->shell->host.data, entry->surface);
    }
}

/* Other KDE surface metadata is intentionally not used as compositor policy.
 * Panels use layer-shell for output membership, reservation and stacking. */
static void ignore_output(struct wl_client *client, struct wl_resource *resource, struct wl_resource *output) {
    (void)client; (void)resource; (void)output;
}
static void ignore_uint(struct wl_client *client, struct wl_resource *resource, uint32_t value) {
    (void)client; (void)resource; (void)value;
}
static void ignore_action(struct wl_client *client, struct wl_resource *resource) {
    (void)client; (void)resource;
}

static const struct org_kde_plasma_surface_interface surface_requests = {
    .destroy = destroy_request,
    .set_output = ignore_output,
    .set_position = position_request,
    .set_role = role_request,
    .set_panel_behavior = ignore_uint,
    .set_skip_taskbar = ignore_uint,
    .panel_auto_hide_hide = ignore_action,
    .panel_auto_hide_show = ignore_action,
    .set_panel_takes_focus = ignore_uint,
    .set_skip_switcher = ignore_uint,
    .open_under_cursor = ignore_action,
};

static void get_surface(struct wl_client *client, struct wl_resource *resource,
        uint32_t id, struct wl_resource *surface_resource) {
    struct plasma_shell *shell = wl_resource_get_user_data(resource);
    struct wlr_surface *surface = wlr_surface_from_resource(surface_resource);
    if (!surface || shell->host.authorized_client(shell->host.data) != client
            || wl_resource_get_client(surface_resource) != client || find_surface(shell, surface)) {
        wl_resource_post_error(resource, 0, "Invalid or already registered Plasma surface");
        return;
    }
    struct plasma_surface *entry = calloc(1, sizeof(*entry));
    if (!entry) {
        wl_client_post_no_memory(client);
        return;
    }
    entry->resource = wl_resource_create(client, &org_kde_plasma_surface_interface,
        wl_resource_get_version(resource), id);
    if (!entry->resource) {
        free(entry);
        wl_client_post_no_memory(client);
        return;
    }
    entry->shell = shell;
    entry->surface = surface;
    wl_list_insert(&shell->surfaces, &entry->link);
    entry->destroy_surface.notify = surface_destroyed;
    wl_signal_add(&surface->events.destroy, &entry->destroy_surface);
    wl_resource_set_implementation(entry->resource, &surface_requests, entry, destroy_metadata);
}

static const struct org_kde_plasma_shell_interface shell_requests = {
    .get_surface = get_surface,
};

static void bind_shell(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct plasma_shell *shell = data;
    if (shell->host.authorized_client(shell->host.data) != client) {
        wl_client_post_implementation_error(client, "Plasma shell is private to the desktop");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client, &org_kde_plasma_shell_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &shell_requests, shell, NULL);
}

struct plasma_shell *plasma_shell_create(struct wl_display *display, const struct plasma_shell_host *host) {
    struct plasma_shell *shell = calloc(1, sizeof(*shell));
    if (!shell) return NULL;
    shell->host = *host;
    wl_list_init(&shell->surfaces);
    shell->global = wl_global_create(display, &org_kde_plasma_shell_interface, 8, shell, bind_shell);
    if (!shell->global) {
        free(shell);
        return NULL;
    }
    return shell;
}

bool plasma_shell_filter_global(struct plasma_shell *shell, const struct wl_client *client,
        const struct wl_global *global, bool *visible) {
    if (!shell || shell->global != global) return false;
    *visible = shell->host.authorized_client(shell->host.data) == client;
    return true;
}

/* The compositor destroys all clients before releasing this adapter. */
void plasma_shell_destroy(struct plasma_shell *shell) {
    if (!shell) return;
    wl_global_destroy(shell->global);
    free(shell);
}
