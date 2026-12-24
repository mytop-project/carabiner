#include "cursor_theme_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wlr/config.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/util/log.h>
#include <wlr/xcursor.h>
#if WLR_HAS_XWAYLAND
#include <wlr/xwayland/xwayland.h>
#endif

#define FALLBACK_THEME "breeze_cursors"   // KWin's Cursor::fallbackThemeName()

// What the compositor last put on its one cursor: an xcursor by name, or a client's surface (or nothing).
static struct wlr_cursor *shown_cursor;
static char shown_name[64];
static bool shown_is_xcursor;
static cursor_theme_image_observer image_observer;
static void *image_observer_data;

void cursor_theme_observe_image(cursor_theme_image_observer observer, void *data) {
    image_observer = observer;
    image_observer_data = data;
}

const char *cursor_theme_shown_xcursor(void) {
    return shown_is_xcursor ? shown_name : NULL;
}

void cursor_theme_set_xcursor(struct wlr_cursor *cursor, struct wlr_xcursor_manager *manager, const char *name) {
    shown_cursor = cursor;
    shown_is_xcursor = name != NULL;
    snprintf(shown_name, sizeof(shown_name), "%s", name ? name : "");
    wlr_cursor_set_xcursor(cursor, manager, name);
    if (image_observer) image_observer(image_observer_data, name, NULL, 0, 0);
}

void cursor_theme_set_surface(struct wlr_cursor *cursor, struct wlr_surface *surface, int32_t hotspot_x,
        int32_t hotspot_y) {
    shown_cursor = cursor;
    shown_is_xcursor = false;
    shown_name[0] = '\0';
    wlr_cursor_set_surface(cursor, surface, hotspot_x, hotspot_y);
    if (image_observer) image_observer(image_observer_data, NULL, surface, hotspot_x, hotspot_y);
}

static bool has_default_cursor(struct wlr_xcursor_manager *manager) {
    return wlr_xcursor_manager_load(manager, 1) && wlr_xcursor_manager_get_xcursor(manager, "default", 1);
}

struct wlr_xcursor_manager *cursor_theme_manager_create(const struct cursor_theme_choice *choice) {
    const char *names[] = {choice->name, FALLBACK_THEME, NULL};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (i > 0 && names[i] && !strcmp(names[i], choice->name)) continue;
        struct wlr_xcursor_manager *manager = wlr_xcursor_manager_create(names[i], (uint32_t)choice->size);
        if (!manager) continue;
        // wlroots' built-in cursors (names[2] == NULL) are the last resort and always usable.
        if (!names[i] || has_default_cursor(manager)) {
            if (i > 0) {
                wlr_log(WLR_INFO, "Cursor theme \"%s\" has no cursors; using %s", choice->name,
                    names[i] ? names[i] : "the built-in cursors");
            }
            return manager;
        }
        wlr_xcursor_manager_destroy(manager);
    }
    return NULL;
}

void cursor_theme_set_xwayland_cursor(struct wlr_xcursor_manager *manager, struct wlr_xwayland *xwayland) {
#if WLR_HAS_XWAYLAND
    if (!manager || !xwayland || !wlr_xcursor_manager_load(manager, 1)) return;
    struct wlr_xcursor *xcursor = wlr_xcursor_manager_get_xcursor(manager, "default", 1);
    if (!xcursor || xcursor->image_count == 0) return;
    const struct wlr_xcursor_image *image = xcursor->images[0];
    wlr_xwayland_set_cursor(xwayland, image->buffer, image->width * 4, image->width, image->height,
        (int32_t)image->hotspot_x, (int32_t)image->hotspot_y);
#else
    (void)manager;
    (void)xwayland;
#endif
}

bool cursor_theme_apply(struct wlr_cursor *cursor, struct wlr_xcursor_manager **manager,
        struct cursor_theme_choice *current, const struct cursor_theme_choice *choice, struct wlr_xwayland *xwayland) {
    if (cursor_theme_choice_equal(current, choice)) return false;
    struct wlr_xcursor_manager *next = cursor_theme_manager_create(choice);
    if (!next) {
        wlr_log(WLR_ERROR, "Could not load cursor theme \"%s\" at size %d; keeping \"%s\"", choice->name,
            choice->size, current->name);
        return false;
    }
    struct wlr_xcursor_manager *previous = *manager;
    *manager = next;
    // The old manager may only go once the cursor no longer draws from it. A client's cursor surface doesn't.
    if (cursor && shown_cursor == cursor && shown_is_xcursor) {
        wlr_cursor_set_xcursor(cursor, next, shown_name);
        if (image_observer) image_observer(image_observer_data, shown_name, NULL, 0, 0);
    }
    if (previous) wlr_xcursor_manager_destroy(previous);
    *current = *choice;
    cursor_theme_set_xwayland_cursor(next, xwayland);
    wlr_log(WLR_INFO, "Cursor theme is now \"%s\" at size %d", current->name, current->size);
    return true;
}

#ifdef MYTOP_HAVE_LOGIND
#include <systemd/sd-bus.h>

struct cursor_theme_watch {
    sd_bus_slot *slot;
    void (*changed)(void *data);
    void *data;
};

static int notify_change(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct cursor_theme_watch *watch = userdata;
    int32_t type = -1, arg = -1;
    if (sd_bus_message_read(m, "ii", &type, &arg) >= 0 && type == CURSOR_THEME_NOTIFY_TYPE) {
        watch->changed(watch->data);
    }
    return 0;
}

void *cursor_theme_watch(void *sd_bus_handle, void (*changed)(void *data), void *data) {
    if (!sd_bus_handle || !changed) return NULL;
    struct cursor_theme_watch *watch = calloc(1, sizeof(*watch));
    if (!watch) return NULL;
    watch->changed = changed;
    watch->data = data;
    if (sd_bus_match_signal(sd_bus_handle, &watch->slot, NULL, "/KGlobalSettings", "org.kde.KGlobalSettings",
            "notifyChange", notify_change, watch) < 0) {
        wlr_log(WLR_ERROR, "The cursor theme won't follow KGlobalSettings.notifyChange");
        free(watch);
        return NULL;
    }
    return watch;
}

void cursor_theme_unwatch(void *opaque) {
    struct cursor_theme_watch *watch = opaque;
    if (!watch) return;
    sd_bus_slot_unref(watch->slot);
    free(watch);
}

#else

void *cursor_theme_watch(void *sd_bus_handle, void (*changed)(void *data), void *data) {
    (void)sd_bus_handle;
    (void)changed;
    (void)data;
    return NULL;
}

void cursor_theme_unwatch(void *watch) {
    (void)watch;
}

#endif
