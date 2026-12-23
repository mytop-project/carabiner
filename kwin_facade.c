#include "kwin_facade.h"
#include "caller_identity.h"

#include <stdlib.h>

#if defined(MYTOP_HAVE_LOGIND)

#include <errno.h>
#include <stdio.h>
#include <unistd.h>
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
    sd_bus_slot *nightlight_slot, *owner_slot, *schedule_slot, *carabiner_slot, *displays_slot, *rules_slot;
    struct kwin_facade_nightlight announced_nightlight;
    struct { uint32_t cookie; char *sender; } *inhibitions;
    size_t inhibition_count;
    uint32_t next_cookie;
    struct bus_call_log call_log;
    sd_bus_slot *call_log_slot;
    struct wl_event_loop *loop;
    // A display change waits for Confirm() and is undone when it does not come.
    struct wl_event_source *revert_timer;
    struct output_management_request *revert_requests;
    size_t revert_count;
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

static int method_reconfigure(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_facade *facade = userdata;
    if (facade->callbacks.reconfigure) {
        facade->callbacks.reconfigure(facade->callbacks.data);
    }
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static const sd_bus_vtable kwin_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("reconfigure", "", "", method_reconfigure, 0),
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

// org.kde.KWin.NightLight at /org/kde/KWin/NightLight.
// Lavender's own interface, for things only this compositor can do.
#define CARABINER_SERVICE "org.mytop.Carabiner"
#define CARABINER_PATH "/org/mytop/Carabiner"
#define CARABINER_INTERFACE "org.mytop.Carabiner"

// A page is a settings module name such as kcm_kscreen, or empty for the front page.
static bool valid_settings_page(const char *page) {
    size_t length = strlen(page);
    if (length > 64) return false;
    for (size_t i = 0; i < length; i++) {
        const char c = page[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (!ok) return false;
    }
    return true;
}

static int method_open_settings(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_facade *facade = userdata;
    const char *page = NULL;
    if (sd_bus_message_read(m, "s", &page) < 0 || !valid_settings_page(page)) {
        return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "Not a settings page name");
    }
    if (facade->callbacks.open_settings) {
        facade->callbacks.open_settings(facade->callbacks.data, page);
    }
    return sd_bus_reply_method_return(m, "");
}


// org.mytop.Carabiner.GetDisplays(): connector, enabled, built-in panel, switched off by the closed lid.
// Read-only and nothing more (no geometry, serial or EDID): this is what the power daemon needs for the
// lid and docking decision. See the control-stream design: service mytop.Display.Read.
struct get_displays_context {
    sd_bus_message *reply;
    int error;
    bool (*lid_disabled)(void *data, const char *name);
    void *data;
};

static void get_displays_one(void *data, const struct output_management_info *info) {
    struct get_displays_context *context = data;
    if (context->error < 0) return;
    const int lid = context->lid_disabled ? context->lid_disabled(context->data, info->name) : 0;
    int r = sd_bus_message_append(context->reply, "(sbbb)", info->name, (int)info->enabled, (int)info->internal, lid);
    if (r < 0) context->error = r;
}

static int method_get_displays(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_facade *facade = userdata;
    sd_bus_message *reply = NULL;
    if (sd_bus_message_new_method_return(m, &reply) < 0
            || sd_bus_message_open_container(reply, 'a', "(sbbb)") < 0) {
        sd_bus_message_unref(reply);
        return -ENOMEM;
    }
    struct get_displays_context context = {.reply = reply, .lid_disabled = facade->callbacks.display_lid_disabled,
        .data = facade->callbacks.data};
    if (facade->callbacks.displays_foreach) {
        facade->callbacks.displays_foreach(facade->callbacks.data, get_displays_one, &context);
    }
    sd_bus_message_close_container(reply);
    int r = context.error < 0 ? context.error : sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r < 0 ? r : 1;
}

static const sd_bus_vtable carabiner_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("OpenSettings", "s", "", method_open_settings, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetDisplays", "", "a(sbbb)", method_get_displays, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("DisplaysChanged", "", 0),
    SD_BUS_VTABLE_END
};


// ------------------------------------------------- org.mytop.Carabiner.Displays

#define DISPLAYS_INTERFACE "org.mytop.Carabiner.Displays"
#define DISPLAYS_REVERT_MS 15000
#define DISPLAYS_MAX 16

static void displays_clear_revert(struct kwin_facade *facade) {
    if (facade->revert_timer) {
        wl_event_source_timer_update(facade->revert_timer, 0);
    }
    free(facade->revert_requests);
    facade->revert_requests = NULL;
    facade->revert_count = 0;
}

struct list_context {
    sd_bus_message *reply;
    int error;
};

static void append_property_u(sd_bus_message *m, const char *key, const char *type, uint32_t value) {
    sd_bus_message_open_container(m, 'e', "sv");
    sd_bus_message_append(m, "s", key);
    sd_bus_message_open_container(m, 'v', type);
    sd_bus_message_append_basic(m, type[0], &value);
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
}

static void list_one(void *data, const struct output_management_info *info) {
    struct list_context *context = data;
    sd_bus_message *m = context->reply;
    if (context->error < 0) return;
    int r = sd_bus_message_open_container(m, 'r', "sa{sv}");
    r = r < 0 ? r : sd_bus_message_append(m, "s", info->name);
    r = r < 0 ? r : sd_bus_message_open_container(m, 'a', "{sv}");
    if (r < 0) { context->error = r; return; }
    const int32_t enabled = info->enabled, internal = info->internal;
    append_property_u(m, "enabled", "b", (uint32_t)enabled);
    append_property_u(m, "internal", "b", (uint32_t)internal);
    append_property_u(m, "x", "i", (uint32_t)info->x);
    append_property_u(m, "y", "i", (uint32_t)info->y);
    append_property_u(m, "width", "i", (uint32_t)info->width);
    append_property_u(m, "height", "i", (uint32_t)info->height);
    append_property_u(m, "refresh", "i", (uint32_t)info->refresh);
    append_property_u(m, "transform", "i", (uint32_t)info->transform);
    append_property_u(m, "vrr", "u", info->vrr_policy);
    append_property_u(m, "priority", "i", (uint32_t)info->priority);
    append_property_u(m, "width_mm", "i", (uint32_t)info->physical_width_mm);
    append_property_u(m, "height_mm", "i", (uint32_t)info->physical_height_mm);
    sd_bus_message_open_container(m, 'e', "sv");
    sd_bus_message_append(m, "s", "scale");
    sd_bus_message_open_container(m, 'v', "d");
    const double scale = info->scale;
    sd_bus_message_append_basic(m, 'd', &scale);
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
    sd_bus_message_open_container(m, 'e', "sv");
    sd_bus_message_append(m, "s", "make");
    sd_bus_message_open_container(m, 'v', "s");
    sd_bus_message_append(m, "s", info->make);
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
    sd_bus_message_open_container(m, 'e', "sv");
    sd_bus_message_append(m, "s", "model");
    sd_bus_message_open_container(m, 'v', "s");
    sd_bus_message_append(m, "s", info->model);
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
    sd_bus_message_open_container(m, 'e', "sv");
    sd_bus_message_append(m, "s", "modes");
    sd_bus_message_open_container(m, 'v', "a(iiib)");
    sd_bus_message_open_container(m, 'a', "(iiib)");
    for (size_t i = 0; i < info->mode_count; i++) {
        sd_bus_message_append(m, "(iiib)", info->modes[i].width, info->modes[i].height,
            info->modes[i].refresh, (int)info->modes[i].preferred);
    }
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
    sd_bus_message_close_container(m);
    r = sd_bus_message_close_container(m);   // a{sv}
    r = r < 0 ? r : sd_bus_message_close_container(m);   // struct
    if (r < 0) context->error = r;
}

static int method_displays_list(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_facade *facade = userdata;
    sd_bus_message *reply = NULL;
    if (sd_bus_message_new_method_return(m, &reply) < 0
            || sd_bus_message_open_container(reply, 'a', "(sa{sv})") < 0) {
        sd_bus_message_unref(reply);
        return -ENOMEM;
    }
    struct list_context context = {.reply = reply};
    if (facade->callbacks.displays_foreach) {
        facade->callbacks.displays_foreach(facade->callbacks.data, list_one, &context);
    }
    sd_bus_message_close_container(reply);
    int r = context.error < 0 ? context.error : sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r < 0 ? r : 1;
}

// True when the sender is the settings program the compositor started. `what` names the refused request in logs.
static bool settings_sender_allowed(struct kwin_facade *facade, sd_bus_message *m, const char *what) {
    if (!facade->callbacks.displays_authorized) return false;
    struct caller_identity caller;
    if (!caller_identity_from_message(m, &caller)) {
        wlr_log(WLR_ERROR, "%s was refused: the bus could not say who sent it", what);
        return false;
    }
    // Being the right pid is not enough: the caller must be this user's own, running a program that still exists.
    if (!caller_identity_is_trustworthy(&caller, (uint32_t)geteuid())) {
        char who[320];
        caller_identity_describe(&caller, who, sizeof(who));
        wlr_log(WLR_ERROR, "%s was refused: %s is not a usable identity", what, who);
        return false;
    }
    if (!facade->callbacks.displays_authorized(facade->callbacks.data, (int)caller.pid)) {
        char who[320];
        caller_identity_describe(&caller, who, sizeof(who));
        wlr_log(WLR_ERROR, "%s was refused for %s", what, who);
        return false;
    }
    return true;
}

static bool displays_sender_allowed(struct kwin_facade *facade, sd_bus_message *m) {
    return settings_sender_allowed(facade, m, "A display change");
}

static bool desktops_sender_allowed(void *data, void *m) {
    return settings_sender_allowed(data, m, "A virtual desktop change");
}

// Reads a(sa{sv}) into requests. Unknown keys are an error, so a typo is never silently ignored.
static int read_requests(sd_bus_message *m, struct output_management_request *requests, size_t *count) {
    *count = 0;
    int r = sd_bus_message_enter_container(m, 'a', "(sa{sv})");
    if (r < 0) return r;
    for (;;) {
        r = sd_bus_message_enter_container(m, 'r', "sa{sv}");
        if (r < 0) return r;
        if (r == 0) break;
        if (*count == DISPLAYS_MAX) return -E2BIG;
        struct output_management_request *request = &requests[(*count)++];
        memset(request, 0, sizeof(*request));
        const char *name = NULL;
        r = sd_bus_message_read(m, "s", &name);
        if (r < 0) return r;
        if (!name || strlen(name) >= sizeof(request->name)) return -EINVAL;
        snprintf(request->name, sizeof(request->name), "%s", name);
        r = sd_bus_message_enter_container(m, 'a', "{sv}");
        if (r < 0) return r;
        for (;;) {
            r = sd_bus_message_enter_container(m, 'e', "sv");
            if (r < 0) return r;
            if (r == 0) break;
            const char *key = NULL;
            r = sd_bus_message_read(m, "s", &key);
            if (r < 0) return r;
            if (!strcmp(key, "enabled")) {
                int v = 0; r = sd_bus_message_read(m, "v", "b", &v);
                request->has_enable = true; request->enable = v;
            } else if (!strcmp(key, "mode")) {
                r = sd_bus_message_read(m, "v", "(iii)", &request->mode_width, &request->mode_height,
                    &request->mode_refresh);
                request->has_mode = true;
            } else if (!strcmp(key, "position")) {
                r = sd_bus_message_read(m, "v", "(ii)", &request->x, &request->y);
                request->has_position = true;
            } else if (!strcmp(key, "scale")) {
                r = sd_bus_message_read(m, "v", "d", &request->scale);
                request->has_scale = true;
            } else if (!strcmp(key, "transform")) {
                r = sd_bus_message_read(m, "v", "i", &request->transform);
                request->has_transform = true;
            } else if (!strcmp(key, "vrr")) {
                r = sd_bus_message_read(m, "v", "u", &request->vrr_policy);
                request->has_vrr = true;
            } else if (!strcmp(key, "priority")) {
                r = sd_bus_message_read(m, "v", "u", &request->priority);
                request->has_priority = true;
            } else {
                return -EINVAL;
            }
            if (r < 0) return r;
            r = sd_bus_message_exit_container(m);
            if (r < 0) return r;
        }
        r = sd_bus_message_exit_container(m);   // a{sv}
        r = r < 0 ? r : sd_bus_message_exit_container(m);   // struct
        if (r < 0) return r;
    }
    return sd_bus_message_exit_container(m);
}

static void displays_announce(struct kwin_facade *facade) {
    sd_bus_emit_signal(facade->bus, CARABINER_PATH, DISPLAYS_INTERFACE, "Changed", "");
    sd_bus_emit_signal(facade->bus, CARABINER_PATH, CARABINER_INTERFACE, "DisplaysChanged", "");
}

static int displays_revert_now(void *data) {
    struct kwin_facade *facade = data;
    if (facade->revert_requests && facade->callbacks.displays_apply) {
        char reason[160];
        if (!facade->callbacks.displays_apply(facade->callbacks.data, facade->revert_requests,
                facade->revert_count, reason, sizeof(reason))) {
            wlr_log(WLR_ERROR, "Could not restore the previous displays: %s", reason);
        }
    }
    displays_clear_revert(facade);
    displays_announce(facade);
    return 0;
}

static int reply_apply(sd_bus_message *m, bool ok, const char *reason) {
    return sd_bus_reply_method_return(m, "bs", (int)ok, reason ? reason : "");
}

static int method_displays_apply(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_facade *facade = userdata;
    if (!displays_sender_allowed(facade, m)) {
        return sd_bus_error_set(error, SD_BUS_ERROR_ACCESS_DENIED, "Only Lavender Settings may change displays");
    }
    if (facade->revert_requests) {
        return reply_apply(m, false, "A change is waiting to be confirmed");
    }
    struct output_management_request requests[DISPLAYS_MAX];
    size_t count = 0;
    if (read_requests(m, requests, &count) < 0 || count == 0) {
        return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "Not a display configuration");
    }
    struct output_management_request *previous = calloc(DISPLAYS_MAX, sizeof(*previous));
    if (!previous) return -ENOMEM;
    const size_t previous_count = facade->callbacks.displays_capture
        ? facade->callbacks.displays_capture(facade->callbacks.data, previous, DISPLAYS_MAX) : 0;
    char reason[160] = "";
    if (!facade->callbacks.displays_apply
            || !facade->callbacks.displays_apply(facade->callbacks.data, requests, count, reason, sizeof(reason))) {
        free(previous);
        return reply_apply(m, false, reason[0] ? reason : "Displays cannot be changed");
    }
    facade->revert_requests = previous;
    facade->revert_count = previous_count;
    if (!facade->revert_timer) {
        facade->revert_timer = wl_event_loop_add_timer(facade->loop, displays_revert_now, facade);
    }
    if (facade->revert_timer) {
        wl_event_source_timer_update(facade->revert_timer, DISPLAYS_REVERT_MS);
    }
    displays_announce(facade);
    return reply_apply(m, true, "");
}

