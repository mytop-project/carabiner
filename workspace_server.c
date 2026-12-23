#include "workspace_server.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_output.h>
#include <wlr/util/log.h>

#include "ext-workspace-v1-server-protocol.h"

#define MAX_PENDING 32

struct workspace_server {
    struct wl_global *global;
    struct wl_client *authorized;
    struct wl_list bindings, outputs;
    struct virtual_desktops *desktops;
    struct virtual_desktops_listener listener;
    workspace_activate_func activate;
    void *data;
};

struct workspace_binding;

struct workspace_handle {
    struct workspace_binding *binding;
    struct wl_resource *resource;
    char id[VIRTUAL_DESKTOP_ID_SIZE];
};

enum pending_kind { PENDING_ACTIVATE, PENDING_CREATE, PENDING_REMOVE };

// A request waits for commit. Desktops are named by id, since positions move.
struct pending_request {
    enum pending_kind kind;
    char text[VIRTUAL_DESKTOP_NAME_SIZE];   // the id, or the new desktop's name
};

struct workspace_binding {
    struct workspace_server *server;
    struct wl_resource *resource, *group;
    struct wl_list link;
    struct workspace_handle *handles[VIRTUAL_DESKTOPS_MAX];   // in desktop order
    unsigned count;
    struct pending_request pending[MAX_PENDING];
    unsigned pending_count;
};

struct workspace_output {
    struct workspace_server *server;
    struct wlr_output *output;
    struct wl_list link;
    struct wl_listener bind, destroy;
};

static bool belongs_to(const struct workspace_binding *binding, struct wl_resource *output) {
    return wl_resource_get_client(binding->resource) == wl_resource_get_client(output);
}

static void destroy_resource(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void queue(struct workspace_binding *binding, enum pending_kind kind, const char *text) {
    if (binding->pending_count == MAX_PENDING) {
        wlr_log(WLR_ERROR, "Panel workspace requests: too many before commit; dropping one");
        return;
    }
    struct pending_request *request = &binding->pending[binding->pending_count++];
    request->kind = kind;
    snprintf(request->text, sizeof(request->text), "%s", text ? text : "");
}

static void request_activate(struct wl_client *client, struct wl_resource *resource) {
    struct workspace_handle *handle = wl_resource_get_user_data(resource);
    if (handle && client == handle->binding->server->authorized) {
        queue(handle->binding, PENDING_ACTIVATE, handle->id);
    }
}

static void request_remove(struct wl_client *client, struct wl_resource *resource) {
    struct workspace_handle *handle = wl_resource_get_user_data(resource);
    if (handle && client == handle->binding->server->authorized) {
        queue(handle->binding, PENDING_REMOVE, handle->id);
    }
}

static void unsupported_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    (void)resource;
}

static void workspace_assign(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *group) {
    (void)client;
    (void)resource;
    (void)group;
}

static const struct ext_workspace_handle_v1_interface workspace_implementation = {
    .destroy = destroy_resource,
    .activate = request_activate,
    .deactivate = unsupported_request,
    .assign = workspace_assign,
    .remove = request_remove,
};

static void group_create_workspace(struct wl_client *client, struct wl_resource *resource,
        const char *name) {
    struct workspace_binding *binding = wl_resource_get_user_data(resource);
    if (binding && client == binding->server->authorized) {
        queue(binding, PENDING_CREATE, name);
    }
}

static const struct ext_workspace_group_handle_v1_interface group_implementation = {
    .create_workspace = group_create_workspace,
    .destroy = destroy_resource,
};

// Requests apply in the order they were made. Each change reaches every binding, this one
// included, through the desktops listener.
static void commit(struct wl_client *client, struct wl_resource *resource) {
    struct workspace_binding *binding = wl_resource_get_user_data(resource);
    if (!binding || client != binding->server->authorized) {
        return;
    }
    struct workspace_server *server = binding->server;
    struct pending_request pending[MAX_PENDING];
    const unsigned count = binding->pending_count;
    memcpy(pending, binding->pending, count * sizeof(pending[0]));
    binding->pending_count = 0;
    for (unsigned i = 0; i < count; i++) {
        const int position = virtual_desktops_find(server->desktops, pending[i].text);
        switch (pending[i].kind) {
        case PENDING_ACTIVATE:
            if (position >= 0) server->activate(server->data, (unsigned)position);
            break;
        case PENDING_REMOVE:
            if (position >= 0) virtual_desktops_remove(server->desktops, (unsigned)position);
            break;
        case PENDING_CREATE:
            // ext-workspace has no position: a new desktop goes at the end, as the pager's
            // "Add Virtual Desktop" does.
            virtual_desktops_insert(server->desktops, virtual_desktops_count(server->desktops), pending[i].text);
            break;
        }
    }
}

