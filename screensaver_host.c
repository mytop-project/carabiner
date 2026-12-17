#include "screensaver_host.h"

#include <stdlib.h>

#if defined(MYTOP_HAVE_LOGIND)

#include <errno.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <time.h>
#include <wlr/util/log.h>

#include "bus_call_log.h"

#define SS_SERVICE "org.freedesktop.ScreenSaver"
#define KDE_SERVICE "org.kde.screensaver"
#define SS_INTERFACE "org.freedesktop.ScreenSaver"
#define KDE_INTERFACE "org.kde.screensaver"
#define PATH_A "/ScreenSaver"
#define PATH_B "/org/freedesktop/ScreenSaver"
#define MAX_INHIBITIONS 256

#define POLICY_SERVICE "org.kde.Solid.PowerManagement.PolicyAgent"
#define POLICY_PATH "/org/kde/Solid/PowerManagement/PolicyAgent"
#define POLICY_INTERFACE "org.kde.Solid.PowerManagement.PolicyAgent"
#define POLICY_CHANGE_SCREEN_SETTINGS 4u

struct policy_call {
    struct policy_call *next;
    struct screensaver_host *host;
    sd_bus_slot *slot;
    bool released; // the inhibition ended before the agent answered
};

struct inhibition {
    uint32_t cookie;
    char *sender;
    struct policy_call *policy; // NULL once the agent holds nothing for us
    uint32_t policy_cookie;
    bool policy_known;
};

struct screensaver_host {
    struct wl_event_source *source;
    struct screensaver_host_callbacks callbacks;
    sd_bus *bus;
    sd_event *event;
    sd_bus_slot *slots[6];
    size_t slot_count;
    struct inhibition *inhibitions;
    size_t count;
    uint32_t next_cookie;
    struct policy_call *policy_calls;
    bool active, inhibited;
    time_t active_since;
    struct bus_call_log call_log;
    sd_bus_slot *call_log_slot;
};

static void update_inhibited(struct screensaver_host *host) {
    const bool now = host->count > 0;
    if (now != host->inhibited) {
        host->inhibited = now;
        if (host->callbacks.inhibit_changed) {
            host->callbacks.inhibit_changed(host->callbacks.data, now);
        }
    }
}

static void policy_call_free(struct policy_call *call) {
    struct screensaver_host *host = call->host;
    for (struct policy_call **link = &host->policy_calls; *link; link = &(*link)->next) {
        if (*link == call) {
            *link = call->next;
            break;
        }
    }
    sd_bus_slot_unref(call->slot);
    free(call);
}

static void release_policy(struct screensaver_host *host, uint32_t cookie) {
    sd_bus_call_method_async(host->bus, NULL, POLICY_SERVICE, POLICY_PATH, POLICY_INTERFACE,
        "ReleaseInhibition", NULL, NULL, "u", cookie);
}

static int policy_answered(sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    struct policy_call *call = userdata;
    struct screensaver_host *host = call->host;
    uint32_t cookie = 0;
    (void)error;
    const bool ok = sd_bus_message_is_method_error(reply, NULL) <= 0 && sd_bus_message_read(reply, "u", &cookie) >= 0;
    if (ok && call->released) {
        release_policy(host, cookie);
    } else if (ok) {
        for (size_t i = 0; i < host->count; i++) {
            if (host->inhibitions[i].policy == call) {
                host->inhibitions[i].policy_cookie = cookie;
                host->inhibitions[i].policy_known = true;
                host->inhibitions[i].policy = NULL;
                break;
            }
        }
    }
    // Power Devil may not be running; the compositor still holds the idle state.
    policy_call_free(call);
    return 0;
}

static void forward_inhibit(struct screensaver_host *host, struct inhibition *entry, const char *app,
        const char *reason) {
    struct policy_call *call = calloc(1, sizeof(*call));
    if (!call) return;
    call->host = host;
    if (sd_bus_call_method_async(host->bus, &call->slot, POLICY_SERVICE, POLICY_PATH, POLICY_INTERFACE,
            "AddInhibition", policy_answered, call, "uss", POLICY_CHANGE_SCREEN_SETTINGS, app, reason) < 0) {
        free(call);
        return;
    }
    call->next = host->policy_calls;
    host->policy_calls = call;
    entry->policy = call;
}

