#include "lock_logind.h"

#include <stdlib.h>
#include <wlr/util/log.h>

#if defined(MYTOP_HAVE_LOGIND)
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <systemd/sd-login.h>
#include <unistd.h>

#define LOGIN1 "org.freedesktop.login1"
#define SESSION_INTERFACE LOGIN1 ".Session"
#define SESSIONS_PATH "/org/freedesktop/login1/session"
#define DBUS "org.freedesktop.DBus"
#define DBUS_PATH "/org/freedesktop/DBus"
#define RETRY_INITIAL_MS 1000
#define RETRY_MAX_MS 16000

struct lock_logind {
    struct wl_event_loop *loop;
    struct lock_logind_callbacks callbacks;
    sd_bus *bus;
    sd_event *event;
    struct wl_event_source *source, *timer;
    sd_bus_slot *lock_slot, *unlock_slot, *owner_slot;
    sd_bus_slot *owner_request, *hint_request, *read_request;
    char *session_path, *owner;
    // logind's well-known name on the system bus; NULL on a direct connection.
    const char *destination;
    // The system bus, with logind's owner followed and reconnects; false for a bus the caller holds.
    bool system;
    bool match_failed;
    // The compositor's state, and what logind was last told.
    bool locked_known, locked;
    bool sent_known, sent;
    int retry_ms;
};

static bool from_logind(const struct lock_logind *lock, sd_bus_message *message) {
    const char *sender = sd_bus_message_get_sender(message);
    return lock->owner && sender && strcmp(sender, lock->owner) == 0;
}

static int hint_reply(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct lock_logind *lock = data;
    lock->hint_request = sd_bus_slot_unref(lock->hint_request);
    if (sd_bus_message_is_method_error(message, NULL)) {
        const sd_bus_error *failure = sd_bus_message_get_error(message);
        wlr_log(WLR_ERROR, "logind refused SetLockedHint: %s",
            failure && failure->message ? failure->message : "unknown error");
        // Told nothing; the next change or reconnect tries again.
        lock->sent_known = false;
    }
    return 0;
}

static void send_hint(struct lock_logind *lock) {
    lock->hint_request = sd_bus_slot_unref(lock->hint_request);
    int r = sd_bus_call_method_async(lock->bus, &lock->hint_request, lock->destination, lock->session_path,
        SESSION_INTERFACE, "SetLockedHint", hint_reply, lock, "b", (int)lock->locked);
    if (r < 0) {
        wlr_log(WLR_ERROR, "Could not send SetLockedHint to logind: %s", strerror(-r));
        lock->sent_known = false;
        return;
    }
    lock->sent_known = true;
    lock->sent = lock->locked;
}

static int read_reply(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct lock_logind *lock = data;
    lock->read_request = sd_bus_slot_unref(lock->read_request);
    int hint = 0;
    // A reply can only come from the peer the call was addressed to.
    if (sd_bus_message_is_method_error(message, NULL)
            || sd_bus_message_read(message, "v", "b", &hint) < 0) {
        return 0;
    }
    if (lock->locked_known) {
        // The compositor spoke first; its state wins and has been sent.
        return 0;
    }
    if (hint) {
        wlr_log(WLR_INFO, "logind reports this session as locked; locking");
        if (lock->callbacks.lock) {
            lock->callbacks.lock(lock->callbacks.data);
        }
    }
    return 0;
}

static void sync_logind(struct lock_logind *lock) {
    if (!lock->bus || !lock->owner) {
        return;
    }
    if (lock->locked_known) {
        if (!lock->sent_known || lock->sent != lock->locked) {
            send_hint(lock);
        }
        return;
    }
    if (lock->read_request) {
        return;
    }
    int r = sd_bus_call_method_async(lock->bus, &lock->read_request, lock->destination, lock->session_path,
        "org.freedesktop.DBus.Properties", "Get", read_reply, lock, "ss", SESSION_INTERFACE, "LockedHint");
    if (r < 0) {
        wlr_log(WLR_ERROR, "Could not read LockedHint from logind: %s", strerror(-r));
    }
}

static int lock_signal(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct lock_logind *lock = data;
    if (!from_logind(lock, message)) {
        return 0;
    }
    wlr_log(WLR_INFO, "logind asked this session to lock");
    if (lock->callbacks.lock) {
        lock->callbacks.lock(lock->callbacks.data);
    }
    return 0;
}

static int unlock_signal(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct lock_logind *lock = data;
    if (from_logind(lock, message)) {
        // KDE unlocks here without a password; Lavender only unlocks through the lock screen (#1004).
        wlr_log(WLR_INFO, "Ignoring logind's unlock request: only the lock screen unlocks this session");
    }
    return 0;
}