static int method_displays_confirm(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_facade *facade = userdata;
    if (!displays_sender_allowed(facade, m)) {
        return sd_bus_error_set(error, SD_BUS_ERROR_ACCESS_DENIED, "Only Lavender Settings may change displays");
    }
    displays_clear_revert(facade);
    return sd_bus_reply_method_return(m, "");
}

static int method_displays_revert(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_facade *facade = userdata;
    if (!displays_sender_allowed(facade, m)) {
        return sd_bus_error_set(error, SD_BUS_ERROR_ACCESS_DENIED, "Only Lavender Settings may change displays");
    }
    if (facade->revert_requests) {
        displays_revert_now(facade);
    }
    return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable displays_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("List", "", "a(sa{sv})", method_displays_list, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Apply", "a(sa{sv})", "bs", method_displays_apply, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Confirm", "", "", method_displays_confirm, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Revert", "", "", method_displays_revert, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("Changed", "", 0),
    SD_BUS_VTABLE_END
};

// ------------------------------------------------- org.mytop.Carabiner.CallerRules
// The person's "Allow always" answers, for Settings to list and revoke. Reading them is limited to Settings too:
// the list says which programs may silence shortcuts, which is nothing another program needs to know.

#define RULES_INTERFACE "org.mytop.Carabiner.CallerRules"

struct rules_list {
    sd_bus_message *reply;
    int error;
};

static void rules_list_one(void *data, const char *exe, const char *call) {
    struct rules_list *list = data;
    if (list->error >= 0) list->error = sd_bus_message_append(list->reply, "(ss)", exe, call);
}

static int method_rules_list(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_facade *facade = userdata;
    if (!settings_sender_allowed(facade, m, "Listing the allow rules")) {
        return sd_bus_error_set(error, SD_BUS_ERROR_ACCESS_DENIED, "Only Lavender Settings may list allow rules");
    }
    struct rules_list list = {0};
    int r = sd_bus_message_new_method_return(m, &list.reply);
    if (r < 0) return r;
    r = sd_bus_message_open_container(list.reply, 'a', "(ss)");
    if (r >= 0 && facade->callbacks.caller_rules_foreach) {
        facade->callbacks.caller_rules_foreach(facade->callbacks.data, rules_list_one, &list);
        r = list.error;
    }
    if (r >= 0) r = sd_bus_message_close_container(list.reply);
    if (r >= 0) r = sd_bus_send(NULL, list.reply, NULL);
    sd_bus_message_unref(list.reply);
    return r < 0 ? r : 1;
}

static int method_rules_revoke(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_facade *facade = userdata;
    const char *exe = NULL, *call = NULL;
    int r = sd_bus_message_read(m, "ss", &exe, &call);
    if (r < 0) return r;
    if (!settings_sender_allowed(facade, m, "Revoking an allow rule")) {
        return sd_bus_error_set(error, SD_BUS_ERROR_ACCESS_DENIED, "Only Lavender Settings may revoke allow rules");
    }
    const bool removed = facade->callbacks.caller_rules_revoke
        && facade->callbacks.caller_rules_revoke(facade->callbacks.data, exe, call);
    return sd_bus_reply_method_return(m, "b", removed);
}

static const sd_bus_vtable rules_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("List", "", "a(ss)", method_rules_list, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Revoke", "ss", "b", method_rules_revoke, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

void kwin_facade_displays_changed(struct kwin_facade *facade) {
    if (facade && facade->bus) displays_announce(facade);
}

#define NIGHTLIGHT_PATH "/org/kde/KWin/NightLight"
#define NIGHTLIGHT_INTERFACE "org.kde.KWin.NightLight"

static struct kwin_facade_nightlight nightlight_now(const struct kwin_facade *facade) {
    struct kwin_facade_nightlight status = {0};
    if (facade->callbacks.nightlight_status) {
        facade->callbacks.nightlight_status(facade->callbacks.data, &status);
    }
    return status;
}

static int nightlight_property(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)error;
    const struct kwin_facade_nightlight s = nightlight_now(userdata);
    if (!strcmp(property, "inhibited")) return sd_bus_message_append(reply, "b", (int)s.inhibited);
    if (!strcmp(property, "enabled")) return sd_bus_message_append(reply, "b", (int)s.enabled);
    if (!strcmp(property, "running")) return sd_bus_message_append(reply, "b", (int)s.running);
    if (!strcmp(property, "available")) return sd_bus_message_append(reply, "b", (int)s.available);
    if (!strcmp(property, "daylight")) return sd_bus_message_append(reply, "b", (int)s.daylight);
    if (!strcmp(property, "currentTemperature")) return sd_bus_message_append(reply, "u", s.current_k);
    if (!strcmp(property, "targetTemperature")) return sd_bus_message_append(reply, "u", s.target_k);
    if (!strcmp(property, "mode")) return sd_bus_message_append(reply, "u", s.mode);
    if (!strcmp(property, "previousTransitionDateTime") || !strcmp(property, "scheduledTransitionDateTime")) {
        return sd_bus_message_append(reply, "t", (uint64_t)0);
    }
    return sd_bus_message_append(reply, "u", (uint32_t)0);   // the two transition durations
}

static void inhibitions_changed(struct kwin_facade *facade, bool was) {
    const bool now = facade->inhibition_count > 0;
    if (now != was && facade->callbacks.nightlight_inhibit_changed) {
        facade->callbacks.nightlight_inhibit_changed(facade->callbacks.data, now);
    }
    kwin_facade_nightlight_changed(facade);
}

static int method_nl_inhibit(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_facade *facade = userdata;
    const bool was = facade->inhibition_count > 0;
    if (facade->inhibition_count >= 256) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_LIMITS_EXCEEDED, "Too many inhibitions");
    }
    void *grown = realloc(facade->inhibitions, (facade->inhibition_count + 1) * sizeof(facade->inhibitions[0]));
    if (!grown) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_NO_MEMORY, "Out of memory");
    }
    facade->inhibitions = grown;
    const char *sender = sd_bus_message_get_sender(m);
    const uint32_t cookie = ++facade->next_cookie;
    facade->inhibitions[facade->inhibition_count].cookie = cookie;
    facade->inhibitions[facade->inhibition_count].sender = strdup(sender ? sender : "");
    facade->inhibition_count++;
    inhibitions_changed(facade, was);
    return sd_bus_reply_method_return(m, "u", cookie) < 0 ? -EIO : 1;
}