static void remove_inhibition(struct screensaver_host *host, size_t index) {
    struct inhibition *entry = &host->inhibitions[index];
    if (entry->policy) {
        entry->policy->released = true;
    } else if (entry->policy_known) {
        release_policy(host, entry->policy_cookie);
    }
    free(entry->sender);
    host->inhibitions[index] = host->inhibitions[--host->count];
    update_inhibited(host);
}

static int method_inhibit(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct screensaver_host *host = userdata;
    const char *app = "", *reason = "";
    if (sd_bus_message_read(m, "ss", &app, &reason) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected two strings");
    }
    // Always set on a real bus; a direct peer connection (the tests) has none.
    const char *sender = sd_bus_message_get_sender(m);
    if (!sender) sender = "";
    if (host->count >= MAX_INHIBITIONS) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_LIMITS_EXCEEDED, "Too many inhibitions");
    }
    struct inhibition *grown = realloc(host->inhibitions, (host->count + 1) * sizeof(*grown));
    char *owner = strdup(sender);
    if (!grown || !owner) {
        free(owner);
        if (grown) host->inhibitions = grown;
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_NO_MEMORY, "Out of memory");
    }
    host->inhibitions = grown;
    struct inhibition *entry = &host->inhibitions[host->count++];
    memset(entry, 0, sizeof(*entry));
    entry->cookie = ++host->next_cookie;
    entry->sender = owner;
    forward_inhibit(host, entry, app, reason);
    const uint32_t cookie = entry->cookie;
    update_inhibited(host);
    return sd_bus_reply_method_return(m, "u", cookie) < 0 ? -EIO : 1;
}

