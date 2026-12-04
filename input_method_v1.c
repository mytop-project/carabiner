#include "input_method_v1.h"

#include <stdlib.h>

#include "input-method-unstable-v1-server-protocol.h"

struct input_method_v1 {
    struct wl_global *global;
    struct input_method_v1_host host;
    struct wl_resource *method;  // the bound input method, or NULL
    struct wl_resource *context; // the active context, or NULL
};

static void context_destroyed(struct wl_resource *resource) {
    struct input_method_v1 *method = wl_resource_get_user_data(resource);
    if (!method || method->context != resource) {
        return;
    }
    method->context = NULL;
    if (method->host.context_closed) {
        method->host.context_closed(method->host.data);
    }
}

static void context_destroy_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void context_commit_string(struct wl_client *client, struct wl_resource *resource, uint32_t serial,
        const char *text) {
    (void)client;
    struct input_method_v1 *method = wl_resource_get_user_data(resource);
    if (method && method->host.commit_string) method->host.commit_string(method->host.data, serial, text);
}

static void context_preedit_string(struct wl_client *client, struct wl_resource *resource, uint32_t serial,
        const char *text, const char *commit) {
    (void)client;
    struct input_method_v1 *method = wl_resource_get_user_data(resource);
    if (method && method->host.preedit_string) {
        method->host.preedit_string(method->host.data, serial, text, commit);
    }
}

static void context_delete_surrounding(struct wl_client *client, struct wl_resource *resource, int32_t index,
        uint32_t length) {
    (void)client;
    struct input_method_v1 *method = wl_resource_get_user_data(resource);
    if (method && method->host.delete_surrounding_text) {
        method->host.delete_surrounding_text(method->host.data, index, length);
    }
}

static void context_keysym(struct wl_client *client, struct wl_resource *resource, uint32_t serial, uint32_t time,
        uint32_t sym, uint32_t state, uint32_t modifiers) {
    (void)client;
    struct input_method_v1 *method = wl_resource_get_user_data(resource);
    if (method && method->host.keysym) method->host.keysym(method->host.data, serial, time, sym, state, modifiers);
}

static void context_grab_keyboard(struct wl_client *client, struct wl_resource *resource, uint32_t id) {
    (void)client;
    (void)id;
    wl_resource_post_error(resource, WL_DISPLAY_ERROR_IMPLEMENTATION, "grab_keyboard is not supported");
}

// Accepted and ignored: styling, cursor hints, key forwarding, language and direction.
static void context_preedit_styling(struct wl_client *client, struct wl_resource *resource, uint32_t index,
        uint32_t length, uint32_t style) {
    (void)client; (void)resource; (void)index; (void)length; (void)style;
}

static void context_preedit_cursor(struct wl_client *client, struct wl_resource *resource, int32_t index) {
    (void)client; (void)resource; (void)index;
}

static void context_cursor_position(struct wl_client *client, struct wl_resource *resource, int32_t index,
        int32_t anchor) {
    (void)client; (void)resource; (void)index; (void)anchor;
}

static void context_modifiers_map(struct wl_client *client, struct wl_resource *resource, struct wl_array *map) {
    (void)client; (void)resource; (void)map;
}

static void context_key(struct wl_client *client, struct wl_resource *resource, uint32_t serial, uint32_t time,
        uint32_t key, uint32_t state) {
    (void)client; (void)resource; (void)serial; (void)time; (void)key; (void)state;
}

static void context_modifiers(struct wl_client *client, struct wl_resource *resource, uint32_t serial,
        uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group) {
    (void)client; (void)resource; (void)serial; (void)depressed; (void)latched; (void)locked; (void)group;
}

static void context_language(struct wl_client *client, struct wl_resource *resource, uint32_t serial,
        const char *language) {
    (void)client; (void)resource; (void)serial; (void)language;
}

static void context_text_direction(struct wl_client *client, struct wl_resource *resource, uint32_t serial,
        uint32_t direction) {
    (void)client; (void)resource; (void)serial; (void)direction;
}