static void set_owner(struct lock_logind *lock, const char *owner) {
    char *next = owner && owner[0] == ':' ? strdup(owner) : NULL;
    free(lock->owner);
    lock->owner = next;
    lock->hint_request = sd_bus_slot_unref(lock->hint_request);
    lock->read_request = sd_bus_slot_unref(lock->read_request);
    // A new logind knows nothing we told the old one.
    lock->sent_known = false;
    sync_logind(lock);
}

static int owner_signal(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    const char *sender = sd_bus_message_get_sender(message);
    const char *name, *old_owner, *new_owner;
    if (sender && strcmp(sender, DBUS) == 0
            && sd_bus_message_read(message, "sss", &name, &old_owner, &new_owner) > 0
            && strcmp(name, LOGIN1) == 0) {
        set_owner(data, new_owner);
    }
    return 0;
}

static int owner_reply(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct lock_logind *lock = data;
    lock->owner_request = sd_bus_slot_unref(lock->owner_request);
    const char *sender = sd_bus_message_get_sender(message);
    const char *owner;
    if (sender && strcmp(sender, DBUS) == 0 && !sd_bus_message_is_method_error(message, NULL)
            && sd_bus_message_read(message, "s", &owner) > 0) {
        set_owner(lock, owner);
    }
    return 0;
}

static int match_installed(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)error;
    struct lock_logind *lock = data;
    const char *sender = sd_bus_message_get_sender(message);
    if (!sender || strcmp(sender, DBUS) != 0 || sd_bus_message_is_method_error(message, NULL)) {
        lock->match_failed = true;
    }
    return 0;
}

static void close_bus(struct lock_logind *lock) {
    if (lock->source) {
        wl_event_source_remove(lock->source);
        lock->source = NULL;
    }
    lock->hint_request = sd_bus_slot_unref(lock->hint_request);
    lock->read_request = sd_bus_slot_unref(lock->read_request);
    lock->owner_request = sd_bus_slot_unref(lock->owner_request);
    lock->owner_slot = sd_bus_slot_unref(lock->owner_slot);
    lock->lock_slot = sd_bus_slot_unref(lock->lock_slot);
    lock->unlock_slot = sd_bus_slot_unref(lock->unlock_slot);
    if (lock->bus) {
        sd_bus_detach_event(lock->bus);
        lock->bus = lock->system ? sd_bus_flush_close_unref(lock->bus) : sd_bus_unref(lock->bus);
    }
    lock->event = sd_event_unref(lock->event);
    free(lock->owner);
    lock->owner = NULL;
    lock->sent_known = false;
    lock->match_failed = false;
}

static void schedule_reconnect(struct lock_logind *lock) {
    close_bus(lock);
    wl_event_source_timer_update(lock->timer, lock->retry_ms);
    if (lock->retry_ms < RETRY_MAX_MS) {
        lock->retry_ms *= 2;
    }
}

static int dispatch_bus(int fd, uint32_t mask, void *data) {
    (void)fd;
    (void)mask;
    struct lock_logind *lock = data;
    int result = 0;
    // Bounded per compositor iteration; the fd stays readable for the rest.
    for (int i = 0; i < 16 && lock->event; i++) {
        result = sd_event_run(lock->event, 0);
        if (result <= 0) {
            break;
        }
    }
    if (lock->system && lock->bus
            && (lock->match_failed || (result < 0 && result != -EINTR) || sd_bus_is_open(lock->bus) <= 0)) {
        wlr_log(WLR_ERROR, "System bus unavailable; retrying logind's lock hint later");
        schedule_reconnect(lock);
    }
    return 0;
}

static bool attach(struct lock_logind *lock) {
    if (sd_event_new(&lock->event) < 0 || sd_bus_attach_event(lock->bus, lock->event, 0) < 0) {
        return false;
    }
    int r;
    if (lock->system) {
        // The broker filters by logind's well-known name; handlers still check the unique owner.
        r = sd_bus_match_signal_async(lock->bus, &lock->lock_slot, LOGIN1, lock->session_path,
            SESSION_INTERFACE, "Lock", lock_signal, match_installed, lock);
        if (r >= 0) {
            r = sd_bus_match_signal_async(lock->bus, &lock->unlock_slot, LOGIN1, lock->session_path,
                SESSION_INTERFACE, "Unlock", unlock_signal, match_installed, lock);
        }
        if (r >= 0) {
            r = sd_bus_add_match_async(lock->bus, &lock->owner_slot,
                "type='signal',sender='" DBUS "',path='" DBUS_PATH "',interface='" DBUS
                "',member='NameOwnerChanged',arg0='" LOGIN1 "'", owner_signal, match_installed, lock);
        }
        if (r >= 0) {
            r = sd_bus_call_method_async(lock->bus, &lock->owner_request, DBUS, DBUS_PATH, DBUS,
                "GetNameOwner", owner_reply, lock, "s", LOGIN1);
        }
    } else {
        r = sd_bus_match_signal(lock->bus, &lock->lock_slot, NULL, lock->session_path,
            SESSION_INTERFACE, "Lock", lock_signal, lock);
        if (r >= 0) {
            r = sd_bus_match_signal(lock->bus, &lock->unlock_slot, NULL, lock->session_path,
                SESSION_INTERFACE, "Unlock", unlock_signal, lock);
        }
    }
    if (r < 0) {
        return false;
    }
    lock->source = wl_event_loop_add_fd(lock->loop, sd_event_get_fd(lock->event), WL_EVENT_READABLE,
        dispatch_bus, lock);
    return lock->source != NULL;
}

