#include "global_shortcuts.h"

#include <stdlib.h>
#include <sys/types.h>
#include <string.h>

#include "mytop-global-shortcuts-v1-server-protocol.h"

#define MODIFIER_MASK 0xfu
#define MAX_HELD 64

struct grab {
    uint32_t keysym, modifiers;
};

struct global_shortcuts {
    struct wl_global *global;
    struct global_shortcuts_host host;
    struct wl_resource *resource;       // the one bound host, or NULL
    struct grab *active, *pending;
    size_t active_count, pending_count;
    struct {
        uint32_t keycode, keysym;       // a key whose press went to the host
    } held[MAX_HELD];
    size_t held_count;
    bool reported_active;
};

static void discard_grabs(struct global_shortcuts *shortcuts) {
    free(shortcuts->active);
    free(shortcuts->pending);
    shortcuts->active = shortcuts->pending = NULL;
    shortcuts->active_count = shortcuts->pending_count = 0;
}

static bool is_locked(const struct global_shortcuts *shortcuts) {
    return shortcuts->host.locked && shortcuts->host.locked(shortcuts->host.data);
}

static void destroy_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void clear_grabs_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    struct global_shortcuts *shortcuts = wl_resource_get_user_data(resource);
    shortcuts->pending_count = 0;
}

static void add_grab_request(struct wl_client *client, struct wl_resource *resource,
        uint32_t keysym, uint32_t modifiers) {
    (void)client;
    struct global_shortcuts *shortcuts = wl_resource_get_user_data(resource);
    if (keysym == 0 || (modifiers & ~MODIFIER_MASK)) {
        wl_resource_post_error(resource, MYTOP_GLOBAL_SHORTCUTS_V1_ERROR_INVALID_GRAB,
            "a grab needs a key and known modifier bits");
        return;
    }
    if (shortcuts->pending_count >= GLOBAL_SHORTCUTS_MAX_GRABS) {
        wl_resource_post_error(resource, MYTOP_GLOBAL_SHORTCUTS_V1_ERROR_TOO_MANY_GRABS,
            "at most %d grabs are accepted", GLOBAL_SHORTCUTS_MAX_GRABS);
        return;
    }
    struct grab *grown = realloc(shortcuts->pending, (shortcuts->pending_count + 1) * sizeof(*grown));
    if (!grown) {
        wl_resource_post_no_memory(resource);
        return;
    }
    shortcuts->pending = grown;
    grown[shortcuts->pending_count++] = (struct grab){keysym, modifiers};
}

static void commit_grabs_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    struct global_shortcuts *shortcuts = wl_resource_get_user_data(resource);
    struct grab *copy = NULL;
    if (shortcuts->pending_count > 0) {
        copy = malloc(shortcuts->pending_count * sizeof(*copy));
        if (!copy) {
            wl_resource_post_no_memory(resource);
            return;
        }
        memcpy(copy, shortcuts->pending, shortcuts->pending_count * sizeof(*copy));
    }
    free(shortcuts->active);
    shortcuts->active = copy;
    shortcuts->active_count = shortcuts->pending_count;
}

static const struct mytop_global_shortcuts_v1_interface requests = {
    .destroy = destroy_request,
    .clear_grabs = clear_grabs_request,
    .add_grab = add_grab_request,
    .commit_grabs = commit_grabs_request,
};

static void resource_destroyed(struct wl_resource *resource) {
    struct global_shortcuts *shortcuts = wl_resource_get_user_data(resource);
    // A host that is gone owns nothing: every key goes to clients again.
    shortcuts->resource = NULL;
    shortcuts->held_count = 0;
    discard_grabs(shortcuts);
}

static void bind_global(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct global_shortcuts *shortcuts = data;
    if (!shortcuts->host.authorized_client || client != shortcuts->host.authorized_client(shortcuts->host.data)) {
        wl_client_post_implementation_error(client,
            "global shortcuts are restricted to the private desktop session");
        return;
    }
    if (shortcuts->resource) {
        wl_client_post_implementation_error(client, "global shortcuts already have a host");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client, &mytop_global_shortcuts_v1_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &requests, shortcuts, resource_destroyed);
    shortcuts->resource = resource;
    shortcuts->reported_active = !is_locked(shortcuts);
    mytop_global_shortcuts_v1_send_active(resource, shortcuts->reported_active);
}