static int method_uninhibit(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct screensaver_host *host = userdata;
    uint32_t cookie = 0;
    if (sd_bus_message_read(m, "u", &cookie) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a cookie");
    }
    const char *sender = sd_bus_message_get_sender(m);
    if (!sender) sender = "";
    for (size_t i = 0; i < host->count; i++) {
        // Only the client that took an inhibition may end it.
        if (host->inhibitions[i].cookie == cookie && !strcmp(host->inhibitions[i].sender, sender)) {
            remove_inhibition(host, i);
            break;
        }
    }
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static int method_lock(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct screensaver_host *host = userdata;
    if (host->callbacks.lock) host->callbacks.lock(host->callbacks.data);
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static int method_activity(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct screensaver_host *host = userdata;
    if (host->callbacks.activity) host->callbacks.activity(host->callbacks.data);
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static int method_get_active(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct screensaver_host *host = userdata;
    return sd_bus_reply_method_return(m, "b", (int)host->active) < 0 ? -EIO : 1;
}

static int method_set_active(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct screensaver_host *host = userdata;
    int enable = 0;
    if (sd_bus_message_read(m, "b", &enable) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a boolean");
    }
    // Locking can be requested; unlocking never can, only authentication does.
    const bool accepted = enable && host->callbacks.lock;
    if (accepted) host->callbacks.lock(host->callbacks.data);
    return sd_bus_reply_method_return(m, "b", (int)accepted) < 0 ? -EIO : 1;
}

static int method_get_active_time(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct screensaver_host *host = userdata;
    uint32_t seconds = 0;
    if (host->active) {
        const time_t now = time(NULL);
        seconds = now > host->active_since ? (uint32_t)(now - host->active_since) : 0;
    }
    return sd_bus_reply_method_return(m, "u", seconds) < 0 ? -EIO : 1;
}

static int method_get_idle_time(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct screensaver_host *host = userdata;
    const uint64_t ms = host->callbacks.idle_ms ? host->callbacks.idle_ms(host->callbacks.data) : 0;
    return sd_bus_reply_method_return(m, "u", (uint32_t)(ms / 1000)) < 0 ? -EIO : 1;
}

// Throttling is advisory and nothing here renders screensavers, so it is
// accepted and has no effect.
static int method_throttle(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct screensaver_host *host = userdata;
    const char *app, *reason;
    if (sd_bus_message_read(m, "ss", &app, &reason) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected two strings");
    }
    return sd_bus_reply_method_return(m, "u", ++host->next_cookie) < 0 ? -EIO : 1;
}

static int method_unthrottle(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    (void)userdata;
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

#define SS_METHODS \
    SD_BUS_METHOD("Lock", "", "", method_lock, 0), \
    SD_BUS_METHOD("SimulateUserActivity", "", "", method_activity, 0), \
    SD_BUS_METHOD("GetActive", "", "b", method_get_active, 0), \
    SD_BUS_METHOD("GetActiveTime", "", "u", method_get_active_time, 0), \
    SD_BUS_METHOD("GetSessionIdleTime", "", "u", method_get_idle_time, 0), \
    SD_BUS_METHOD("SetActive", "b", "b", method_set_active, 0), \
    SD_BUS_METHOD("Inhibit", "ss", "u", method_inhibit, 0), \
    SD_BUS_METHOD("UnInhibit", "u", "", method_uninhibit, 0), \
    SD_BUS_METHOD("Throttle", "ss", "u", method_throttle, 0), \
    SD_BUS_METHOD("UnThrottle", "u", "", method_unthrottle, 0), \
    SD_BUS_SIGNAL("ActiveChanged", "b", 0)

static const sd_bus_vtable freedesktop_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SS_METHODS,
    SD_BUS_VTABLE_END,
};

static const sd_bus_vtable kde_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SS_METHODS,
    SD_BUS_VTABLE_END,
};

static int name_owner_changed(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct screensaver_host *host = userdata;
    const char *name, *old_owner, *new_owner;
    if (sd_bus_message_read(m, "sss", &name, &old_owner, &new_owner) < 0 || *new_owner) {
        return 0;
    }
    for (size_t i = host->count; i-- > 0;) {
        if (!strcmp(host->inhibitions[i].sender, name)) {
            remove_inhibition(host, i);
        }
    }
    return 0;
}

static int bus_ready(int fd, uint32_t mask, void *data) {
    (void)fd;
    (void)mask;
    struct screensaver_host *host = data;
    while (sd_event_run(host->event, 0) > 0) {
    }
    return 0;
}

static bool add_slot(struct screensaver_host *host, int result, sd_bus_slot *slot) {
    if (result < 0 || host->slot_count >= sizeof(host->slots) / sizeof(host->slots[0])) {
        sd_bus_slot_unref(slot);
        return false;
    }
    host->slots[host->slot_count++] = slot;
    return true;
}

struct screensaver_host *screensaver_host_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        const struct screensaver_host_callbacks *callbacks) {
    struct screensaver_host *host = calloc(1, sizeof(*host));
    if (!host) return NULL;
    host->bus = sd_bus_ref(sd_bus_handle);
    if (callbacks) host->callbacks = *callbacks;
    sd_bus_slot *slot = NULL;
    int r = 0;
    bool ok = sd_event_new(&host->event) >= 0 && sd_bus_attach_event(host->bus, host->event, 0) >= 0;
    if (ok) {
        r = sd_bus_add_object_vtable(host->bus, &slot, PATH_A, SS_INTERFACE, freedesktop_vtable, host);
        ok = add_slot(host, r, slot);
    }
    if (ok) {
        slot = NULL;
        r = sd_bus_add_object_vtable(host->bus, &slot, PATH_B, SS_INTERFACE, freedesktop_vtable, host);
        ok = add_slot(host, r, slot);
    }
    if (ok) {
        slot = NULL;
        r = sd_bus_add_object_vtable(host->bus, &slot, PATH_A, KDE_INTERFACE, kde_vtable, host);
        ok = add_slot(host, r, slot);
    }
    if (ok) {
        slot = NULL;
        r = sd_bus_match_signal(host->bus, &slot, "org.freedesktop.DBus", "/org/freedesktop/DBus",
            "org.freedesktop.DBus", "NameOwnerChanged", name_owner_changed, host);
        ok = add_slot(host, r, slot);
    }
    if (!ok) {
        screensaver_host_destroy(host);
        return NULL;
    }
    bus_call_log_init(&host->call_log, SS_SERVICE, host->bus, &host->call_log_slot);
    host->source = wl_event_loop_add_fd(loop, sd_event_get_fd(host->event), WL_EVENT_READABLE, bus_ready, host);
    if (!host->source) {
        screensaver_host_destroy(host);
        return NULL;
    }
    bus_ready(-1, 0, host);
    return host;
}

struct screensaver_host *screensaver_host_create(struct wl_event_loop *loop,
        const struct screensaver_host_callbacks *callbacks) {
    sd_bus *bus = NULL;
    int r = sd_bus_open_user(&bus);
    if (r < 0) {
        wlr_log(WLR_INFO, "No session bus for the " SS_SERVICE " service: %s", strerror(-r));
        return NULL;
    }
    struct screensaver_host *host = screensaver_host_create_on_bus(loop, bus, callbacks);
    if (!host) {
        sd_bus_flush_close_unref(bus);
        return NULL;
    }
    r = sd_bus_request_name(host->bus, SS_SERVICE, 0);
    sd_bus_unref(bus);
    if (r < 0) {
        wlr_log(WLR_INFO, "Not serving " SS_SERVICE " (%s); another process may own it", strerror(-r));
        screensaver_host_destroy(host);
        return NULL;
    }
    // Older KDE applications call the KDE name. It is optional.
    if (sd_bus_request_name(host->bus, KDE_SERVICE, 0) < 0) {
        wlr_log(WLR_INFO, "Not serving " KDE_SERVICE "; another process may own it");
    }
    wlr_log(WLR_INFO, "Serving " SS_SERVICE " on the session bus");
    return host;
}

void screensaver_host_destroy(struct screensaver_host *host) {
    if (!host) return;
    if (host->source) wl_event_source_remove(host->source);
    while (host->policy_calls) {
        policy_call_free(host->policy_calls);
    }
    for (size_t i = 0; i < host->slot_count; i++) {
        sd_bus_slot_unref(host->slots[i]);
    }
    sd_bus_slot_unref(host->call_log_slot);
    bus_call_log_finish(&host->call_log);
    for (size_t i = 0; i < host->count; i++) {
        if (host->inhibitions[i].policy_known && host->bus) {
            release_policy(host, host->inhibitions[i].policy_cookie);
        }
        free(host->inhibitions[i].sender);
    }
    free(host->inhibitions);
    if (host->bus) {
        sd_bus_detach_event(host->bus);
        sd_bus_flush_close_unref(host->bus);
    }
    sd_event_unref(host->event);
    free(host);
}

void screensaver_host_set_active(struct screensaver_host *host, bool active) {
    if (!host || host->active == active) return;
    host->active = active;
    host->active_since = time(NULL);
    const int value = active;
    sd_bus_emit_signal(host->bus, PATH_A, SS_INTERFACE, "ActiveChanged", "b", value);
    sd_bus_emit_signal(host->bus, PATH_B, SS_INTERFACE, "ActiveChanged", "b", value);
    sd_bus_emit_signal(host->bus, PATH_A, KDE_INTERFACE, "ActiveChanged", "b", value);
}

bool screensaver_host_inhibited(const struct screensaver_host *host) {
    return host && host->inhibited;
}

#else // !MYTOP_HAVE_LOGIND

struct screensaver_host *screensaver_host_create(struct wl_event_loop *loop,
        const struct screensaver_host_callbacks *callbacks) {
    (void)loop;
    (void)callbacks;
    return NULL;
}

struct screensaver_host *screensaver_host_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        const struct screensaver_host_callbacks *callbacks) {
    (void)loop;
    (void)sd_bus_handle;
    (void)callbacks;
    return NULL;
}

void screensaver_host_destroy(struct screensaver_host *host) {
    (void)host;
}

void screensaver_host_set_active(struct screensaver_host *host, bool active) {
    (void)host;
    (void)active;
}

bool screensaver_host_inhibited(const struct screensaver_host *host) {
    (void)host;
    return false;
}

#endif
