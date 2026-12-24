#include "kwin_window_info.h"

#include <stdlib.h>
#include <string.h>

#ifdef MYTOP_HAVE_LOGIND

#include <errno.h>
#include <stdarg.h>
#include <systemd/sd-bus.h>

#define KWIN_PATH "/KWin"
#define KWIN_INTERFACE "org.kde.KWin"
#define PICK_WAITING_MAX 4

struct kwin_window_info {
    sd_bus *bus;
    sd_bus_slot *slot;
    struct kwin_window_info_callbacks callbacks;
    sd_bus_message *waiting[PICK_WAITING_MAX];
    size_t waiting_count;
};

static int append_entry(sd_bus_message *m, const char *key, const char *type, ...) {
    int r = sd_bus_message_open_container(m, 'e', "sv");
    if (r < 0) return r;
    r = sd_bus_message_append(m, "s", key);
    if (r < 0) return r;
    r = sd_bus_message_open_container(m, 'v', type);
    if (r < 0) return r;
    va_list args;
    va_start(args, type);
    r = sd_bus_message_appendv(m, type, args);
    va_end(args);
    if (r < 0) return r;
    r = sd_bus_message_close_container(m);
    if (r < 0) return r;
    return sd_bus_message_close_container(m);
}

// clientToVariantMap's keys and types; an empty map when there is no window.
static int append_window(sd_bus_message *m, const struct kwin_window_info_data *w) {
    int r = sd_bus_message_open_container(m, 'a', "{sv}");
    if (r < 0 || !w) return r < 0 ? r : sd_bus_message_close_container(m);
    struct {
        const char *key;
        const char *value;
    } strings[] = {
        {"resourceClass", w->resource_class}, {"resourceName", w->resource_name}, {"desktopFile", w->desktop_file},
        {"role", ""}, {"caption", w->caption}, {"clientMachine", "localhost"}, {"uuid", w->uuid},
    };
    for (size_t i = 0; i < sizeof(strings) / sizeof(strings[0]); i++) {
        r = append_entry(m, strings[i].key, "s", strings[i].value);
        if (r < 0) return r;
    }
    struct {
        const char *key;
        bool value;
    } flags[] = {
        {"localhost", true}, {"minimized", w->minimized}, {"fullscreen", w->fullscreen},
        {"keepAbove", w->keep_above}, {"keepBelow", w->keep_below}, {"noBorder", w->no_border},
        {"skipTaskbar", w->skip_taskbar}, {"skipPager", w->skip_pager}, {"skipSwitcher", w->skip_switcher},
        {"maximizeHorizontal", w->maximize_horizontal}, {"maximizeVertical", w->maximize_vertical},
        {"excludeFromCapture", false}, {"hasTransientParent", w->has_transient_parent},
    };
    for (size_t i = 0; i < sizeof(flags) / sizeof(flags[0]); i++) {
        r = append_entry(m, flags[i].key, "b", (int)flags[i].value);
        if (r < 0) return r;
    }
    struct {
        const char *key;
        int value;
    } numbers[] = {
        {"type", w->type}, {"x", w->x}, {"y", w->y}, {"width", w->width}, {"height", w->height},
        {"decorationPolicy", 0}, {"layer", 2}, {"pid", w->pid},
    };
    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++) {
        r = append_entry(m, numbers[i].key, "i", numbers[i].value);
        if (r < 0) return r;
    }
    r = sd_bus_message_open_container(m, 'e', "sv");
    if (r >= 0) r = sd_bus_message_append(m, "s", "desktops");
    if (r >= 0) r = sd_bus_message_open_container(m, 'v', "as");
    char *ids[26] = {0};
    for (int i = 0; i < w->desktop_count && i < 25; i++) ids[i] = (char *)w->desktops[i];
    if (r >= 0) r = sd_bus_message_append_strv(m, ids);
    if (r >= 0) r = sd_bus_message_close_container(m);
    if (r >= 0) r = sd_bus_message_close_container(m);
    if (r < 0) return r;
    return sd_bus_message_close_container(m);
}

static int reply_window(sd_bus_message *call, const struct kwin_window_info_data *window) {
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(call, &reply);
    if (r >= 0) r = append_window(reply, window);
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r;
}