struct global_shortcuts *global_shortcuts_create(struct wl_display *display,
        const struct global_shortcuts_host *host) {
    struct global_shortcuts *shortcuts = calloc(1, sizeof(*shortcuts));
    if (!shortcuts) {
        return NULL;
    }
    shortcuts->host = *host;
    shortcuts->global = wl_global_create(display, &mytop_global_shortcuts_v1_interface, 1, shortcuts, bind_global);
    if (!shortcuts->global) {
        free(shortcuts);
        return NULL;
    }
    return shortcuts;
}

void global_shortcuts_destroy(struct global_shortcuts *shortcuts) {
    if (!shortcuts) {
        return;
    }
    wl_global_destroy(shortcuts->global);
    if (shortcuts->resource) {
        wl_resource_set_user_data(shortcuts->resource, NULL);
        wl_resource_set_destructor(shortcuts->resource, NULL);
    }
    discard_grabs(shortcuts);
    free(shortcuts);
}

bool global_shortcuts_filter_global(const struct global_shortcuts *shortcuts,
        const struct wl_client *client, const struct wl_global *global, bool *visible) {
    if (!shortcuts || global != shortcuts->global) {
        return false;
    }
    *visible = shortcuts->host.authorized_client
        && client == shortcuts->host.authorized_client(shortcuts->host.data);
    return true;
}

static ssize_t held_index(const struct global_shortcuts *shortcuts, uint32_t keycode) {
    for (size_t i = 0; i < shortcuts->held_count; i++) {
        if (shortcuts->held[i].keycode == keycode) {
            return (ssize_t)i;
        }
    }
    return -1;
}

bool global_shortcuts_key(struct global_shortcuts *shortcuts, uint32_t time_msec,
        uint32_t keycode, uint32_t keysym, uint32_t modifiers, bool pressed) {
    if (!shortcuts || !shortcuts->resource) {
        return false;
    }
    const ssize_t held = held_index(shortcuts, keycode);
    if (!pressed) {
        // A release belongs to the host when it saw the press, even after a lock.
        if (held < 0) {
            return false;
        }
        shortcuts->held[held] = shortcuts->held[--shortcuts->held_count];
        mytop_global_shortcuts_v1_send_key(shortcuts->resource, time_msec, keycode, keysym, modifiers,
            MYTOP_GLOBAL_SHORTCUTS_V1_KEY_STATE_RELEASED);
        return true;
    }
    if (held >= 0) {
        // Auto-repeat of a key the host already owns stays with the host.
        mytop_global_shortcuts_v1_send_key(shortcuts->resource, time_msec, keycode, keysym, modifiers,
            MYTOP_GLOBAL_SHORTCUTS_V1_KEY_STATE_PRESSED);
        return true;
    }
    if (is_locked(shortcuts) || shortcuts->held_count >= MAX_HELD) {
        return false;
    }
    modifiers &= MODIFIER_MASK;
    for (size_t i = 0; i < shortcuts->active_count; i++) {
        if (shortcuts->active[i].keysym == keysym && shortcuts->active[i].modifiers == modifiers) {
            shortcuts->held[shortcuts->held_count].keycode = keycode;
            shortcuts->held[shortcuts->held_count++].keysym = keysym;
            mytop_global_shortcuts_v1_send_key(shortcuts->resource, time_msec, keycode, keysym, modifiers,
                MYTOP_GLOBAL_SHORTCUTS_V1_KEY_STATE_PRESSED);
            return true;
        }
    }
    return false;
}

void global_shortcuts_lock_changed(struct global_shortcuts *shortcuts) {
    if (!shortcuts || !shortcuts->resource) {
        return;
    }
    const bool active = !is_locked(shortcuts);
    if (active != shortcuts->reported_active) {
        shortcuts->reported_active = active;
        mytop_global_shortcuts_v1_send_active(shortcuts->resource, active);
    }
}

bool global_shortcuts_has_host(const struct global_shortcuts *shortcuts) {
    return shortcuts && shortcuts->resource;
}

void global_shortcuts_release_all(struct global_shortcuts *shortcuts, uint32_t time_msec) {
    if (!shortcuts) return;
    // The host hears the release of every key it holds, so it never keeps a press without one, and the slots free up
    // (tracker #1040, item 04).
    for (size_t i = 0; shortcuts->resource && i < shortcuts->held_count; i++) {
        mytop_global_shortcuts_v1_send_key(shortcuts->resource, time_msec, shortcuts->held[i].keycode,
            shortcuts->held[i].keysym, 0, MYTOP_GLOBAL_SHORTCUTS_V1_KEY_STATE_RELEASED);
    }
    shortcuts->held_count = 0;
}

size_t global_shortcuts_held(const struct global_shortcuts *shortcuts) {
    return shortcuts ? shortcuts->held_count : 0;
}
