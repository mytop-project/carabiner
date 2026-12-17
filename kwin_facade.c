#include "kwin_facade.h"

#include <stdlib.h>

#if defined(MYTOP_HAVE_LOGIND)

#include <errno.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <wlr/util/log.h>

#include "bus_call_log.h"

#define KWIN_SERVICE "org.kde.KWin"
#define TABLET_PATH "/org/kde/KWin"
#define TABLET_INTERFACE "org.kde.KWin.TabletModeManager"

struct kwin_facade {
    struct wl_event_source *source;
    struct kwin_facade_callbacks callbacks;
    sd_bus *bus;
    sd_event *event;
    sd_bus_slot *kwin_slot, *tablet_slot;
    bool announced_available, announced_mode, announced_showing;
    struct bus_call_log call_log;
    sd_bus_slot *call_log_slot;
};

static int method_active_output_name(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_facade *facade = userdata;
    const char *name = facade->callbacks.active_output_name
        ? facade->callbacks.active_output_name(facade->callbacks.data) : NULL;
    if (!name || !*name) {
        // The shell treats an error as "no answer" and picks a screen itself.
        return sd_bus_reply_method_errorf(m, "org.kde.KWin.NoActiveOutput", "No output has the pointer");
    }
    return sd_bus_reply_method_return(m, "s", name) < 0 ? -EIO : 1;
}

static int method_support_information(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata;
    (void)error;
    return sd_bus_reply_method_return(m, "s",
        "Mytop compositor: partial org.kde.KWin facade (activeOutputName, TabletModeManager)\n") < 0 ? -EIO : 1;
}

static int property_showing(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    const struct kwin_facade *facade = userdata;
    const int value = facade->callbacks.showing_desktop && facade->callbacks.showing_desktop(facade->callbacks.data);
    return sd_bus_message_append(reply, "b", value);
}

