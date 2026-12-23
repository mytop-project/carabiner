// org_kde_kwin_keystate v5 as KWin sends it: Scroll Lock, the modifiers, Caps and Num Lock on fetchStates and
// on every change; held modifiers only for the shell (tracker #1017 piece A).
#include "harness.h"
#include "kde_keystate.h"
#include "keystate-client-protocol.h"

static struct wl_client *shell_client;

static bool may_see_pressed(void *data, const struct wl_client *client) {
    (void)data;
    return client == shell_client;
}

struct seen {
    int events;
    uint32_t state[8];
};

static void on_state(void *data, struct org_kde_kwin_keystate *keystate, uint32_t key, uint32_t state) {
    (void)keystate;
    struct seen *seen = data;
    seen->events++;
    if (key < 8) seen->state[key] = state;
}

static const struct org_kde_kwin_keystate_listener listener = {.stateChanged = on_state};

int main(void) {
    harness_start();
    const struct kde_keystate_host host = {.may_see_pressed = may_see_pressed};
    struct kde_keystate *module = kde_keystate_create(harness_display, &host);
    REQUIRE(module != NULL);

    struct harness_client *shell = harness_connect(&shell_client);
    struct harness_client *other = harness_connect(NULL);
    struct harness_client *old = harness_connect(NULL);
    const struct harness_global *global = harness_find(other, "org_kde_kwin_keystate");
    CHECK(global && global->version == 5);
    struct org_kde_kwin_keystate *shell_state = harness_bind(shell, &org_kde_kwin_keystate_interface, 5);
    struct org_kde_kwin_keystate *other_state = harness_bind(other, &org_kde_kwin_keystate_interface, 5);
    struct org_kde_kwin_keystate *old_state = harness_bind(old, &org_kde_kwin_keystate_interface, 3);
    REQUIRE(shell_state && other_state && old_state);
    struct seen shell_seen = {0}, other_seen = {0}, old_seen = {0};
    org_kde_kwin_keystate_add_listener(shell_state, &listener, &shell_seen);
    org_kde_kwin_keystate_add_listener(other_state, &listener, &other_seen);
    org_kde_kwin_keystate_add_listener(old_state, &listener, &old_seen);
    harness_pump();

    org_kde_kwin_keystate_fetchStates(other_state);
    org_kde_kwin_keystate_fetchStates(old_state);
    harness_pump();
    CHECK(other_seen.events == 8); // Scroll Lock, five modifiers, Caps Lock, Num Lock
    CHECK(old_seen.events == 3);   // before version 5: the three lock keys only

    // Num Lock locked, Shift latched (sticky keys), Control held.
    const struct kde_keystate_masks masks = {.caps = 0x2, .num = 0x10, .alt = 0x8, .control = 0x4, .shift = 0x1,
        .meta = 0x40, .altgr = 0x80};
    struct kde_keystate_state state;
    kde_keystate_from_mods(&state, &masks, 0x4, 0x1, 0x10, true);
    CHECK(state.keys[KDE_KEYSTATE_NUM] == KDE_KEYSTATE_LOCKED && state.keys[KDE_KEYSTATE_SHIFT] == KDE_KEYSTATE_LATCHED);
    CHECK(state.keys[KDE_KEYSTATE_CONTROL] == KDE_KEYSTATE_PRESSED && state.keys[KDE_KEYSTATE_SCROLL] == KDE_KEYSTATE_LOCKED);
    CHECK(state.keys[KDE_KEYSTATE_CAPS] == KDE_KEYSTATE_UNLOCKED);
    kde_keystate_update(module, &state);
    harness_pump();
    CHECK(shell_seen.events == 8 && other_seen.events == 16 && old_seen.events == 6);
    CHECK(shell_seen.state[ORG_KDE_KWIN_KEYSTATE_KEY_NUMLOCK] == ORG_KDE_KWIN_KEYSTATE_STATE_LOCKED);
    CHECK(shell_seen.state[ORG_KDE_KWIN_KEYSTATE_KEY_SHIFT] == ORG_KDE_KWIN_KEYSTATE_STATE_LATCHED);
    CHECK(shell_seen.state[ORG_KDE_KWIN_KEYSTATE_KEY_CONTROL] == ORG_KDE_KWIN_KEYSTATE_STATE_PRESSED);
    CHECK(other_seen.state[ORG_KDE_KWIN_KEYSTATE_KEY_CONTROL] == ORG_KDE_KWIN_KEYSTATE_STATE_UNLOCKED);
    CHECK(other_seen.state[ORG_KDE_KWIN_KEYSTATE_KEY_SCROLLLOCK] == ORG_KDE_KWIN_KEYSTATE_STATE_LOCKED);

    // The same state again sends nothing.
    kde_keystate_update(module, &state);
    harness_pump();
    CHECK(shell_seen.events == 8);

    org_kde_kwin_keystate_destroy(old_state);
    harness_pump();
    kde_keystate_destroy(module);
    org_kde_kwin_keystate_fetchStates(other_state); // after the global is gone: ignored, no crash
    harness_pump();
    return harness_finish("kde keystate");
}
