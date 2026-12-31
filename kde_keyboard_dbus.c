#include "kde_keyboard_dbus.h"

#include <stdlib.h>

#if defined(MYTOP_HAVE_LOGIND)

#include <errno.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <wlr/util/log.h>

#define KEYBOARD_SERVICE "org.kde.keyboard"
#define KEYBOARD_PATH "/Layouts"
#define KEYBOARD_INTERFACE "org.kde.keyboard"
#define NOTIFY_INTERFACE "org.kde.kconfig.notify"

struct kde_keyboard_dbus {
    struct wl_event_loop *loop;
    struct wl_event_source *source;
    struct kde_keyboard_dbus_callbacks callbacks;
    struct keyboard_layouts *layouts;
    sd_bus *bus;
    sd_event *event;
    sd_bus_slot *object_slot, *notify_slot;
};

static int method_next(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kde_keyboard_dbus *dbus = userdata;
    keyboard_layouts_switch_next(dbus->layouts);
    return sd_bus_reply_method_return(m, "");
}

static int method_previous(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kde_keyboard_dbus *dbus = userdata;
    keyboard_layouts_switch_previous(dbus->layouts);
    return sd_bus_reply_method_return(m, "");
}

static int method_set(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kde_keyboard_dbus *dbus = userdata;
    uint32_t index = 0;
    const int r = sd_bus_message_read(m, "u", &index);
    if (r < 0) return r;
    const int done = keyboard_layouts_set(dbus->layouts, index);
    return sd_bus_reply_method_return(m, "b", done);
}

static int method_get(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kde_keyboard_dbus *dbus = userdata;
    return sd_bus_reply_method_return(m, "u", keyboard_layouts_current(dbus->layouts));
}