static void stop(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    ext_workspace_manager_v1_send_finished(resource);
    wl_resource_destroy(resource);
}

static const struct ext_workspace_manager_v1_interface manager_implementation = {
    .commit = commit,
    .stop = stop,
};

static void group_destroyed(struct wl_resource *resource) {
    struct workspace_binding *binding = wl_resource_get_user_data(resource);
    if (binding) {
        binding->group = NULL;
    }
}

static void handle_destroyed(struct wl_resource *resource) {
    struct workspace_handle *handle = wl_resource_get_user_data(resource);
    if (handle) {
        handle->resource = NULL;
    }
}

static void free_handle(struct workspace_handle *handle) {
    if (handle->resource) {
        wl_resource_set_user_data(handle->resource, NULL);
    }
    free(handle);
}

static void binding_destroyed(struct wl_resource *resource) {
    struct workspace_binding *binding = wl_resource_get_user_data(resource);
    wl_list_remove(&binding->link);
    if (binding->group) {
        wl_resource_set_user_data(binding->group, NULL);
    }
    for (unsigned i = 0; i < binding->count; i++) {
        free_handle(binding->handles[i]);
    }
    free(binding);
}

static void send_state(struct workspace_binding *binding, unsigned position) {
    struct workspace_handle *handle = binding->handles[position];
    if (handle->resource) {
        const bool active = position == virtual_desktops_current(binding->server->desktops);
        ext_workspace_handle_v1_send_state(handle->resource, active ? EXT_WORKSPACE_HANDLE_V1_STATE_ACTIVE : 0);
    }
}

// KWin lays desktops out row by row in `rows` rows (VirtualDesktopGrid): the coordinates are
// the column, then the row.
static void send_coordinates(struct workspace_binding *binding, unsigned position) {
    struct workspace_handle *handle = binding->handles[position];
    if (!handle->resource) {
        return;
    }
    const unsigned columns = virtual_desktops_columns(binding->server->desktops);
    uint32_t place[2] = {position % columns, position / columns};
    struct wl_array coordinates = {.size = sizeof(place), .alloc = sizeof(place), .data = place};
    ext_workspace_handle_v1_send_coordinates(handle->resource, &coordinates);
}

// Announces the desktop now at `position` to one binding and puts it in its list there.
static bool announce(struct workspace_binding *binding, unsigned position) {
    struct workspace_server *server = binding->server;
    struct wl_client *client = wl_resource_get_client(binding->resource);
    struct workspace_handle *handle = calloc(1, sizeof(*handle));
    if (!handle) {
        wl_client_post_no_memory(client);
        return false;
    }
    handle->binding = binding;
    snprintf(handle->id, sizeof(handle->id), "%s", virtual_desktops_id(server->desktops, position));
    handle->resource = wl_resource_create(client, &ext_workspace_handle_v1_interface,
        wl_resource_get_version(binding->resource), 0);
    if (!handle->resource) {
        free(handle);
        wl_client_post_no_memory(client);
        return false;
    }
    wl_resource_set_implementation(handle->resource, &workspace_implementation, handle, handle_destroyed);
    memmove(&binding->handles[position + 1], &binding->handles[position],
        (binding->count - position) * sizeof(binding->handles[0]));
    binding->handles[position] = handle;
    binding->count++;
    ext_workspace_manager_v1_send_workspace(binding->resource, handle->resource);
    ext_workspace_handle_v1_send_id(handle->resource, handle->id);
    ext_workspace_handle_v1_send_name(handle->resource, virtual_desktops_name(server->desktops, position));
    send_coordinates(binding, position);
    ext_workspace_handle_v1_send_capabilities(handle->resource,
        EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_ACTIVATE | EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_REMOVE);
    send_state(binding, position);
    if (binding->group) {
        ext_workspace_group_handle_v1_send_workspace_enter(binding->group, handle->resource);
    }
    return true;
}

