#include "virtual_keyboard.h"

#include <stdlib.h>

#include "mytop-virtual-keyboard-v1-server-protocol.h"

struct virtual_keyboard {
    struct wl_global *global;
    struct virtual_keyboard_host host;
    struct wl_list resources;
    bool available, enabled, forced, shown, supports_text_input;
    bool active, visible;
};

static void recompute(struct virtual_keyboard *keyboard) {
    if (!keyboard->available || !keyboard->enabled) {
        keyboard->forced = false;
    }
    const bool active = keyboard->available && keyboard->enabled
        && (keyboard->supports_text_input || keyboard->forced);
    if (!active) {
        keyboard->shown = false;
    }
    keyboard->active = active;
    keyboard->visible = keyboard->shown;
}

static void send_state(const struct virtual_keyboard *keyboard, struct wl_resource *resource) {
    mytop_virtual_keyboard_v1_send_state(resource, keyboard->available, keyboard->enabled,
        keyboard->active, keyboard->visible, keyboard->supports_text_input);
}

static void broadcast(struct virtual_keyboard *keyboard) {
    struct wl_resource *resource;
    wl_resource_for_each(resource, &keyboard->resources) {
        send_state(keyboard, resource);
    }
}

// Applies a change from any source and tells the shell if the state moved.
static void update(struct virtual_keyboard *keyboard, bool available, bool enabled, bool forced,
        bool shown, bool supports) {
    const bool before[] = {keyboard->available, keyboard->enabled, keyboard->active,
        keyboard->visible, keyboard->supports_text_input};
    keyboard->available = available;
    keyboard->enabled = enabled;
    keyboard->forced = forced;
    keyboard->shown = shown;
    keyboard->supports_text_input = supports;
    recompute(keyboard);
    const bool after[] = {keyboard->available, keyboard->enabled, keyboard->active,
        keyboard->visible, keyboard->supports_text_input};
    for (size_t i = 0; i < sizeof(after) / sizeof(after[0]); i++) {
        if (before[i] != after[i]) {
            broadcast(keyboard);
            return;
        }
    }
}

static void destroy_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

#define STATE(resource) struct virtual_keyboard *keyboard = wl_resource_get_user_data(resource)

static void set_available_request(struct wl_client *client, struct wl_resource *resource, uint32_t value) {
    (void)client;
    STATE(resource);
    update(keyboard, value, keyboard->enabled, keyboard->forced, keyboard->shown, keyboard->supports_text_input);
}

static void set_enabled_request(struct wl_client *client, struct wl_resource *resource, uint32_t value) {
    (void)client;
    STATE(resource);
    update(keyboard, keyboard->available, value, keyboard->forced, keyboard->shown, keyboard->supports_text_input);
}

static void force_activate_request(struct wl_client *client, struct wl_resource *resource, uint32_t value) {
    (void)client;
    STATE(resource);
    update(keyboard, keyboard->available, keyboard->enabled, value, keyboard->shown, keyboard->supports_text_input);
}

static void set_visible_request(struct wl_client *client, struct wl_resource *resource, uint32_t value) {
    (void)client;
    STATE(resource);
    update(keyboard, keyboard->available, keyboard->enabled, keyboard->forced, value, keyboard->supports_text_input);
}

static const struct mytop_virtual_keyboard_v1_interface requests = {
    .destroy = destroy_request,
    .set_available = set_available_request,
    .set_enabled = set_enabled_request,
    .force_activate = force_activate_request,
    .set_visible = set_visible_request,
};

static void resource_destroyed(struct wl_resource *resource) {
    wl_list_remove(wl_resource_get_link(resource));
}

static void bind_global(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct virtual_keyboard *keyboard = data;
    if (!keyboard->host.authorized_client || client != keyboard->host.authorized_client(keyboard->host.data)) {
        wl_client_post_implementation_error(client, "the virtual keyboard is restricted to the private desktop session");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client, &mytop_virtual_keyboard_v1_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &requests, keyboard, resource_destroyed);
    wl_list_insert(&keyboard->resources, wl_resource_get_link(resource));
    send_state(keyboard, resource);
}

struct virtual_keyboard *virtual_keyboard_create(struct wl_display *display,
        const struct virtual_keyboard_host *host) {
    struct virtual_keyboard *keyboard = calloc(1, sizeof(*keyboard));
    if (!keyboard) {
        return NULL;
    }
    keyboard->host = *host;
    wl_list_init(&keyboard->resources);
    keyboard->global = wl_global_create(display, &mytop_virtual_keyboard_v1_interface, 1, keyboard, bind_global);
    if (!keyboard->global) {
        free(keyboard);
        return NULL;
    }
    return keyboard;
}

void virtual_keyboard_destroy(struct virtual_keyboard *keyboard) {
    if (!keyboard) {
        return;
    }
    struct wl_resource *resource, *next;
    wl_resource_for_each_safe(resource, next, &keyboard->resources) {
        wl_resource_set_destructor(resource, NULL);
        wl_resource_set_user_data(resource, NULL);
        wl_list_remove(wl_resource_get_link(resource));
        wl_list_init(wl_resource_get_link(resource));
    }
    wl_global_destroy(keyboard->global);
    free(keyboard);
}

bool virtual_keyboard_filter_global(const struct virtual_keyboard *keyboard,
        const struct wl_client *client, const struct wl_global *global, bool *visible) {
    if (!keyboard || global != keyboard->global) {
        return false;
    }
    *visible = keyboard->host.authorized_client
        && client == keyboard->host.authorized_client(keyboard->host.data);
    return true;
}

void virtual_keyboard_set_client_supports_text_input(struct virtual_keyboard *keyboard, bool supported) {
    if (!keyboard) {
        return;
    }
    update(keyboard, keyboard->available, keyboard->enabled, keyboard->forced, keyboard->shown, supported);
}

bool virtual_keyboard_active(const struct virtual_keyboard *keyboard) {
    return keyboard->active;
}

bool virtual_keyboard_visible(const struct virtual_keyboard *keyboard) {
    return keyboard->visible;
}
