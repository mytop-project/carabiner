#include "workspace_server.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <wlr/types/wlr_output.h>
#include <wlr/util/log.h>

#include "ext-workspace-v1-server-protocol.h"

struct workspace_server {
    struct wl_global *global;
    struct wl_client *authorized;
    struct wl_list bindings, outputs;
    unsigned count, active;
    workspace_activate_func activate;
    void *data;
};

struct workspace_binding;

struct workspace_handle {
    struct workspace_binding *binding;
    struct wl_resource *resource;
    unsigned index;
};

struct workspace_binding {
    struct workspace_server *server;
    struct wl_resource *resource, *group;
    struct wl_list link;
    int pending_activate;
    struct workspace_handle handles[];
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

static void request_activate(struct wl_client *client, struct wl_resource *resource) {
    struct workspace_handle *handle = wl_resource_get_user_data(resource);
    if (handle && client == handle->binding->server->authorized) {
        handle->binding->pending_activate = handle->index;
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
    .remove = unsupported_request,
};

static void group_create_workspace(struct wl_client *client, struct wl_resource *resource,
        const char *name) {
    (void)client;
    (void)resource;
    (void)name;
}

static const struct ext_workspace_group_handle_v1_interface group_implementation = {
    .create_workspace = group_create_workspace,
    .destroy = destroy_resource,
};

static void commit(struct wl_client *client, struct wl_resource *resource) {
    struct workspace_binding *binding = wl_resource_get_user_data(resource);
    if (!binding || client != binding->server->authorized || binding->pending_activate < 0) {
        return;
    }
    unsigned index = binding->pending_activate;
    binding->pending_activate = -1;
    binding->server->activate(binding->server->data, index);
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

static void binding_destroyed(struct wl_resource *resource) {
    struct workspace_binding *binding = wl_resource_get_user_data(resource);
    wl_list_remove(&binding->link);
    if (binding->group) {
        wl_resource_set_user_data(binding->group, NULL);
    }
    for (unsigned i = 0; i < binding->server->count; i++) {
        if (binding->handles[i].resource) {
            wl_resource_set_user_data(binding->handles[i].resource, NULL);
        }
    }
    free(binding);
}

static void send_state(struct workspace_handle *handle, unsigned active) {
    if (handle->resource) {
        ext_workspace_handle_v1_send_state(handle->resource,
            active == handle->index ? EXT_WORKSPACE_HANDLE_V1_STATE_ACTIVE : 0);
    }
}

static void bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct workspace_server *server = data;
    if (client != server->authorized) {
        wl_client_post_implementation_error(client, "Workspace interface requires the private panel connection");
        return;
    }
    struct workspace_binding *binding = calloc(1,
        sizeof(*binding) + server->count * sizeof(binding->handles[0]));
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
    binding->pending_activate = -1;
    wl_list_insert(&server->bindings, &binding->link);
    wl_resource_set_implementation(binding->resource, &manager_implementation, binding, binding_destroyed);

    binding->group = wl_resource_create(client, &ext_workspace_group_handle_v1_interface, version, 0);
    if (!binding->group) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(binding->group, &group_implementation, binding, group_destroyed);
    ext_workspace_manager_v1_send_workspace_group(binding->resource, binding->group);
    ext_workspace_group_handle_v1_send_capabilities(binding->group, 0);

    struct workspace_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        struct wl_resource *resource;
        wl_resource_for_each(resource, &output->output->resources) {
            if (belongs_to(binding, resource)) {
                ext_workspace_group_handle_v1_send_output_enter(binding->group, resource);
            }
        }
    }

    for (unsigned i = 0; i < server->count; i++) {
        struct workspace_handle *handle = &binding->handles[i];
        handle->binding = binding;
        handle->index = i;
        handle->resource = wl_resource_create(client, &ext_workspace_handle_v1_interface, version, 0);
        if (!handle->resource) {
            wl_client_post_no_memory(client);
            return;
        }
        wl_resource_set_implementation(handle->resource, &workspace_implementation, handle, handle_destroyed);
        ext_workspace_manager_v1_send_workspace(binding->resource, handle->resource);
        char number[12];
        snprintf(number, sizeof(number), "%u", i + 1);
        ext_workspace_handle_v1_send_id(handle->resource, number);
        ext_workspace_handle_v1_send_name(handle->resource, number);
        uint32_t ordinal = i;
        struct wl_array coordinate = {.size = sizeof(ordinal), .alloc = sizeof(ordinal), .data = &ordinal};
        ext_workspace_handle_v1_send_coordinates(handle->resource, &coordinate);
        ext_workspace_handle_v1_send_capabilities(handle->resource,
            EXT_WORKSPACE_HANDLE_V1_WORKSPACE_CAPABILITIES_ACTIVATE);
        send_state(handle, server->active);
        ext_workspace_group_handle_v1_send_workspace_enter(binding->group, handle->resource);
    }
    ext_workspace_manager_v1_send_done(binding->resource);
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

struct workspace_server *workspace_server_create(struct wl_display *display, unsigned count,
        workspace_activate_func activate, void *data) {
    struct workspace_server *server = calloc(1, sizeof(*server));
    if (!server) {
        return NULL;
    }
    server->global = wl_global_create(display, &ext_workspace_manager_v1_interface, 1, server, bind_manager);
    if (!server->global) {
        free(server);
        return NULL;
    }
    server->count = count;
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

void workspace_server_set_active(struct workspace_server *server, unsigned index) {
    if (!server || index == server->active || index >= server->count) {
        return;
    }
    unsigned previous = server->active;
    server->active = index;
    struct workspace_binding *binding;
    wl_list_for_each(binding, &server->bindings, link) {
        send_state(&binding->handles[previous], index);
        send_state(&binding->handles[index], index);
        ext_workspace_manager_v1_send_done(binding->resource);
    }
}