static bool open_system_bus(struct lock_logind *lock) {
    if (sd_bus_new(&lock->bus) < 0
            || sd_bus_set_address(lock->bus, "unix:path=/run/dbus/system_bus_socket") < 0
            || sd_bus_set_bus_client(lock->bus, 1) < 0
            || sd_bus_start(lock->bus) < 0
            || !attach(lock)) {
        close_bus(lock);
        return false;
    }
    lock->retry_ms = RETRY_INITIAL_MS;
    return true;
}

static int reconnect(void *data) {
    struct lock_logind *lock = data;
    if (!lock->bus && !open_system_bus(lock)) {
        schedule_reconnect(lock);
    }
    return 0;
}

static struct lock_logind *alloc_lock(struct wl_event_loop *loop, const struct lock_logind_callbacks *callbacks) {
    struct lock_logind *lock = calloc(1, sizeof(*lock));
    if (!lock) {
        return NULL;
    }
    lock->loop = loop;
    lock->retry_ms = RETRY_INITIAL_MS;
    if (callbacks) {
        lock->callbacks = *callbacks;
    }
    return lock;
}

struct lock_logind *lock_logind_create(struct wl_event_loop *loop, bool locked,
        const struct lock_logind_callbacks *callbacks) {
    char *session = NULL;
    if (sd_pid_get_session(getpid(), &session) < 0) {
        wlr_log(WLR_INFO, "No logind session; LockedHint will not follow the lock screen");
        return NULL;
    }
    struct lock_logind *lock = alloc_lock(loop, callbacks);
    if (!lock) {
        free(session);
        return NULL;
    }
    int r = sd_bus_path_encode(SESSIONS_PATH, session, &lock->session_path);
    free(session);
    lock->timer = wl_event_loop_add_timer(loop, reconnect, lock);
    if (r < 0 || !lock->timer) {
        lock_logind_destroy(lock);
        return NULL;
    }
    lock->system = true;
    lock->destination = LOGIN1;
    lock->locked_known = true;
    lock->locked = locked;
    if (!open_system_bus(lock)) {
        wlr_log(WLR_ERROR, "System bus unavailable; retrying logind's lock hint later");
        schedule_reconnect(lock);
    }
    return lock;
}

struct lock_logind *lock_logind_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        const char *session_path, const char *logind_owner, bool locked_known, bool locked,
        const struct lock_logind_callbacks *callbacks) {
    if (!sd_bus_handle || !session_path || !logind_owner) {
        return NULL;
    }
    struct lock_logind *lock = alloc_lock(loop, callbacks);
    if (!lock) {
        return NULL;
    }
    lock->session_path = strdup(session_path);
    lock->bus = sd_bus_ref(sd_bus_handle);
    lock->locked_known = locked_known;
    lock->locked = locked;
    if (!lock->session_path || !attach(lock)) {
        lock_logind_destroy(lock);
        return NULL;
    }
    lock->owner = strdup(logind_owner);
    sync_logind(lock);
    dispatch_bus(-1, 0, lock);
    return lock;
}

void lock_logind_destroy(struct lock_logind *lock) {
    if (!lock) {
        return;
    }
    close_bus(lock);
    if (lock->timer) {
        wl_event_source_remove(lock->timer);
    }
    free(lock->session_path);
    free(lock);
}

void lock_logind_set_locked(struct lock_logind *lock, bool locked) {
    if (!lock) {
        return;
    }
    lock->locked_known = true;
    lock->locked = locked;
    sync_logind(lock);
    if (lock->event) {
        // Send now rather than at the next unrelated wakeup.
        sd_bus_flush(lock->bus);
    }
}

#else

struct lock_logind *lock_logind_create(struct wl_event_loop *loop, bool locked,
        const struct lock_logind_callbacks *callbacks) {
    (void)loop;
    (void)locked;
    (void)callbacks;
    return NULL;
}

struct lock_logind *lock_logind_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        const char *session_path, const char *logind_owner, bool locked_known, bool locked,
        const struct lock_logind_callbacks *callbacks) {
    (void)loop;
    (void)sd_bus_handle;
    (void)session_path;
    (void)logind_owner;
    (void)locked_known;
    (void)locked;
    (void)callbacks;
    return NULL;
}

void lock_logind_destroy(struct lock_logind *lock) {
    (void)lock;
}

void lock_logind_set_locked(struct lock_logind *lock, bool locked) {
    (void)lock;
    (void)locked;
}

#endif