static int method_show_desktop(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_facade *facade = userdata;
    int showing = 0;
    if (sd_bus_message_read(m, "b", &showing) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a boolean");
    }
    if (facade->callbacks.set_showing_desktop) {
        facade->callbacks.set_showing_desktop(facade->callbacks.data, showing);
    }
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static const sd_bus_vtable kwin_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("showingDesktop", "b", property_showing, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_METHOD("showDesktop", "b", "", method_show_desktop, 0),
    SD_BUS_SIGNAL("showingDesktopChanged", "b", 0),
    SD_BUS_METHOD("activeOutputName", "", "s", method_active_output_name, 0),
    SD_BUS_METHOD("supportInformation", "", "s", method_support_information, 0),
    SD_BUS_VTABLE_END,
};

static int property_available(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    const struct kwin_facade *facade = userdata;
    const int value = facade->callbacks.tablet_mode_available
        && facade->callbacks.tablet_mode_available(facade->callbacks.data);
    return sd_bus_message_append(reply, "b", value);
}

static int property_mode(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    const struct kwin_facade *facade = userdata;
    const int value = facade->callbacks.tablet_mode && facade->callbacks.tablet_mode(facade->callbacks.data);
    return sd_bus_message_append(reply, "b", value);
}

static const sd_bus_vtable tablet_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("tabletModeAvailable", "b", property_available, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("tabletMode", "b", property_mode, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_SIGNAL("tabletModeAvailableChanged", "b", 0),
    SD_BUS_SIGNAL("tabletModeChanged", "b", 0),
    SD_BUS_VTABLE_END,
};

static bool current_available(const struct kwin_facade *facade) {
    return facade->callbacks.tablet_mode_available && facade->callbacks.tablet_mode_available(facade->callbacks.data);
}

static bool current_mode(const struct kwin_facade *facade) {
    return facade->callbacks.tablet_mode && facade->callbacks.tablet_mode(facade->callbacks.data);
}

void kwin_facade_showing_desktop_changed(struct kwin_facade *facade) {
    if (!facade) return;
    const bool showing = facade->callbacks.showing_desktop && facade->callbacks.showing_desktop(facade->callbacks.data);
    if (showing == facade->announced_showing) return;
    facade->announced_showing = showing;
    sd_bus_emit_properties_changed(facade->bus, "/KWin", "org.kde.KWin", "showingDesktop", NULL);
    sd_bus_emit_signal(facade->bus, "/KWin", "org.kde.KWin", "showingDesktopChanged", "b", (int)showing);
}

void kwin_facade_tablet_mode_changed(struct kwin_facade *facade) {
    if (!facade) return;
    const bool available = current_available(facade);
    const bool mode = current_mode(facade);
    if (available != facade->announced_available) {
        facade->announced_available = available;
        sd_bus_emit_properties_changed(facade->bus, TABLET_PATH, TABLET_INTERFACE, "tabletModeAvailable", NULL);
        sd_bus_emit_signal(facade->bus, TABLET_PATH, TABLET_INTERFACE, "tabletModeAvailableChanged", "b",
            (int)available);
    }
    if (mode != facade->announced_mode) {
        facade->announced_mode = mode;
        sd_bus_emit_properties_changed(facade->bus, TABLET_PATH, TABLET_INTERFACE, "tabletMode", NULL);
        sd_bus_emit_signal(facade->bus, TABLET_PATH, TABLET_INTERFACE, "tabletModeChanged", "b", (int)mode);
    }
}

static int bus_ready(int fd, uint32_t mask, void *data) {
    (void)fd;
    (void)mask;
    struct kwin_facade *facade = data;
    while (sd_event_run(facade->event, 0) > 0) {
    }
    return 0;
}

struct kwin_facade *kwin_facade_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        const struct kwin_facade_callbacks *callbacks) {
    struct kwin_facade *facade = calloc(1, sizeof(*facade));
    if (!facade) return NULL;
    facade->bus = sd_bus_ref(sd_bus_handle);
    if (callbacks) facade->callbacks = *callbacks;
    facade->announced_available = current_available(facade);
    facade->announced_mode = current_mode(facade);
    if (sd_event_new(&facade->event) < 0 || sd_bus_attach_event(facade->bus, facade->event, 0) < 0
            || sd_bus_add_object_vtable(facade->bus, &facade->kwin_slot, "/KWin", "org.kde.KWin",
                kwin_vtable, facade) < 0
            || sd_bus_add_object_vtable(facade->bus, &facade->tablet_slot, TABLET_PATH, TABLET_INTERFACE,
                tablet_vtable, facade) < 0) {
        kwin_facade_destroy(facade);
        return NULL;
    }
    bus_call_log_init(&facade->call_log, KWIN_SERVICE, facade->bus, &facade->call_log_slot);
    facade->source = wl_event_loop_add_fd(loop, sd_event_get_fd(facade->event), WL_EVENT_READABLE, bus_ready, facade);
    if (!facade->source) {
        kwin_facade_destroy(facade);
        return NULL;
    }
    bus_ready(-1, 0, facade);
    return facade;
}

struct kwin_facade *kwin_facade_create(struct wl_event_loop *loop, const struct kwin_facade_callbacks *callbacks) {
    sd_bus *bus = NULL;
    int r = sd_bus_open_user(&bus);
    if (r < 0) {
        wlr_log(WLR_INFO, "No session bus for the " KWIN_SERVICE " facade: %s", strerror(-r));
        return NULL;
    }
    struct kwin_facade *facade = kwin_facade_create_on_bus(loop, bus, callbacks);
    if (!facade) {
        sd_bus_flush_close_unref(bus);
        return NULL;
    }
    r = sd_bus_request_name(facade->bus, KWIN_SERVICE, 0);
    sd_bus_unref(bus);
    if (r < 0) {
        wlr_log(WLR_INFO, "Not serving " KWIN_SERVICE " (%s); another process may own it", strerror(-r));
        kwin_facade_destroy(facade);
        return NULL;
    }
    wlr_log(WLR_INFO, "Serving a partial " KWIN_SERVICE " on the session bus");
    return facade;
}

void kwin_facade_destroy(struct kwin_facade *facade) {
    if (!facade) return;
    if (facade->source) wl_event_source_remove(facade->source);
    sd_bus_slot_unref(facade->kwin_slot);
    sd_bus_slot_unref(facade->tablet_slot);
    sd_bus_slot_unref(facade->call_log_slot);
    bus_call_log_finish(&facade->call_log);
    if (facade->bus) {
        sd_bus_detach_event(facade->bus);
        sd_bus_flush_close_unref(facade->bus);
    }
    sd_event_unref(facade->event);
    free(facade);
}

#else // !MYTOP_HAVE_LOGIND

struct kwin_facade *kwin_facade_create(struct wl_event_loop *loop, const struct kwin_facade_callbacks *callbacks) {
    (void)loop;
    (void)callbacks;
    return NULL;
}

struct kwin_facade *kwin_facade_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        const struct kwin_facade_callbacks *callbacks) {
    (void)loop;
    (void)sd_bus_handle;
    (void)callbacks;
    return NULL;
}

void kwin_facade_destroy(struct kwin_facade *facade) {
    (void)facade;
}

void kwin_facade_tablet_mode_changed(struct kwin_facade *facade) {
    (void)facade;
}

void kwin_facade_showing_desktop_changed(struct kwin_facade *facade) {
    (void)facade;
}

#endif
