#include "dpms.h"

#include <stdlib.h>

#include "dpms-server-protocol.h"

struct dpms {
    struct wl_global *global;
    struct dpms_host host;
    struct wl_list resources;
};

struct dpms_resource {
    struct wl_list link;
    struct dpms *dpms;
    struct wl_resource *resource;
    void *key; // NULL once the display is gone
};

static void send_state(struct dpms_resource *entry) {
    const struct dpms *dpms = entry->dpms;
    if (!dpms) {
        return;
    }
    const bool supported = entry->key && dpms->host.supported(dpms->host.data, entry->key);
    const bool on = !entry->key || !supported || dpms->host.is_on(dpms->host.data, entry->key);
    org_kde_kwin_dpms_send_supported(entry->resource, supported);
    org_kde_kwin_dpms_send_mode(entry->resource, on ? ORG_KDE_KWIN_DPMS_MODE_ON : ORG_KDE_KWIN_DPMS_MODE_OFF);
    org_kde_kwin_dpms_send_done(entry->resource);
}

static void handle_set(struct wl_client *client, struct wl_resource *resource, uint32_t mode) {
    (void)client;
    struct dpms_resource *entry = wl_resource_get_user_data(resource);
    if (!entry->dpms || !entry->key || !entry->dpms->host.supported(entry->dpms->host.data, entry->key)) {
        return;
    }
    // Standby and suspend are not distinguished: they blank like off.
    entry->dpms->host.request(entry->dpms->host.data, entry->key, mode == ORG_KDE_KWIN_DPMS_MODE_ON);
    // The request may be declined or applied later. Report what is true now.
    send_state(entry);
}

static void handle_release(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct org_kde_kwin_dpms_interface dpms_implementation = {
    .set = handle_set,
    .release = handle_release,
};

static void resource_destroyed(struct wl_resource *resource) {
    struct dpms_resource *entry = wl_resource_get_user_data(resource);
    wl_list_remove(&entry->link);
    free(entry);
}

static void manager_get(struct wl_client *client, struct wl_resource *manager, uint32_t id,
        struct wl_resource *output) {
    struct dpms *dpms = wl_resource_get_user_data(manager);
    struct dpms_resource *entry = calloc(1, sizeof(*entry));
    if (!entry) {
        wl_client_post_no_memory(client);
        return;
    }
    entry->resource = wl_resource_create(client, &org_kde_kwin_dpms_interface,
        wl_resource_get_version(manager), id);
    if (!entry->resource) {
        free(entry);
        wl_client_post_no_memory(client);
        return;
    }
    entry->dpms = dpms;
    entry->key = dpms->host.lookup(dpms->host.data, output);
    wl_list_insert(&dpms->resources, &entry->link);
    wl_resource_set_implementation(entry->resource, &dpms_implementation, entry, resource_destroyed);
    send_state(entry);
}

static const struct org_kde_kwin_dpms_manager_interface manager_implementation = {
    .get = manager_get,
};

static void bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &org_kde_kwin_dpms_manager_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &manager_implementation, data, NULL);
}

struct dpms *dpms_create(struct wl_display *display, const struct dpms_host *host) {
    struct dpms *dpms = calloc(1, sizeof(*dpms));
    if (!dpms) {
        return NULL;
    }
    dpms->host = *host;
    wl_list_init(&dpms->resources);
    dpms->global = wl_global_create(display, &org_kde_kwin_dpms_manager_interface, 1, dpms, bind_manager);
    if (!dpms->global) {
        free(dpms);
        return NULL;
    }
    return dpms;
}

void dpms_destroy(struct dpms *dpms) {
    if (!dpms) {
        return;
    }
    wl_global_destroy(dpms->global);
    struct dpms_resource *entry;
    wl_list_for_each(entry, &dpms->resources, link) {
        entry->key = NULL; // resources outlive us until their clients go
        entry->dpms = NULL;
    }
    free(dpms);
}

void dpms_output_changed(struct dpms *dpms, void *key) {
    struct dpms_resource *entry;
    wl_list_for_each(entry, &dpms->resources, link) {
        if (entry->key == key) {
            send_state(entry);
        }
    }
}

void dpms_output_gone(struct dpms *dpms, void *key) {
    struct dpms_resource *entry;
    wl_list_for_each(entry, &dpms->resources, link) {
        if (entry->key == key) {
            entry->key = NULL;
        }
    }
}
