#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

// org_kde_kwin_keystate version 5 (plasma-wayland-protocols keystate.xml), as
// KWin serves it (kwin src/wayland/keystate.cpp), for Plasma's keyboard
// indicator: Caps Lock, Num Lock and Scroll Lock, and from version 5 the
// modifiers Alt, Control, Shift, Meta and AltGr (tracker #1017 piece A, K2).
//
// Every client may read the lock and latch state, as on KDE. Whether a
// modifier is being held is shown only to the client `may_see_pressed` names
// (the desktop shell): the compositor is a security boundary, and the moment
// a modifier goes down is part of what someone types.

enum kde_keystate_key {
    KDE_KEYSTATE_CAPS, KDE_KEYSTATE_NUM, KDE_KEYSTATE_SCROLL,
    KDE_KEYSTATE_ALT, KDE_KEYSTATE_CONTROL, KDE_KEYSTATE_SHIFT, KDE_KEYSTATE_META, KDE_KEYSTATE_ALTGR,
    KDE_KEYSTATE_KEYS,
};

enum kde_keystate_value { KDE_KEYSTATE_UNLOCKED, KDE_KEYSTATE_LATCHED, KDE_KEYSTATE_LOCKED, KDE_KEYSTATE_PRESSED };

struct kde_keystate_state {
    uint8_t keys[KDE_KEYSTATE_KEYS]; // enum kde_keystate_value per enum kde_keystate_key
};

struct kde_keystate_host {
    void *data;
    // True for the client that may see held modifiers. Optional: without it nobody does.
    bool (*may_see_pressed)(void *data, const struct wl_client *client);
};

struct kde_keystate;

struct kde_keystate *kde_keystate_create(struct wl_display *display, const struct kde_keystate_host *host);
void kde_keystate_destroy(struct kde_keystate *keystate);

// The state from xkb modifier masks: `depressed`, `latched` and `locked` as
// wlroots reports them, the modifier bits of the keymap, and Scroll Lock's LED.
struct kde_keystate_masks {
    uint32_t caps, num, alt, control, shift, meta, altgr;
};
void kde_keystate_from_mods(struct kde_keystate_state *state, const struct kde_keystate_masks *masks,
    uint32_t depressed, uint32_t latched, uint32_t locked, bool scroll_lock);

struct xkb_keymap;
// The modifier bits KWin reports (Lock, Mod2, Mod1, Control, Shift, Mod4, Mod5) in `keymap`; 0 for missing ones.
void kde_keystate_masks_from_keymap(struct kde_keystate_masks *masks, struct xkb_keymap *keymap);

// Sends the state to every bound client when it differs from the last one.
void kde_keystate_update(struct kde_keystate *keystate, const struct kde_keystate_state *state);