static int method_get_window_info(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_window_info *info = userdata;
    const char *uuid = NULL;
    int r = sd_bus_message_read(m, "s", &uuid);
    if (r < 0) return r;
    if (!info->callbacks.sender_allowed || !info->callbacks.sender_allowed(info->callbacks.data, m)) {
        return sd_bus_error_set(error, SD_BUS_ERROR_ACCESS_DENIED, "Window details are for the settings program");
    }
    struct kwin_window_info_data window;
    memset(&window, 0, sizeof(window));
    const bool found = uuid && info->callbacks.lookup && info->callbacks.lookup(info->callbacks.data, uuid, &window);
    // KWin answers an unknown id with an empty map.
    return reply_window(m, found ? &window : NULL);
}

static int method_query_window_info(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_window_info *info = userdata;
    if (!info->callbacks.sender_allowed || !info->callbacks.sender_allowed(info->callbacks.data, m)) {
        return sd_bus_error_set(error, SD_BUS_ERROR_ACCESS_DENIED, "Window details are for the settings program");
    }
    if (info->waiting_count == PICK_WAITING_MAX) {
        return sd_bus_error_set(error, "org.kde.KWin.Error.InvalidWindow", "Too many window picks waiting");
    }
    if (info->waiting_count == 0 && (!info->callbacks.start_pick || !info->callbacks.start_pick(info->callbacks.data))) {
        return sd_bus_error_set(error, "org.kde.KWin.Error.UserCancel", "No window can be picked now");
    }
    info->waiting[info->waiting_count++] = sd_bus_message_ref(m);
    return 1; // answered later, from kwin_window_info_pick_finished
}

static const sd_bus_vtable window_info_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("getWindowInfo", "s", "a{sv}", method_get_window_info, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("queryWindowInfo", "", "a{sv}", method_query_window_info, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

struct kwin_window_info *kwin_window_info_create(void *sd_bus_handle, const struct kwin_window_info_callbacks *callbacks) {
    if (!sd_bus_handle || !callbacks) return NULL;
    struct kwin_window_info *info = calloc(1, sizeof(*info));
    if (!info) return NULL;
    info->bus = sd_bus_ref(sd_bus_handle);
    info->callbacks = *callbacks;
    if (sd_bus_add_object_vtable(info->bus, &info->slot, KWIN_PATH, KWIN_INTERFACE, window_info_vtable, info) < 0) {
        sd_bus_unref(info->bus);
        free(info);
        return NULL;
    }
    return info;
}

void kwin_window_info_pick_finished(struct kwin_window_info *info, const struct kwin_window_info_data *window) {
    if (!info) return;
    for (size_t i = 0; i < info->waiting_count; i++) {
        sd_bus_message *call = info->waiting[i];
        if (window) {
            reply_window(call, window);
        } else {
            sd_bus_reply_method_errorf(call, "org.kde.KWin.Error.UserCancel", "The window pick was cancelled");
        }
        sd_bus_message_unref(call);
    }
    info->waiting_count = 0;
}

bool kwin_window_info_picking(const struct kwin_window_info *info) {
    return info && info->waiting_count > 0;
}

void kwin_window_info_destroy(struct kwin_window_info *info) {
    if (!info) return;
    kwin_window_info_pick_finished(info, NULL);
    sd_bus_slot_unref(info->slot);
    sd_bus_unref(info->bus);
    free(info);
}

#else // !MYTOP_HAVE_LOGIND

struct kwin_window_info {
    int unused;
};

struct kwin_window_info *kwin_window_info_create(void *sd_bus_handle, const struct kwin_window_info_callbacks *callbacks) {
    (void)sd_bus_handle;
    (void)callbacks;
    return NULL;
}

void kwin_window_info_destroy(struct kwin_window_info *info) {
    (void)info;
}

void kwin_window_info_pick_finished(struct kwin_window_info *info, const struct kwin_window_info_data *window) {
    (void)info;
    (void)window;
}

bool kwin_window_info_picking(const struct kwin_window_info *info) {
    (void)info;
    return false;
}

#endif