static void drop_inhibition(struct kwin_facade *facade, size_t index) {
    free(facade->inhibitions[index].sender);
    facade->inhibitions[index] = facade->inhibitions[--facade->inhibition_count];
}

static int method_nl_uninhibit(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_facade *facade = userdata;
    uint32_t cookie = 0;
    if (sd_bus_message_read(m, "u", &cookie) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a cookie");
    }
    const char *sender = sd_bus_message_get_sender(m);
    const bool was = facade->inhibition_count > 0;
    for (size_t i = 0; i < facade->inhibition_count; i++) {
        if (facade->inhibitions[i].cookie == cookie && (!sender || !strcmp(facade->inhibitions[i].sender, sender))) {
            drop_inhibition(facade, i);
            break;
        }
    }
    inhibitions_changed(facade, was);
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static int method_nl_preview(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_facade *facade = userdata;
    uint32_t kelvin = 0;
    if (sd_bus_message_read(m, "u", &kelvin) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a temperature");
    }
    if (facade->callbacks.nightlight_preview) {
        facade->callbacks.nightlight_preview(facade->callbacks.data, kelvin);
    }
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static int method_nl_stop_preview(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_facade *facade = userdata;
    if (facade->callbacks.nightlight_preview) {
        facade->callbacks.nightlight_preview(facade->callbacks.data, 0);
    }
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static const sd_bus_vtable nightlight_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("inhibit", "", "u", method_nl_inhibit, 0),
    SD_BUS_METHOD("uninhibit", "u", "", method_nl_uninhibit, 0),
    SD_BUS_METHOD("preview", "u", "", method_nl_preview, 0),
    SD_BUS_METHOD("stopPreview", "", "", method_nl_stop_preview, 0),
    SD_BUS_PROPERTY("inhibited", "b", nightlight_property, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("enabled", "b", nightlight_property, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("running", "b", nightlight_property, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("available", "b", nightlight_property, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("currentTemperature", "u", nightlight_property, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("targetTemperature", "u", nightlight_property, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("mode", "u", nightlight_property, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("daylight", "b", nightlight_property, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("previousTransitionDateTime", "t", nightlight_property, 0, 0),
    SD_BUS_PROPERTY("previousTransitionDuration", "u", nightlight_property, 0, 0),
    SD_BUS_PROPERTY("scheduledTransitionDateTime", "t", nightlight_property, 0, 0),
    SD_BUS_PROPERTY("scheduledTransitionDuration", "u", nightlight_property, 0, 0),
    SD_BUS_VTABLE_END,
};

// The Night Time service (knighttimed) publishes sunrise and sunset. We
// subscribe, and again whenever the service appears on the bus.
#define NIGHTTIME_SERVICE "org.kde.NightTime"
#define NIGHTTIME_PATH "/org/kde/NightTime/Manager"
#define NIGHTTIME_INTERFACE "org.kde.NightTime.Manager"

// Reads an a{sv} whose "Schedule" entry is (sv) holding "dynamic" and a(xxxxx).
static bool read_night_schedule(sd_bus_message *m, struct nightlight_schedule *out) {
    bool found = false;
    out->count = 0;
    if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) {
        return false;
    }
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char *key = NULL;
        if (sd_bus_message_read(m, "s", &key) < 0) {
            return false;
        }
        if (key && !strcmp(key, "Schedule") && sd_bus_message_enter_container(m, 'v', "(sv)") > 0) {
            const char *kind = NULL;
            if (sd_bus_message_enter_container(m, 'r', "sv") > 0 && sd_bus_message_read(m, "s", &kind) >= 0
                    && sd_bus_message_enter_container(m, 'v', "a(xxxxx)") > 0
                    && sd_bus_message_enter_container(m, 'a', "(xxxxx)") > 0) {
                int64_t v[5];
                while (sd_bus_message_read(m, "(xxxxx)", &v[0], &v[1], &v[2], &v[3], &v[4]) > 0) {
                    if (out->count < NIGHTLIGHT_MAX_DAYS) {
                        out->days[out->count++] = (struct nightlight_day){
                            .noon = v[0], .morning_start = v[1], .morning_end = v[2],
                            .evening_start = v[3], .evening_end = v[4]};
                    }
                }
                sd_bus_message_exit_container(m);   // a
                sd_bus_message_exit_container(m);   // v
                found = true;
            }
            sd_bus_message_exit_container(m);       // r
            sd_bus_message_exit_container(m);       // v
        } else {
            sd_bus_message_skip(m, "v");
        }
        sd_bus_message_exit_container(m);           // e
    }
    sd_bus_message_exit_container(m);               // a
    return found;
}

static void deliver_schedule(struct kwin_facade *facade, sd_bus_message *m) {
    struct nightlight_schedule schedule;
    if (read_night_schedule(m, &schedule) && facade->callbacks.nightlight_schedule) {
        facade->callbacks.nightlight_schedule(facade->callbacks.data, &schedule);
    }
}

static int subscribed(sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)error;
    if (sd_bus_message_is_method_error(reply, NULL) <= 0) {
        deliver_schedule(userdata, reply);
    }
    return 0;
}

static void subscribe_night_time(struct kwin_facade *facade) {
    sd_bus_message *call = NULL;
    if (sd_bus_message_new_method_call(facade->bus, &call, NIGHTTIME_SERVICE, NIGHTTIME_PATH,
            NIGHTTIME_INTERFACE, "Subscribe") < 0) {
        return;
    }
    if (sd_bus_message_open_container(call, 'a', "{sv}") >= 0 && sd_bus_message_close_container(call) >= 0) {
        sd_bus_call_async(facade->bus, NULL, call, subscribed, facade, 5 * 1000000ULL);
    }
    sd_bus_message_unref(call);
}

static int schedule_refreshed(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    deliver_schedule(userdata, m);
    return 0;
}

// An inhibition ends when the client that took it leaves the bus.
static int owner_changed(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_facade *facade = userdata;
    const char *name, *old_owner, *new_owner;
    if (sd_bus_message_read(m, "sss", &name, &old_owner, &new_owner) < 0) {
        return 0;
    }
    if (!strcmp(name, NIGHTTIME_SERVICE) && *new_owner) {
        subscribe_night_time(facade);
        return 0;
    }
    if (*new_owner || !*old_owner) {
        return 0;
    }
    const bool was = facade->inhibition_count > 0;
    for (size_t i = 0; i < facade->inhibition_count;) {
        if (!strcmp(facade->inhibitions[i].sender, old_owner)) {
            drop_inhibition(facade, i);
        } else {
            i++;
        }
    }
    if (was && facade->inhibition_count == 0) {
        inhibitions_changed(facade, true);
    }
    return 0;
}

void kwin_facade_nightlight_changed(struct kwin_facade *facade) {
    if (!facade) return;
    const struct kwin_facade_nightlight now = nightlight_now(facade), *was = &facade->announced_nightlight;
    if (now.available == was->available && now.enabled == was->enabled && now.running == was->running
            && now.inhibited == was->inhibited && now.daylight == was->daylight && now.current_k == was->current_k
            && now.target_k == was->target_k && now.mode == was->mode) {
        return;
    }
    facade->announced_nightlight = now;
    sd_bus_emit_properties_changed(facade->bus, NIGHTLIGHT_PATH, NIGHTLIGHT_INTERFACE, "inhibited", "enabled",
        "running", "available", "currentTemperature", "targetTemperature", "mode", "daylight", NULL);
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
    facade->loop = loop;
    facade->announced_available = current_available(facade);
    facade->announced_mode = current_mode(facade);
    if (sd_event_new(&facade->event) < 0 || sd_bus_attach_event(facade->bus, facade->event, 0) < 0
            || sd_bus_add_object_vtable(facade->bus, &facade->kwin_slot, "/KWin", "org.kde.KWin",
                kwin_vtable, facade) < 0
            || sd_bus_add_object_vtable(facade->bus, &facade->tablet_slot, TABLET_PATH, TABLET_INTERFACE,
                tablet_vtable, facade) < 0
            || sd_bus_add_object_vtable(facade->bus, &facade->carabiner_slot, CARABINER_PATH, CARABINER_INTERFACE,
                carabiner_vtable, facade) < 0
            || sd_bus_add_object_vtable(facade->bus, &facade->displays_slot, CARABINER_PATH, DISPLAYS_INTERFACE,
                displays_vtable, facade) < 0
            || sd_bus_add_object_vtable(facade->bus, &facade->rules_slot, CARABINER_PATH, RULES_INTERFACE,
                rules_vtable, facade) < 0
            || sd_bus_add_object_vtable(facade->bus, &facade->nightlight_slot, NIGHTLIGHT_PATH, NIGHTLIGHT_INTERFACE,
                nightlight_vtable, facade) < 0
            || sd_bus_match_signal(facade->bus, &facade->owner_slot, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                "org.freedesktop.DBus", "NameOwnerChanged", owner_changed, facade) < 0
            || sd_bus_match_signal(facade->bus, &facade->schedule_slot, NIGHTTIME_SERVICE, NIGHTTIME_PATH,
                NIGHTTIME_INTERFACE, "Refreshed", schedule_refreshed, facade) < 0) {
        kwin_facade_destroy(facade);
        return NULL;
    }
    if (kwin_virtual_desktops_attach(facade->callbacks.virtual_desktops, facade->bus, desktops_sender_allowed, facade) < 0) {
        wlr_log(WLR_ERROR, "Could not serve /VirtualDesktopManager on the session bus");
    }
    bus_call_log_init(&facade->call_log, KWIN_SERVICE, facade->bus, &facade->call_log_slot);
    facade->source = wl_event_loop_add_fd(loop, sd_event_get_fd(facade->event), WL_EVENT_READABLE, bus_ready, facade);
    if (!facade->source) {
        kwin_facade_destroy(facade);
        return NULL;
    }
    if (facade->callbacks.bus_attached) facade->callbacks.bus_attached(facade->callbacks.data, facade->bus);
    bus_ready(-1, 0, facade);
    subscribe_night_time(facade);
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
    if (sd_bus_request_name(facade->bus, CARABINER_SERVICE, 0) < 0) {
        wlr_log(WLR_INFO, "Not serving " CARABINER_SERVICE "; settings cannot be opened through the compositor");
    }
    wlr_log(WLR_INFO, "Serving a partial " KWIN_SERVICE " on the session bus");
    return facade;
}

bool kwin_facade_name_has_owner(struct kwin_facade *facade, const char *name) {
    if (!facade || !facade->bus) return false;
    sd_bus_creds *creds = NULL;
    const int r = sd_bus_get_name_creds(facade->bus, name, SD_BUS_CREDS_UNIQUE_NAME, &creds);
    sd_bus_creds_unref(creds);
    return r >= 0;
}

void kwin_facade_destroy(struct kwin_facade *facade) {
    if (!facade) return;
    if (facade->bus && facade->callbacks.bus_attached) facade->callbacks.bus_attached(facade->callbacks.data, NULL);
    if (facade->source) wl_event_source_remove(facade->source);
    sd_bus_slot_unref(facade->kwin_slot);
    sd_bus_slot_unref(facade->tablet_slot);
    sd_bus_slot_unref(facade->nightlight_slot);
    sd_bus_slot_unref(facade->owner_slot);
    sd_bus_slot_unref(facade->schedule_slot);
    sd_bus_slot_unref(facade->carabiner_slot);
    sd_bus_slot_unref(facade->displays_slot);
    sd_bus_slot_unref(facade->rules_slot);
    kwin_virtual_desktops_detach(facade->callbacks.virtual_desktops);
    if (facade->revert_timer) wl_event_source_remove(facade->revert_timer);
    free(facade->revert_requests);
    for (size_t i = 0; i < facade->inhibition_count; i++) {
        free(facade->inhibitions[i].sender);
    }
    free(facade->inhibitions);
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

bool kwin_facade_name_has_owner(struct kwin_facade *facade, const char *name) {
    (void)facade;
    (void)name;
    return false;
}

void kwin_facade_displays_changed(struct kwin_facade *facade) {
    (void)facade;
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

void kwin_facade_nightlight_changed(struct kwin_facade *facade) {
    (void)facade;
}

#endif