static void bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct workspace_server *server = data;
    if (client != server->authorized) {
        wl_client_post_implementation_error(client, "Workspace interface requires the private panel connection");
        return;
    }
    struct workspace_binding *binding = calloc(1, sizeof(*binding));
    if (!binding) {
        wl_client_post_no_memory(client);
        return;
    }
    binding->resource = wl_resource_create(client, &ext_workspace_manager_v1_interface, version, id);
    if (!binding->resource) {
        free(binding);
        wl_client_post_no_memory(client);
        return;
    }
    binding->server = server;
    wl_list_insert(&server->bindings, &binding->link);
    wl_resource_set_implementation(binding->resource, &manager_implementation, binding, binding_destroyed);

    binding->group = wl_resource_create(client, &ext_workspace_group_handle_v1_interface, version, 0);
    if (!binding->group) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(binding->group, &group_implementation, binding, group_destroyed);
    ext_workspace_manager_v1_send_workspace_group(binding->resource, binding->group);
    ext_workspace_group_handle_v1_send_capabilities(binding->group,
        EXT_WORKSPACE_GROUP_HANDLE_V1_GROUP_CAPABILITIES_CREATE_WORKSPACE);

    struct workspace_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        struct wl_resource *resource;
        wl_resource_for_each(resource, &output->output->resources) {
            if (belongs_to(binding, resource)) {
                ext_workspace_group_handle_v1_send_output_enter(binding->group, resource);
            }
        }
    }

    for (unsigned i = 0; i < virtual_desktops_count(server->desktops); i++) {
        if (!announce(binding, i)) {
            return;
        }
    }
    ext_workspace_manager_v1_send_done(binding->resource);
}

static void desktop_created(void *data, unsigned position) {
    struct workspace_server *server = data;
    struct workspace_binding *binding;
    wl_list_for_each(binding, &server->bindings, link) {
        if (position > binding->count || binding->count == VIRTUAL_DESKTOPS_MAX || !announce(binding, position)) {
            continue;
        }
        for (unsigned i = 0; i < binding->count; i++) {
            if (i != position) send_coordinates(binding, i);
        }
        ext_workspace_manager_v1_send_done(binding->resource);
    }
}

static void desktop_removed(void *data, unsigned position, const char *id) {
    (void)id;
    struct workspace_server *server = data;
    struct workspace_binding *binding;
    wl_list_for_each(binding, &server->bindings, link) {
        if (position >= binding->count) {
            continue;
        }
        struct workspace_handle *handle = binding->handles[position];
        if (handle->resource) {
            if (binding->group) {
                ext_workspace_group_handle_v1_send_workspace_leave(binding->group, handle->resource);
            }
            ext_workspace_handle_v1_send_removed(handle->resource);
        }
        free_handle(handle);
        memmove(&binding->handles[position], &binding->handles[position + 1],
            (binding->count - position - 1) * sizeof(binding->handles[0]));
        binding->count--;
        for (unsigned i = 0; i < binding->count; i++) {
            send_coordinates(binding, i);
        }
        ext_workspace_manager_v1_send_done(binding->resource);
    }
}

static void desktop_renamed(void *data, unsigned position) {
    struct workspace_server *server = data;
    struct workspace_binding *binding;
    wl_list_for_each(binding, &server->bindings, link) {
        if (position < binding->count && binding->handles[position]->resource) {
            ext_workspace_handle_v1_send_name(binding->handles[position]->resource,
                virtual_desktops_name(server->desktops, position));
            ext_workspace_manager_v1_send_done(binding->resource);
        }
    }
}

static void desktops_rows_changed(void *data) {
    struct workspace_server *server = data;
    struct workspace_binding *binding;
    wl_list_for_each(binding, &server->bindings, link) {
        for (unsigned i = 0; i < binding->count; i++) {
            send_coordinates(binding, i);
        }
        ext_workspace_manager_v1_send_done(binding->resource);
    }
}

