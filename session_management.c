// SPDX-License-Identifier: GPL-3.0-only
#include "session_management.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "xdg-session-management-v1-server-protocol.h"

#define SAVE_DELAY_MS 1000

struct session_management {
    struct wl_display *display;
    struct wl_global *global;
    struct session_management_host host;
    struct session_store *store;
    char path[4096];
    bool has_path;
    bool dirty;
    struct wl_event_source *save_timer;
    struct wl_list sessions;  // app_session.link
};

struct app_session {
    struct session_management *manager;
    struct wl_resource *resource;
    char owner[SESSION_OWNER_MAX + 1];
    char id[SESSION_ID_LENGTH + 1];
    bool replaced;
    struct wl_list link;
    struct wl_list toplevels;  // toplevel_session.link
};

struct toplevel_session {
    struct app_session *session;  // NULL once inert
    struct wl_resource *resource;
    void *toplevel;               // NULL once the xdg_toplevel is gone
    char *name;
    bool restore_pending;         // restore_toplevel asked, initial commit not yet seen
    bool restored;                // the initial commit restored it; `state` waits for the map
    struct session_window_state state;
    struct wl_listener toplevel_destroy;
    struct wl_list link;          // in session->toplevels, or an empty list once inert
};

static struct app_session *live_session(struct app_session *session) {
    return session && !session->replaced ? session : NULL;
}

static void changed(struct session_management *manager) {
    manager->dirty = true;
    if (manager->save_timer) wl_event_source_timer_update(manager->save_timer, SAVE_DELAY_MS);
}

void session_management_flush(struct session_management *manager) {
    if (!manager || !manager->dirty) return;
    if (manager->has_path && session_store_save(manager->store, manager->path)) {
        manager->dirty = false;
    }
}

static int save_soon(void *data) {
    session_management_flush(data);
    return 0;
}

static void make_inert(struct toplevel_session *toplevel) {
    if (toplevel->session) {
        wl_list_remove(&toplevel->link);
        wl_list_init(&toplevel->link);
        toplevel->session = NULL;
    }
    toplevel->restore_pending = false;
    toplevel->restored = false;
}

static void forget_toplevel(struct toplevel_session *toplevel) {
    if (toplevel->toplevel) {
        wl_list_remove(&toplevel->toplevel_destroy.link);
        toplevel->toplevel = NULL;
    }
}

static void store_state(struct toplevel_session *toplevel, const struct session_window_state *state) {
    struct app_session *session = live_session(toplevel->session);
    if (!session) return;
    if (session_store_put(session->manager->store, session->owner, session->id, toplevel->name, state,
            time(NULL))) {
        changed(session->manager);
    }
}

// KWin saves a toplevel's state when its role goes away (XdgToplevelWindow::handleRoleDestroyed).
// This runs before the compositor's own handling of that destruction, so the window is still there.
static void toplevel_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct toplevel_session *toplevel = wl_container_of(listener, toplevel, toplevel_destroy);
    struct app_session *session = live_session(toplevel->session);
    struct session_window_state state;
    if (session && session->manager->host.capture
            && session->manager->host.capture(session->manager->host.data, toplevel->toplevel, &state)) {
        store_state(toplevel, &state);
    }
    wl_list_remove(&toplevel->toplevel_destroy.link);
    toplevel->toplevel = NULL;
    make_inert(toplevel);
}

static struct toplevel_session *find_by_toplevel(struct session_management *manager, void *key) {
    if (!key) return NULL;
    struct app_session *session;
    wl_list_for_each(session, &manager->sessions, link) {
        struct toplevel_session *toplevel;
        wl_list_for_each(toplevel, &session->toplevels, link) {
            if (toplevel->toplevel == key) return toplevel;
        }
    }
    return NULL;
}

static struct toplevel_session *find_by_name(struct app_session *session, const char *name) {
    struct toplevel_session *toplevel;
    wl_list_for_each(toplevel, &session->toplevels, link) {
        if (strcmp(toplevel->name, name) == 0) return toplevel;
    }
    return NULL;
}

// xdg_toplevel_session_v1

static void toplevel_session_resource_destroy(struct wl_resource *resource) {
    struct toplevel_session *toplevel = wl_resource_get_user_data(resource);
    if (!toplevel) return;
    make_inert(toplevel);
    forget_toplevel(toplevel);
    free(toplevel->name);
    free(toplevel);
}