static const struct zwp_input_method_context_v1_interface context_requests = {
    .destroy = context_destroy_request,
    .commit_string = context_commit_string,
    .preedit_string = context_preedit_string,
    .preedit_styling = context_preedit_styling,
    .preedit_cursor = context_preedit_cursor,
    .delete_surrounding_text = context_delete_surrounding,
    .cursor_position = context_cursor_position,
    .modifiers_map = context_modifiers_map,
    .keysym = context_keysym,
    .grab_keyboard = context_grab_keyboard,
    .key = context_key,
    .modifiers = context_modifiers,
    .language = context_language,
    .text_direction = context_text_direction,
};

static void method_resource_destroyed(struct wl_resource *resource) {
    struct input_method_v1 *method = wl_resource_get_user_data(resource);
    if (method && method->method == resource) {
        method->method = NULL;
        if (method->context) {
            // The context belongs to the connection that is going away.
            wl_resource_set_user_data(method->context, NULL);
            method->context = NULL;
            if (method->host.context_closed) method->host.context_closed(method->host.data);
        }
    }
}

static void bind_global(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct input_method_v1 *method = data;
    if (!method->host.authorized_client || client != method->host.authorized_client(method->host.data)) {
        wl_client_post_implementation_error(client, "input method is restricted to its designated client");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client, &zwp_input_method_v1_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    if (method->method) {
        wl_resource_set_implementation(resource, NULL, NULL, NULL);
        wl_client_post_implementation_error(client, "an input method is already bound");
        return;
    }
    wl_resource_set_implementation(resource, NULL, method, method_resource_destroyed);
    method->method = resource;
}

struct input_method_v1 *input_method_v1_create(struct wl_display *display, const struct input_method_v1_host *host) {
    struct input_method_v1 *method = calloc(1, sizeof(*method));
    if (!method) return NULL;
    method->host = *host;
    method->global = wl_global_create(display, &zwp_input_method_v1_interface, 1, method, bind_global);
    if (!method->global) {
        free(method);
        return NULL;
    }
    return method;
}

void input_method_v1_destroy(struct input_method_v1 *method) {
    if (!method) return;
    if (method->context) {
        wl_resource_set_user_data(method->context, NULL);
    }
    if (method->method) {
        wl_resource_set_user_data(method->method, NULL);
    }
    wl_global_destroy(method->global);
    free(method);
}

bool input_method_v1_filter_global(const struct input_method_v1 *method, const struct wl_client *client,
        const struct wl_global *global, bool *visible) {
    if (!method || global != method->global) return false;
    *visible = method->host.authorized_client && client == method->host.authorized_client(method->host.data);
    return true;
}

bool input_method_v1_has_client(const struct input_method_v1 *method) {
    return method && method->method;
}

bool input_method_v1_active(const struct input_method_v1 *method) {
    return method && method->context;
}

bool input_method_v1_activate(struct input_method_v1 *method, uint32_t content_hint, uint32_t content_purpose,
        uint32_t serial) {
    if (!method || !method->method || method->context) return false;
    struct wl_client *client = wl_resource_get_client(method->method);
    struct wl_resource *context = wl_resource_create(client, &zwp_input_method_context_v1_interface,
        wl_resource_get_version(method->method), 0);
    if (!context) return false;
    wl_resource_set_implementation(context, &context_requests, method, context_destroyed);
    method->context = context;
    zwp_input_method_v1_send_activate(method->method, context);
    zwp_input_method_context_v1_send_content_type(context, content_hint, content_purpose);
    zwp_input_method_context_v1_send_commit_state(context, serial);
    return true;
}

void input_method_v1_update(struct input_method_v1 *method, const char *text, uint32_t cursor, uint32_t anchor,
        uint32_t serial) {
    if (!method || !method->context) return;
    zwp_input_method_context_v1_send_surrounding_text(method->context, text ? text : "", cursor, anchor);
    zwp_input_method_context_v1_send_commit_state(method->context, serial);
}

void input_method_v1_deactivate(struct input_method_v1 *method) {
    if (!method || !method->context) return;
    struct wl_resource *context = method->context;
    method->context = NULL;
    if (method->method) zwp_input_method_v1_send_deactivate(method->method, context);
    // Detach before the client's destroy request arrives so that does not report a close.
    wl_resource_set_user_data(context, NULL);
}