static int method_list(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kde_keyboard_dbus *dbus = userdata;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "(sss)");
    const uint32_t count = keyboard_layouts_count(dbus->layouts);
    for (uint32_t i = 0; r >= 0 && i < count; i++) {
        const char *short_name, *display_name, *long_name;
        keyboard_layouts_names(dbus->layouts, i, &short_name, &display_name, &long_name);
        r = sd_bus_message_append(reply, "(sss)", short_name, display_name, long_name);
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static const sd_bus_vtable keyboard_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("switchToNextLayout", "", "", method_next, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("switchToPreviousLayout", "", "", method_previous, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("setLayout", "u", "b", method_set, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("getLayout", "", "u", method_get, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("getLayoutsList", "", "a(sss)", method_list, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("layoutChanged", "u", 0),
    SD_BUS_SIGNAL("layoutListChanged", "", 0),
    SD_BUS_VTABLE_END,
};

// KConfigWatcher's signal: ConfigChanged on "/<file>" when KConfig wrote that file with notification on.
static int config_changed(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kde_keyboard_dbus *dbus = userdata;
    const char *path = sd_bus_message_get_path(m);
    static const char *const files[] = {"kxkbrc", "kcminputrc", "kaccessrc"};
    for (size_t i = 0; path && path[0] == '/' && i < sizeof(files) / sizeof(files[0]); i++) {
        if (!strcmp(path + 1, files[i])) {
            if (dbus->callbacks.config_changed) dbus->callbacks.config_changed(dbus->callbacks.data, files[i]);
            break;
        }
    }
    return 0;
}

static int bus_ready(int fd, uint32_t mask, void *data) {
    (void)fd;
    (void)mask;
    struct kde_keyboard_dbus *dbus = data;
    while (sd_event_run(dbus->event, 0) > 0) {
    }
    return 0;
}

struct kde_keyboard_dbus *kde_keyboard_dbus_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        struct keyboard_layouts *layouts, const struct kde_keyboard_dbus_callbacks *callbacks) {
    struct kde_keyboard_dbus *dbus = calloc(1, sizeof(*dbus));
    if (!dbus) return NULL;
    dbus->loop = loop;
    dbus->layouts = layouts;
    dbus->bus = sd_bus_ref(sd_bus_handle);
    if (callbacks) dbus->callbacks = *callbacks;
    const bool ok = sd_event_new(&dbus->event) >= 0 && sd_bus_attach_event(dbus->bus, dbus->event, 0) >= 0
        && sd_bus_add_object_vtable(dbus->bus, &dbus->object_slot, KEYBOARD_PATH, KEYBOARD_INTERFACE,
            keyboard_vtable, dbus) >= 0
        && sd_bus_match_signal(dbus->bus, &dbus->notify_slot, NULL, NULL, NOTIFY_INTERFACE, "ConfigChanged",
            config_changed, dbus) >= 0;
    if (ok) {
        dbus->source = wl_event_loop_add_fd(loop, sd_event_get_fd(dbus->event), WL_EVENT_READABLE, bus_ready, dbus);
    }
    if (!ok || !dbus->source) {
        kde_keyboard_dbus_destroy(dbus);
        return NULL;
    }
    bus_ready(-1, 0, dbus);
    return dbus;
}

struct kde_keyboard_dbus *kde_keyboard_dbus_create(struct wl_event_loop *loop, struct keyboard_layouts *layouts,
        const struct kde_keyboard_dbus_callbacks *callbacks) {
    sd_bus *bus = NULL;
    int r = sd_bus_open_user(&bus);
    if (r < 0) {
        wlr_log(WLR_INFO, "No session bus for " KEYBOARD_SERVICE ": %s", strerror(-r));
        return NULL;
    }
    struct kde_keyboard_dbus *dbus = kde_keyboard_dbus_create_on_bus(loop, bus, layouts, callbacks);
    sd_bus_unref(bus);
    if (!dbus) return NULL;
    r = sd_bus_request_name(dbus->bus, KEYBOARD_SERVICE, 0);
    if (r < 0) {
        // Stock Plasma's KWin owns it on this bus; layouts still follow System Settings' saves.
        wlr_log(WLR_INFO, "Not serving " KEYBOARD_SERVICE " (%s); another process may own it", strerror(-r));
    } else {
        wlr_log(WLR_INFO, "Serving " KEYBOARD_SERVICE " on the session bus");
    }
    return dbus;
}

void kde_keyboard_dbus_destroy(struct kde_keyboard_dbus *dbus) {
    if (!dbus) return;
    if (dbus->source) wl_event_source_remove(dbus->source);
    sd_bus_slot_unref(dbus->object_slot);
    sd_bus_slot_unref(dbus->notify_slot);
    if (dbus->bus) {
        sd_bus_detach_event(dbus->bus);
        sd_bus_flush_close_unref(dbus->bus);
    }
    sd_event_unref(dbus->event);
    free(dbus);
}

void kde_keyboard_dbus_layout_changed(struct kde_keyboard_dbus *dbus, uint32_t index, bool announce) {
    if (!dbus) return;
    sd_bus_emit_signal(dbus->bus, KEYBOARD_PATH, KEYBOARD_INTERFACE, "layoutChanged", "u", index);
    if (announce) {
        const char *short_name, *display_name, *long_name;
        keyboard_layouts_names(dbus->layouts, index, &short_name, &display_name, &long_name);
        const char *name = *long_name ? long_name : short_name;
        if (sd_bus_call_method_async(dbus->bus, NULL, "com.oniimediaworks.lavender-shell", "/org/kde/osdService",
                "org.kde.osdService", "kbdLayoutChanged", NULL, NULL, "s", name) < 0) {
            wlr_log(WLR_DEBUG, "Could not ask the shell to show the keyboard layout");
        }
    }
}

void kde_keyboard_dbus_layout_list_changed(struct kde_keyboard_dbus *dbus) {
    if (!dbus) return;
    sd_bus_emit_signal(dbus->bus, KEYBOARD_PATH, KEYBOARD_INTERFACE, "layoutListChanged", "");
}

#else // !MYTOP_HAVE_LOGIND

struct kde_keyboard_dbus *kde_keyboard_dbus_create(struct wl_event_loop *loop, struct keyboard_layouts *layouts,
        const struct kde_keyboard_dbus_callbacks *callbacks) {
    (void)loop;
    (void)layouts;
    (void)callbacks;
    return NULL;
}

struct kde_keyboard_dbus *kde_keyboard_dbus_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        struct keyboard_layouts *layouts, const struct kde_keyboard_dbus_callbacks *callbacks) {
    (void)loop;
    (void)sd_bus_handle;
    (void)layouts;
    (void)callbacks;
    return NULL;
}

void kde_keyboard_dbus_destroy(struct kde_keyboard_dbus *dbus) {
    (void)dbus;
}

void kde_keyboard_dbus_layout_changed(struct kde_keyboard_dbus *dbus, uint32_t index, bool announce) {
    (void)dbus;
    (void)index;
    (void)announce;
}

void kde_keyboard_dbus_layout_list_changed(struct kde_keyboard_dbus *dbus) {
    (void)dbus;
}

#endif