static void toplevel_session_destroy(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void toplevel_session_rename(struct wl_client *client, struct wl_resource *resource, const char *name) {
    (void)client;
    struct toplevel_session *toplevel = wl_resource_get_user_data(resource);
    if (!session_valid_utf8(name, SESSION_NAME_MAX)) {
        wl_resource_post_error(resource, XDG_SESSION_V1_ERROR_INVALID_NAME, "the name is not valid UTF-8");
        return;
    }
    struct app_session *session = live_session(toplevel->session);
    if (session) {
        struct toplevel_session *other = find_by_name(session, name);
        if ((other && other != toplevel)
                || (strcmp(toplevel->name, name) != 0
                    && session_store_contains(session->manager->store, session->owner, session->id, name))) {
            wl_resource_post_error(resource, XDG_SESSION_V1_ERROR_NAME_IN_USE, "name already in use");
            return;
        }
    }
    if (strcmp(toplevel->name, name) == 0) return;
    char *copy = strdup(name);
    if (!copy) {
        wl_resource_post_no_memory(resource);
        return;
    }
    if (session && session_store_rename(session->manager->store, session->owner, session->id, toplevel->name, name)) {
        changed(session->manager);
    }
    free(toplevel->name);
    toplevel->name = copy;
}

static const struct xdg_toplevel_session_v1_interface toplevel_session_implementation = {
    .destroy = toplevel_session_destroy,
    .rename = toplevel_session_rename,
};

// xdg_session_v1

static void session_resource_destroy(struct wl_resource *resource) {
    struct app_session *session = wl_resource_get_user_data(resource);
    if (!session) return;
    struct toplevel_session *toplevel, *next;
    wl_list_for_each_safe(toplevel, next, &session->toplevels, link) {
        make_inert(toplevel);
    }
    wl_list_remove(&session->link);
    free(session);
}

static void session_destroy(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void session_remove(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    struct app_session *session = live_session(wl_resource_get_user_data(resource));
    if (session && session_store_remove_session(session->manager->store, session->owner, session->id)) {
        changed(session->manager);
    }
    wl_resource_destroy(resource);
}

static void add_or_restore(struct wl_client *client, struct wl_resource *resource, uint32_t id,
        struct wl_resource *toplevel_resource, const char *name, bool restore) {
    struct app_session *owner_session = wl_resource_get_user_data(resource);
    if (!owner_session) return;  // the compositor is shutting down
    struct session_management *manager = owner_session->manager;
    if (!session_valid_utf8(name, SESSION_NAME_MAX)) {
        wl_resource_post_error(resource, XDG_SESSION_V1_ERROR_INVALID_NAME, "the name is not valid UTF-8");
        return;
    }
    void *key = manager->host.toplevel(manager->host.data, toplevel_resource);
    if (key && find_by_toplevel(manager, key)) {
        wl_resource_post_error(resource, XDG_SESSION_V1_ERROR_ALREADY_ADDED, "the xdg_toplevel already has a session");
        return;
    }
    struct app_session *session = live_session(owner_session);
    if (session && find_by_name(session, name)) {
        wl_resource_post_error(resource, XDG_SESSION_V1_ERROR_NAME_IN_USE, "the toplevel name is already used");
        return;
    }
    if (restore && key && manager->host.committed(manager->host.data, key)) {
        wl_resource_post_error(resource, XDG_SESSION_V1_ERROR_ALREADY_MAPPED, "the xdg_toplevel is already initialized");
        return;
    }
    struct toplevel_session *toplevel = calloc(1, sizeof(*toplevel));
    char *copy = toplevel ? strdup(name) : NULL;
    struct wl_resource *created = copy
        ? wl_resource_create(client, &xdg_toplevel_session_v1_interface, wl_resource_get_version(resource), id)
        : NULL;
    if (!created) {
        free(copy);
        free(toplevel);
        wl_client_post_no_memory(client);
        return;
    }
    toplevel->resource = created;
    toplevel->name = copy;
    wl_list_init(&toplevel->link);
    wl_resource_set_implementation(created, &toplevel_session_implementation, toplevel,
        toplevel_session_resource_destroy);
    if (key) {
        toplevel->toplevel = key;
        toplevel->toplevel_destroy.notify = toplevel_destroyed;
        wl_resource_add_destroy_listener(toplevel_resource, &toplevel->toplevel_destroy);
    }
    if (!session || !key) return;  // inert from the start
    toplevel->session = session;
    wl_list_insert(&session->toplevels, &toplevel->link);
    if (restore) {
        toplevel->restore_pending = true;
    } else if (session_store_remove_window(manager->store, session->owner, session->id, name)) {
        // add_toplevel starts from nothing: whatever was stored under the name is dropped (KWin too).
        changed(manager);
    }
}

static void session_add_toplevel(struct wl_client *client, struct wl_resource *resource, uint32_t id,
        struct wl_resource *toplevel, const char *name) {
    add_or_restore(client, resource, id, toplevel, name, false);
}

static void session_restore_toplevel(struct wl_client *client, struct wl_resource *resource, uint32_t id,
        struct wl_resource *toplevel, const char *name) {
    add_or_restore(client, resource, id, toplevel, name, true);
}

static void session_remove_toplevel(struct wl_client *client, struct wl_resource *resource, const char *name) {
    (void)client;
    struct app_session *session = live_session(wl_resource_get_user_data(resource));
    if (!session) return;
    struct toplevel_session *toplevel = find_by_name(session, name);
    if (session_store_remove_window(session->manager->store, session->owner, session->id, name)) {
        changed(session->manager);
    }
    if (toplevel) make_inert(toplevel);
}

static const struct xdg_session_v1_interface session_implementation = {
    .destroy = session_destroy,
    .remove = session_remove,
    .add_toplevel = session_add_toplevel,
    .restore_toplevel = session_restore_toplevel,
    .remove_toplevel = session_remove_toplevel,
};

// xdg_session_manager_v1

static void manager_destroy(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static struct app_session *session_in_use(struct session_management *manager, const char *owner, const char *id) {
    struct app_session *session;
    wl_list_for_each(session, &manager->sessions, link) {
        if (!session->replaced && strcmp(session->id, id) == 0 && strcmp(session->owner, owner) == 0) {
            return session;
        }
    }
    return NULL;
}

static void manager_get_session(struct wl_client *client, struct wl_resource *resource, uint32_t id,
        uint32_t reason, const char *session_id) {
    struct session_management *manager = wl_resource_get_user_data(resource);
    if (reason < XDG_SESSION_MANAGER_V1_REASON_LAUNCH || reason > XDG_SESSION_MANAGER_V1_REASON_SESSION_RESTORE) {
        wl_resource_post_error(resource, XDG_SESSION_MANAGER_V1_ERROR_INVALID_REASON, "invalid reason %u", reason);
        return;
    }
    if (session_id && !session_valid_utf8(session_id, SESSION_NAME_MAX)) {
        wl_resource_post_error(resource, XDG_SESSION_MANAGER_V1_ERROR_INVALID_SESSION_ID,
            "the session id is not valid UTF-8");
        return;
    }
    char owner[SESSION_OWNER_MAX + 1] = "host";
    if (manager->host.owner) manager->host.owner(manager->host.data, client, owner, sizeof(owner));
    if (!session_valid_utf8(owner, SESSION_OWNER_MAX) || !*owner) {
        wl_client_post_implementation_error(client, "no session owner");
        return;
    }

    // An id is honoured only if this compositor made it for the same owner, and it is either in use or
    // holds windows. Anything else counts as asking for a new session (the protocol's "treated as NULL").
    struct app_session *in_use = NULL;
    bool known = false;
    if (session_id && session_valid_id(session_id)) {
        in_use = session_in_use(manager, owner, session_id);
        known = in_use || session_store_has_session(manager->store, owner, session_id);
    }
    if (in_use && wl_resource_get_client(in_use->resource) == client) {
        wl_resource_post_error(resource, XDG_SESSION_MANAGER_V1_ERROR_IN_USE, "the session is already in use");
        return;
    }

    struct app_session *session = calloc(1, sizeof(*session));
    struct wl_resource *created = session
        ? wl_resource_create(client, &xdg_session_v1_interface, wl_resource_get_version(resource), id)
        : NULL;
    if (!created) {
        free(session);
        wl_client_post_no_memory(client);
        return;
    }
    session->manager = manager;
    session->resource = created;
    strcpy(session->owner, owner);
    wl_list_init(&session->toplevels);
    if (known) {
        strcpy(session->id, session_id);
    } else if (!session_new_id(session->id)) {
        wl_resource_destroy(created);  // not yet in any list: the destructor is not set
        free(session);
        wl_client_post_implementation_error(client, "no randomness for a session id");
        return;
    }
    wl_resource_set_implementation(created, &session_implementation, session, session_resource_destroy);
    wl_list_insert(&manager->sessions, &session->link);

    if (in_use) {
        // The session has been taken over by another client: the old one goes inert.
        in_use->replaced = true;
        struct toplevel_session *toplevel, *next;
        wl_list_for_each_safe(toplevel, next, &in_use->toplevels, link) make_inert(toplevel);
        xdg_session_v1_send_replaced(in_use->resource);
    }
    if (known && session_store_has_session(manager->store, owner, session->id)) {
        xdg_session_v1_send_restored(created);
    } else {
        xdg_session_v1_send_created(created, session->id);
    }
}

static const struct xdg_session_manager_v1_interface manager_implementation = {
    .destroy = manager_destroy,
    .get_session = manager_get_session,
};

static void manager_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &xdg_session_manager_v1_interface, (int)version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &manager_implementation, data, NULL);
}

struct session_management *session_management_create(struct wl_display *display,
        const struct session_management_host *host, const char *store_path) {
    if (!host || !host->toplevel || !host->committed) return NULL;
    struct session_management *manager = calloc(1, sizeof(*manager));
    if (!manager) return NULL;
    manager->display = display;
    manager->host = *host;
    wl_list_init(&manager->sessions);
    manager->store = session_store_create();
    if (!manager->store) {
        free(manager);
        return NULL;
    }
    if (store_path) {
        const size_t length = strlen(store_path);
        manager->has_path = store_path[0] == '/' && length < sizeof(manager->path);
        if (manager->has_path) memcpy(manager->path, store_path, length + 1);
    } else {
        manager->has_path = session_store_path(manager->path, sizeof(manager->path));
    }
    if (manager->has_path) session_store_load(manager->store, manager->path);
    manager->save_timer = wl_event_loop_add_timer(wl_display_get_event_loop(display), save_soon, manager);
    manager->global = wl_global_create(display, &xdg_session_manager_v1_interface, 1, manager, manager_bind);
    if (!manager->global) {
        if (manager->save_timer) wl_event_source_remove(manager->save_timer);
        session_store_destroy(manager->store);
        free(manager);
        return NULL;
    }
    return manager;
}

bool session_management_initial_commit(struct session_management *manager, void *toplevel_key,
        struct session_window_state *state) {
    if (!manager) return false;
    struct toplevel_session *toplevel = find_by_toplevel(manager, toplevel_key);
    if (!toplevel || !toplevel->restore_pending) return false;
    toplevel->restore_pending = false;
    struct app_session *session = live_session(toplevel->session);
    if (!session || !session_store_lookup(manager->store, session->owner, session->id, toplevel->name, &toplevel->state)) {
        return false;  // unknown name: the same as add_toplevel, no event
    }
    toplevel->restored = true;
    *state = toplevel->state;
    xdg_toplevel_session_v1_send_restored(toplevel->resource);
    return true;
}

bool session_management_take_restored(struct session_management *manager, void *toplevel_key,
        struct session_window_state *state) {
    if (!manager) return false;
    struct toplevel_session *toplevel = find_by_toplevel(manager, toplevel_key);
    if (!toplevel || !toplevel->restored) return false;
    toplevel->restored = false;
    *state = toplevel->state;
    return true;
}

void session_management_record(struct session_management *manager, void *toplevel_key,
        const struct session_window_state *state) {
    if (!manager) return;
    struct toplevel_session *toplevel = find_by_toplevel(manager, toplevel_key);
    if (toplevel) store_state(toplevel, state);
}

void session_management_destroy(struct session_management *manager) {
    if (!manager) return;
    session_management_flush(manager);
    wl_global_destroy(manager->global);
    struct app_session *session, *next_session;
    wl_list_for_each_safe(session, next_session, &manager->sessions, link) {
        struct toplevel_session *toplevel, *next;
        wl_list_for_each_safe(toplevel, next, &session->toplevels, link) {
            make_inert(toplevel);
            forget_toplevel(toplevel);
        }
        wl_list_remove(&session->link);
        wl_list_init(&session->link);
        wl_resource_set_user_data(session->resource, NULL);
        free(session);
    }
    if (manager->save_timer) wl_event_source_remove(manager->save_timer);
    session_store_destroy(manager->store);
    free(manager);
}