static void desktops_current_changed(void *data) {
    struct workspace_server *server = data;
    struct workspace_binding *binding;
    wl_list_for_each(binding, &server->bindings, link) {
        for (unsigned i = 0; i < binding->count; i++) {
            send_state(binding, i);
        }
        ext_workspace_manager_v1_send_done(binding->resource);
    }
}

static void output_bound(struct wl_listener *listener, void *data) {
    struct workspace_output *output = wl_container_of(listener, output, bind);
    const struct wlr_output_event_bind *event = data;
    struct workspace_binding *binding;
    wl_list_for_each(binding, &output->server->bindings, link) {
        if (binding->group && belongs_to(binding, event->resource)) {
            ext_workspace_group_handle_v1_send_output_enter(binding->group, event->resource);
            ext_workspace_manager_v1_send_done(binding->resource);
        }
    }
}

static void remove_output(struct workspace_output *output) {
    wl_list_remove(&output->bind.link);
    wl_list_remove(&output->destroy.link);
    wl_list_remove(&output->link);
    free(output);
}

static void output_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct workspace_output *output = wl_container_of(listener, output, destroy);
    struct workspace_binding *binding;
    wl_list_for_each(binding, &output->server->bindings, link) {
        if (!binding->group) {
            continue;
        }
        struct wl_resource *resource;
        wl_resource_for_each(resource, &output->output->resources) {
            if (belongs_to(binding, resource)) {
                ext_workspace_group_handle_v1_send_output_leave(binding->group, resource);
            }
        }
        ext_workspace_manager_v1_send_done(binding->resource);
    }
    remove_output(output);
}

struct workspace_server *workspace_server_create(struct wl_display *display, struct virtual_desktops *desktops,
        workspace_activate_func activate, void *data) {
    if (!desktops) {
        return NULL;
    }
    struct workspace_server *server = calloc(1, sizeof(*server));
    if (!server) {
        return NULL;
    }
    server->desktops = desktops;
    server->listener = (struct virtual_desktops_listener){
        .data = server,
        .created = desktop_created,
        .removed = desktop_removed,
        .renamed = desktop_renamed,
        .rows_changed = desktops_rows_changed,
        .current_changed = desktops_current_changed,
    };
    if (!virtual_desktops_add_listener(desktops, &server->listener)) {
        free(server);
        return NULL;
    }
    server->global = wl_global_create(display, &ext_workspace_manager_v1_interface, 1, server, bind_manager);
    if (!server->global) {
        virtual_desktops_remove_listener(desktops, &server->listener);
        free(server);
        return NULL;
    }
    server->activate = activate;
    server->data = data;
    wl_list_init(&server->bindings);
    wl_list_init(&server->outputs);
    return server;
}

void workspace_server_destroy(struct workspace_server *server) {
    if (!server) {
        return;
    }
    virtual_desktops_remove_listener(server->desktops, &server->listener);
    struct workspace_binding *binding, *next_binding;
    wl_list_for_each_safe(binding, next_binding, &server->bindings, link) {
        wl_resource_destroy(binding->resource);
    }
    struct workspace_output *output, *next_output;
    wl_list_for_each_safe(output, next_output, &server->outputs, link) {
        remove_output(output);
    }
    wl_global_destroy(server->global);
    free(server);
}

struct wl_global *workspace_server_global(const struct workspace_server *server) {
    return server ? server->global : NULL;
}

void workspace_server_authorize(struct workspace_server *server, struct wl_client *client) {
    if (server) {
        server->authorized = client;
    }
}

void workspace_server_add_output(struct workspace_server *server, struct wlr_output *output) {
    if (!server) {
        return;
    }
    struct workspace_output *entry = calloc(1, sizeof(*entry));
    if (!entry) {
        wlr_log(WLR_ERROR, "Could not track workspace membership for %s", output->name);
        return;
    }
    entry->server = server;
    entry->output = output;
    entry->bind.notify = output_bound;
    entry->destroy.notify = output_destroyed;
    wl_list_insert(&server->outputs, &entry->link);
    wl_signal_add(&output->events.bind, &entry->bind);
    wl_signal_add(&output->events.destroy, &entry->destroy);
}
