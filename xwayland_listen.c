#include "xwayland_listen.h"

#include <stdlib.h>
#include <string.h>

#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_seat.h>
#include <xkbcommon/xkbcommon.h>

#define MAX_SHARED_KEYS 32

struct xwayland_listen {
    struct wlr_seat *seat;
    struct wl_client *client;
    struct xwayland_settings settings;
    uint32_t shared_keys[MAX_SHARED_KEYS];   // presses sent to Xwayland whose release hasn't been
    size_t shared_count;
    struct wlr_keyboard_modifiers sent_modifiers;
    bool modifiers_sent;
};

struct xwayland_listen *xwayland_listen_create(struct wlr_seat *seat) {
    struct xwayland_listen *listen = calloc(1, sizeof(*listen));
    if (!listen) return NULL;
    listen->seat = seat;
    listen->settings.eavesdrops = XWAYLAND_EAVESDROPS_COMBINATIONS;
    return listen;
}

void xwayland_listen_destroy(struct xwayland_listen *listen) {
    free(listen);
}

void xwayland_listen_set_settings(struct xwayland_listen *listen, const struct xwayland_settings *settings) {
    if (listen) listen->settings = *settings;
}

void xwayland_listen_set_client(struct xwayland_listen *listen, struct wl_client *client) {
    if (!listen || listen->client == client) return;
    listen->client = client;
    listen->shared_count = 0;
    listen->modifiers_sent = false;
}

// Xwayland's seat client while it is running and does not itself have keyboard focus (KWin: a key for a focused
// X11 window already reached it).
static struct wlr_seat_client *target(struct xwayland_listen *listen, bool keyboard) {
    if (!listen || !listen->client) return NULL;
    struct wlr_seat_client *focused = keyboard ? listen->seat->keyboard_state.focused_client
        : listen->seat->pointer_state.focused_client;
    if (focused && focused->client == listen->client) return NULL;
    return wlr_seat_client_for_wl_client(listen->seat, listen->client);
}

static bool forget_key(struct xwayland_listen *listen, uint32_t keycode) {
    for (size_t i = 0; i < listen->shared_count; i++) {
        if (listen->shared_keys[i] == keycode) {
            listen->shared_keys[i] = listen->shared_keys[--listen->shared_count];
            return true;
        }
    }
    return false;
}

static bool modifiers_equal(const struct wlr_keyboard_modifiers *a, const struct wlr_keyboard_modifiers *b) {
    return a->depressed == b->depressed && a->latched == b->latched && a->locked == b->locked && a->group == b->group;
}

void xwayland_listen_key(struct xwayland_listen *listen, struct wlr_keyboard *keyboard, uint32_t time_msec,
        uint32_t keycode, bool pressed, bool allowed) {
    if (!listen) return;
    // Once Xwayland has focus again it gets keys the normal way; forget what was in flight (KWin releases those
    // keys on the focus change; wlroots sends Xwayland the pressed keys with wl_keyboard.enter instead).
    if (listen->client && listen->seat->keyboard_state.focused_client
            && listen->seat->keyboard_state.focused_client->client == listen->client) {
        listen->shared_count = 0;
        listen->modifiers_sent = false;
        return;
    }
    struct wlr_seat_client *seat_client = target(listen, true);
    if (!seat_client || !keyboard) return;
    bool send = false;
    if (pressed) {
        if (allowed && listen->shared_count < MAX_SHARED_KEYS) {
            const xkb_keysym_t keysym = keyboard->xkb_state
                ? xkb_state_key_get_one_sym(keyboard->xkb_state, keycode + 8) : XKB_KEY_NoSymbol;
            const uint32_t mods = wlr_keyboard_get_modifiers(keyboard);
            send = xwayland_settings_key_shared(&listen->settings, keysym, mods & WLR_MODIFIER_CTRL,
                mods & WLR_MODIFIER_ALT, mods & WLR_MODIFIER_LOGO);
            if (send) {
                forget_key(listen, keycode);
                listen->shared_keys[listen->shared_count++] = keycode;
            }
        }
    } else {
        send = forget_key(listen, keycode);
    }
    if (!send) return;
    const uint32_t serial = wl_display_next_serial(listen->seat->display);
    struct wl_resource *resource;
    wl_resource_for_each(resource, &seat_client->keyboards) {
        wl_keyboard_send_key(resource, serial, time_msec, keycode,
            pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
    }
    const struct wlr_keyboard_modifiers *mods = &keyboard->modifiers;
    if (!listen->modifiers_sent || !modifiers_equal(&listen->sent_modifiers, mods)) {
        const uint32_t mods_serial = wl_display_next_serial(listen->seat->display);
        wl_resource_for_each(resource, &seat_client->keyboards) {
            wl_keyboard_send_modifiers(resource, mods_serial, mods->depressed, mods->latched, mods->locked, mods->group);
        }
        listen->sent_modifiers = *mods;
        listen->modifiers_sent = true;
    }
}

void xwayland_listen_button(struct xwayland_listen *listen, uint32_t time_msec, uint32_t button, bool pressed,
        bool allowed) {
    if (!listen || !allowed || !xwayland_settings_button_shared(&listen->settings, button)) return;
    struct wlr_seat_client *seat_client = target(listen, false);
    if (!seat_client) return;
    const uint32_t serial = wl_display_next_serial(listen->seat->display);
    struct wl_resource *resource;
    wl_resource_for_each(resource, &seat_client->pointers) {
        wl_pointer_send_button(resource, serial, time_msec, button,
            pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
        if (wl_resource_get_version(resource) >= WL_POINTER_FRAME_SINCE_VERSION) wl_pointer_send_frame(resource);
    }
}

#ifdef MYTOP_HAVE_LOGIND
#include <systemd/sd-bus.h>
#include <wlr/util/log.h>

struct xwayland_settings_watch {
    sd_bus_slot *slot;
    void (*changed)(void *data);
    void *data;
};

static int kwinrc_changed(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)m;
    (void)error;
    struct xwayland_settings_watch *watch = userdata;
    watch->changed(watch->data);
    return 0;
}

void *xwayland_settings_watch(void *sd_bus_handle, void (*changed)(void *data), void *data) {
    if (!sd_bus_handle || !changed) return NULL;
    struct xwayland_settings_watch *watch = calloc(1, sizeof(*watch));
    if (!watch) return NULL;
    watch->changed = changed;
    watch->data = data;
    // KConfigWatcher's signal for a write with KConfig::Notify: path "/" + file name.
    if (sd_bus_match_signal(sd_bus_handle, &watch->slot, NULL, "/kwinrc", "org.kde.kconfig.notify", "ConfigChanged",
            kwinrc_changed, watch) < 0) {
        wlr_log(WLR_ERROR, "XWayland settings won't follow kwinrc change notices");
        free(watch);
        return NULL;
    }
    return watch;
}

void xwayland_settings_unwatch(void *opaque) {
    struct xwayland_settings_watch *watch = opaque;
    if (!watch) return;
    sd_bus_slot_unref(watch->slot);
    free(watch);
}

#else

void *xwayland_settings_watch(void *sd_bus_handle, void (*changed)(void *data), void *data) {
    (void)sd_bus_handle;
    (void)changed;
    (void)data;
    return NULL;
}

void xwayland_settings_unwatch(void *watch) {
    (void)watch;
}

#endif
