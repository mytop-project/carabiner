#include "kwin_session_dbus.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#if defined(MYTOP_HAVE_LOGIND)

#include <errno.h>
#include <systemd/sd-bus.h>
#include <wlr/util/log.h>

#define SESSION_PATH "/Session"
#define SESSION_INTERFACE "org.kde.KWin.Session"
#define MAX_SESSION_NAME 256

struct kwin_session_dbus {
    sd_bus *bus;
    sd_bus_slot *slot;
    uint32_t state;
    char *name;
};

static int method_set_state(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_session_dbus *session = userdata;
    uint32_t state = 0;
    if (sd_bus_message_read(m, "u", &state) < 0 || state > KWIN_SESSION_QUITTING) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a session state 0 to 2");
    }
    session->state = state;
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

// loadSession, aboutToSaveSession, finishSaveSession: remember the name for session restore.
static int method_named(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_session_dbus *session = userdata;
    const char *name = NULL;
    if (sd_bus_message_read(m, "s", &name) < 0 || strlen(name) >= MAX_SESSION_NAME) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a session name");
    }
    char *copy = strdup(name);
    if (!copy) return -ENOMEM;
    free(session->name);
    session->name = copy;
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static int method_refused(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    const char *member = sd_bus_message_get_member(m);
    wlr_log(WLR_INFO, "org.kde.KWin.Session.%s refused for %s", member ? member : "?",
        sd_bus_message_get_sender(m) ? sd_bus_message_get_sender(m) : "an unknown sender");
    return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_ACCESS_DENIED,
        "Lavender does not let programs end the session or close every window over the bus");
}

static const sd_bus_vtable session_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("setState", "u", "", method_set_state, 0),
    SD_BUS_METHOD("loadSession", "s", "", method_named, 0),
    SD_BUS_METHOD("aboutToSaveSession", "s", "", method_named, 0),
    SD_BUS_METHOD("finishSaveSession", "s", "", method_named, 0),
    SD_BUS_METHOD("quit", "", "", method_refused, 0),
    SD_BUS_METHOD("closeWaylandWindows", "", "b", method_refused, 0),
    SD_BUS_VTABLE_END,
};

struct kwin_session_dbus *kwin_session_dbus_create(void *sd_bus_handle) {
    if (!sd_bus_handle) return NULL;
    struct kwin_session_dbus *session = calloc(1, sizeof(*session));
    if (!session) return NULL;
    session->bus = sd_bus_ref(sd_bus_handle);
    if (sd_bus_add_object_vtable(session->bus, &session->slot, SESSION_PATH, SESSION_INTERFACE, session_vtable,
            session) < 0) {
        kwin_session_dbus_destroy(session);
        return NULL;
    }
    return session;
}

void kwin_session_dbus_destroy(struct kwin_session_dbus *session) {
    if (!session) return;
    sd_bus_slot_unref(session->slot);
    sd_bus_unref(session->bus);
    free(session->name);
    free(session);
}

uint32_t kwin_session_dbus_state(const struct kwin_session_dbus *session) {
    return session ? session->state : KWIN_SESSION_NORMAL;
}

const char *kwin_session_dbus_name(const struct kwin_session_dbus *session) {
    return session ? session->name : NULL;
}

#else // !MYTOP_HAVE_LOGIND

struct kwin_session_dbus *kwin_session_dbus_create(void *sd_bus_handle) {
    (void)sd_bus_handle;
    return NULL;
}

void kwin_session_dbus_destroy(struct kwin_session_dbus *session) {
    (void)session;
}

uint32_t kwin_session_dbus_state(const struct kwin_session_dbus *session) {
    (void)session;
    return KWIN_SESSION_NORMAL;
}

const char *kwin_session_dbus_name(const struct kwin_session_dbus *session) {
    (void)session;
    return NULL;
}

#endif
