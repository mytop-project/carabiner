#include "kde_keystate.h"

#include <stdlib.h>
#include <string.h>

#include <xkbcommon/xkbcommon.h>

#include "keystate-server-protocol.h"

#define KEYSTATE_VERSION 5

struct kde_keystate {
    struct wl_global *global;
    struct kde_keystate_host host;
    struct wl_list resources;
    struct kde_keystate_state state;
};

static void send_states(struct kde_keystate *keystate, struct wl_resource *resource) {
    const uint32_t version = (uint32_t)wl_resource_get_version(resource);
    const bool pressed_ok = version >= ORG_KDE_KWIN_KEYSTATE_STATE_PRESSED_SINCE_VERSION && keystate->host.may_see_pressed
        && keystate->host.may_see_pressed(keystate->host.data, wl_resource_get_client(resource));
    // KeyStateInterfacePrivate::fetchStates: Scroll Lock, the modifiers from version 5, then Caps and Num Lock.
    static const enum kde_keystate_key order[] = {KDE_KEYSTATE_SCROLL, KDE_KEYSTATE_ALT, KDE_KEYSTATE_SHIFT,
        KDE_KEYSTATE_CONTROL, KDE_KEYSTATE_META, KDE_KEYSTATE_ALTGR, KDE_KEYSTATE_CAPS, KDE_KEYSTATE_NUM};
    for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
        const enum kde_keystate_key key = order[i];
        if (key >= KDE_KEYSTATE_ALT && key <= KDE_KEYSTATE_ALTGR
                && version < ORG_KDE_KWIN_KEYSTATE_KEY_ALT_SINCE_VERSION) {
            continue;
        }
        uint32_t value = keystate->state.keys[key];
        if (value == KDE_KEYSTATE_PRESSED && !pressed_ok) value = KDE_KEYSTATE_UNLOCKED;
        org_kde_kwin_keystate_send_stateChanged(resource, (uint32_t)key, value);
    }
}

static void fetch_states(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    struct kde_keystate *keystate = wl_resource_get_user_data(resource);
    if (keystate) send_states(keystate, resource);
}

static void destroy_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct org_kde_kwin_keystate_interface keystate_impl = {
    .fetchStates = fetch_states,
    .destroy = destroy_request,
};

static void resource_unlink(struct wl_resource *resource) {
    wl_list_remove(wl_resource_get_link(resource));
}

static void bind_keystate(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct kde_keystate *keystate = data;
    struct wl_resource *resource = wl_resource_create(client, &org_kde_kwin_keystate_interface, (int)version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &keystate_impl, keystate, resource_unlink);
    wl_list_insert(&keystate->resources, wl_resource_get_link(resource));
}

struct kde_keystate *kde_keystate_create(struct wl_display *display, const struct kde_keystate_host *host) {
    struct kde_keystate *keystate = calloc(1, sizeof(*keystate));
    if (!keystate) return NULL;
    if (host) keystate->host = *host;
    wl_list_init(&keystate->resources);
    keystate->global = wl_global_create(display, &org_kde_kwin_keystate_interface, KEYSTATE_VERSION, keystate,
        bind_keystate);
    if (!keystate->global) {
        free(keystate);
        return NULL;
    }
    return keystate;
}

void kde_keystate_destroy(struct kde_keystate *keystate) {
    if (!keystate) return;
    struct wl_resource *resource, *next;
    wl_resource_for_each_safe(resource, next, &keystate->resources) {
        wl_resource_set_user_data(resource, NULL);
        wl_resource_set_destructor(resource, NULL);
        wl_list_remove(wl_resource_get_link(resource));
        wl_list_init(wl_resource_get_link(resource));
    }
    wl_global_destroy(keystate->global);
    free(keystate);
}

// The fetchStates lambda: locked before latched before pressed.
static uint8_t value_for(uint32_t mask, uint32_t depressed, uint32_t latched, uint32_t locked) {
    if (!mask) return KDE_KEYSTATE_UNLOCKED;
    if (locked & mask) return KDE_KEYSTATE_LOCKED;
    if (latched & mask) return KDE_KEYSTATE_LATCHED;
    if (depressed & mask) return KDE_KEYSTATE_PRESSED;
    return KDE_KEYSTATE_UNLOCKED;
}

void kde_keystate_from_mods(struct kde_keystate_state *state, const struct kde_keystate_masks *masks,
        uint32_t depressed, uint32_t latched, uint32_t locked, bool scroll_lock) {
    memset(state, 0, sizeof(*state));
    state->keys[KDE_KEYSTATE_CAPS] = value_for(masks->caps, depressed, latched, locked);
    state->keys[KDE_KEYSTATE_NUM] = value_for(masks->num, depressed, latched, locked);
    state->keys[KDE_KEYSTATE_SCROLL] = scroll_lock ? KDE_KEYSTATE_LOCKED : KDE_KEYSTATE_UNLOCKED;
    state->keys[KDE_KEYSTATE_ALT] = value_for(masks->alt, depressed, latched, locked);
    state->keys[KDE_KEYSTATE_CONTROL] = value_for(masks->control, depressed, latched, locked);
    state->keys[KDE_KEYSTATE_SHIFT] = value_for(masks->shift, depressed, latched, locked);
    state->keys[KDE_KEYSTATE_META] = value_for(masks->meta, depressed, latched, locked);
    state->keys[KDE_KEYSTATE_ALTGR] = value_for(masks->altgr, depressed, latched, locked);
}

void kde_keystate_update(struct kde_keystate *keystate, const struct kde_keystate_state *state) {
    if (!keystate || !memcmp(state, &keystate->state, sizeof(*state))) return;
    keystate->state = *state;
    struct wl_resource *resource;
    wl_resource_for_each(resource, &keystate->resources) {
        send_states(keystate, resource);
    }
}

static uint32_t mod_mask(struct xkb_keymap *keymap, const char *name) {
    const xkb_mod_index_t index = keymap ? xkb_keymap_mod_get_index(keymap, name) : XKB_MOD_INVALID;
    return index == XKB_MOD_INVALID || index >= 32 ? 0 : 1u << index;
}

void kde_keystate_masks_from_keymap(struct kde_keystate_masks *masks, struct xkb_keymap *keymap) {
    masks->caps = mod_mask(keymap, XKB_MOD_NAME_CAPS);
    masks->num = mod_mask(keymap, XKB_MOD_NAME_NUM);
    masks->alt = mod_mask(keymap, XKB_MOD_NAME_ALT);
    masks->control = mod_mask(keymap, XKB_MOD_NAME_CTRL);
    masks->shift = mod_mask(keymap, XKB_MOD_NAME_SHIFT);
    masks->meta = mod_mask(keymap, XKB_MOD_NAME_LOGO);
    masks->altgr = mod_mask(keymap, "Mod5"); // Xkb::Mod5
}
