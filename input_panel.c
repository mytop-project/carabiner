#include "input_panel.h"

#include <stdlib.h>
#include <wlr/types/wlr_compositor.h>

#include "input-method-unstable-v1-server-protocol.h"

struct input_panel {
    struct wl_global *global;
    struct input_panel_host host;
};

struct panel_surface {
    struct input_panel *panel;      // NULL once the module is destroyed
    struct wlr_surface *surface;    // NULL once the surface is gone
    struct wl_resource *resource;
    enum input_panel_mode mode;
};

static void role_commit(struct wlr_surface *surface);
static void role_destroy(struct wlr_surface *surface);

static const struct wlr_surface_role panel_role = {
    .name = "zwp_input_panel_surface_v1",
    .commit = role_commit,
    .destroy = role_destroy,
};

static struct panel_surface *panel_from_surface(const struct wlr_surface *surface) {
    if (!surface || surface->role != &panel_role || !surface->role_resource) return NULL;
    return wl_resource_get_user_data(surface->role_resource);
}

static void forget(struct panel_surface *entry) {
    struct wlr_surface *surface = entry->surface;
    entry->surface = NULL;
    if (surface && entry->panel && entry->panel->host.removed) {
        entry->panel->host.removed(entry->panel->host.data, surface);
    }
}

static void role_commit(struct wlr_surface *surface) {
    struct panel_surface *entry = panel_from_surface(surface);
    if (!entry || entry->mode == INPUT_PANEL_NONE) return;
    if (wlr_surface_has_buffer(surface)) {
        wlr_surface_map(surface);
    } else {
        wlr_surface_unmap(surface);
    }
    if (entry->panel && entry->panel->host.committed) entry->panel->host.committed(entry->panel->host.data, surface);
}

static void role_destroy(struct wlr_surface *surface) {
    struct panel_surface *entry = panel_from_surface(surface);
    if (!entry) return;
    forget(entry);
    wl_resource_set_user_data(entry->resource, NULL);
    free(entry);
}

static void set_mode(struct wl_resource *resource, enum input_panel_mode mode) {
    struct panel_surface *entry = wl_resource_get_user_data(resource);
    if (!entry || !entry->surface) return;
    entry->mode = mode;
    if (entry->panel && entry->panel->host.mode_set) {
        entry->panel->host.mode_set(entry->panel->host.data, entry->surface, mode);
    }
}

static void set_toplevel(struct wl_client *client, struct wl_resource *resource, struct wl_resource *output,
        uint32_t position) {
    (void)client;
    (void)output;     // the host places it on the output that holds the focused window, as KWin does
    (void)position;   // only center_bottom exists
    set_mode(resource, INPUT_PANEL_TOPLEVEL);
}

static void set_overlay_panel(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    set_mode(resource, INPUT_PANEL_OVERLAY);
}

static const struct zwp_input_panel_surface_v1_interface surface_requests = {
    .set_toplevel = set_toplevel,
    .set_overlay_panel = set_overlay_panel,
};

static void surface_resource_destroyed(struct wl_resource *resource) {
    struct panel_surface *entry = wl_resource_get_user_data(resource);
    if (!entry) return;
    // The client went away with its surface still alive: the surface keeps
    // the role but is no panel any more.
    forget(entry);
    entry->mode = INPUT_PANEL_NONE;
}

static void get_input_panel_surface(struct wl_client *client, struct wl_resource *resource, uint32_t id,
        struct wl_resource *surface_resource) {
    struct input_panel *panel = wl_resource_get_user_data(resource);
    struct wlr_surface *surface = wlr_surface_from_resource(surface_resource);
    if (!wlr_surface_set_role(surface, &panel_role, resource, WL_DISPLAY_ERROR_INVALID_OBJECT)) return;
    if (panel_from_surface(surface)) {
        wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT, "surface is already an input panel");
        return;
    }
    struct panel_surface *entry = calloc(1, sizeof(*entry));
    if (!entry) {
        wl_client_post_no_memory(client);
        return;
    }
    entry->resource = wl_resource_create(client, &zwp_input_panel_surface_v1_interface,
        wl_resource_get_version(resource), id);
    if (!entry->resource) {
        free(entry);
        wl_client_post_no_memory(client);
        return;
    }
    entry->panel = panel;
    entry->surface = surface;
    wl_resource_set_implementation(entry->resource, &surface_requests, entry, surface_resource_destroyed);
    wlr_surface_set_role_object(surface, entry->resource);
}

static const struct zwp_input_panel_v1_interface panel_requests = {
    .get_input_panel_surface = get_input_panel_surface,
};

static void bind_panel(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct input_panel *panel = data;
    if (!panel->host.authorized_client || client != panel->host.authorized_client(panel->host.data)) {
        wl_client_post_implementation_error(client, "the input panel is restricted to the on-screen keyboard");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client, &zwp_input_panel_v1_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &panel_requests, panel, NULL);
}

struct input_panel *input_panel_create(struct wl_display *display, const struct input_panel_host *host) {
    struct input_panel *panel = calloc(1, sizeof(*panel));
    if (!panel) return NULL;
    panel->host = *host;
    panel->global = wl_global_create(display, &zwp_input_panel_v1_interface, 1, panel, bind_panel);
    if (!panel->global) {
        free(panel);
        return NULL;
    }
    return panel;
}

void input_panel_destroy(struct input_panel *panel) {
    if (!panel) return;
    // Clients are destroyed before this in the compositor; any surface left
    // over only loses its host.
    wl_global_destroy(panel->global);
    free(panel);
}

bool input_panel_filter_global(const struct input_panel *panel, const struct wl_client *client,
        const struct wl_global *global, bool *visible) {
    if (!panel || global != panel->global) return false;
    *visible = panel->host.authorized_client && client == panel->host.authorized_client(panel->host.data);
    return true;
}

enum input_panel_mode input_panel_surface_mode(const struct wlr_surface *surface) {
    const struct panel_surface *entry = panel_from_surface(surface);
    return entry && entry->surface ? entry->mode : INPUT_PANEL_NONE;
}
