// Protocol tests for mytop_global_shortcuts_v1 (audit item G2): who may bind
// it, which keys the compositor holds for the host, and what happens when the
// host disappears or the session locks.

#include "harness.h"

#include "global_shortcuts.h"
#include "mytop-global-shortcuts-v1-client-protocol.h"

#define KEYSYM_E 0x65
#define KEYSYM_L 0x6c
#define MOD_SHIFT 1
#define MOD_LOGO 8
#define MOD_CTRL 2

static struct wl_client *host_client;
static bool session_locked;
static struct global_shortcuts *shortcuts;

static struct wl_client *authorized(void *data) {
    (void)data;
    return host_client;
}

static bool locked(void *data) {
    (void)data;
    return session_locked;
}

static bool filter(const struct wl_client *client, const struct wl_global *global, void *data) {
    (void)data;
    bool visible = false;
    if (global_shortcuts_filter_global(shortcuts, client, global, &visible)) {
        return visible;
    }
    return true;
}

struct host_state {
    int active;
    int events;
    uint32_t keycode, keysym, modifiers, state;
};

static void on_active(void *data, struct mytop_global_shortcuts_v1 *proxy, uint32_t active) {
    (void)proxy;
    struct host_state *host = data;
    host->active = (int)active;
}

static void on_key(void *data, struct mytop_global_shortcuts_v1 *proxy, uint32_t time, uint32_t keycode,
        uint32_t keysym, uint32_t modifiers, uint32_t state) {
    (void)proxy;
    (void)time;
    struct host_state *host = data;
    host->events++;
    host->keycode = keycode;
    host->keysym = keysym;
    host->modifiers = modifiers;
    host->state = state;
}

static const struct mytop_global_shortcuts_v1_listener host_listener = {
    .active = on_active,
    .key = on_key,
};

static void grab(struct mytop_global_shortcuts_v1 *proxy, uint32_t keysym, uint32_t modifiers) {
    mytop_global_shortcuts_v1_add_grab(proxy, keysym, modifiers);
}

static void commit(struct mytop_global_shortcuts_v1 *proxy) {
    mytop_global_shortcuts_v1_commit_grabs(proxy);
    harness_pump();
}

int main(void) {
    harness_start();
    const struct global_shortcuts_host host = {.authorized_client = authorized, .locked = locked};
    shortcuts = global_shortcuts_create(harness_display, &host);
    REQUIRE(shortcuts != NULL);
    wl_display_set_global_filter(harness_display, filter, NULL);

    struct harness_client *stranger = harness_connect(NULL);
    struct harness_client *shell_client = harness_connect(&host_client);

    // Trust: only the authorized private connection sees the global.
    CHECK(harness_find(shell_client, "mytop_global_shortcuts_v1") != NULL);
    CHECK(harness_find(stranger, "mytop_global_shortcuts_v1") == NULL);

    struct host_state state = {.active = -1};
    struct mytop_global_shortcuts_v1 *proxy =
        harness_bind(shell_client, &mytop_global_shortcuts_v1_interface, 1);
    REQUIRE(proxy != NULL);
    mytop_global_shortcuts_v1_add_listener(proxy, &host_listener, &state);
    harness_pump();
    CHECK(state.active == 1);
    CHECK(global_shortcuts_has_host(shortcuts));

    // Nothing is grabbed until the set is committed.
    CHECK(!global_shortcuts_key(shortcuts, 1, 18, KEYSYM_E, MOD_LOGO, true));
    grab(proxy, KEYSYM_E, MOD_LOGO);
    grab(proxy, KEYSYM_L, MOD_LOGO | MOD_CTRL);
    harness_pump();
    CHECK(!global_shortcuts_key(shortcuts, 2, 18, KEYSYM_E, MOD_LOGO, true));
    commit(proxy);

    // A grabbed press and its release go to the host and not to clients.
    CHECK(global_shortcuts_key(shortcuts, 3, 18, KEYSYM_E, MOD_LOGO, true));
    harness_pump();
    CHECK(state.events == 1 && state.keycode == 18 && state.keysym == KEYSYM_E
        && state.modifiers == MOD_LOGO && state.state == MYTOP_GLOBAL_SHORTCUTS_V1_KEY_STATE_PRESSED);
    CHECK(global_shortcuts_key(shortcuts, 4, 18, KEYSYM_E, MOD_LOGO, false));
    harness_pump();
    CHECK(state.events == 2 && state.state == MYTOP_GLOBAL_SHORTCUTS_V1_KEY_STATE_RELEASED);

    // Modifier masks are exact, other keys and unheld releases belong to clients.
    CHECK(!global_shortcuts_key(shortcuts, 5, 18, KEYSYM_E, MOD_LOGO | MOD_SHIFT, true));
    CHECK(!global_shortcuts_key(shortcuts, 6, 18, KEYSYM_E, 0, true));
    CHECK(!global_shortcuts_key(shortcuts, 7, 30, 0x61, MOD_LOGO, true));
    CHECK(!global_shortcuts_key(shortcuts, 8, 18, KEYSYM_E, MOD_LOGO, false));
    CHECK(state.events == 2);

    // A grab commit replaces the set atomically.
    mytop_global_shortcuts_v1_clear_grabs(proxy);
    grab(proxy, KEYSYM_L, MOD_LOGO);
    harness_pump();
    CHECK(global_shortcuts_key(shortcuts, 9, 18, KEYSYM_E, MOD_LOGO, true));   // old set still active
    CHECK(global_shortcuts_key(shortcuts, 10, 18, KEYSYM_E, MOD_LOGO, false));
    commit(proxy);
    CHECK(!global_shortcuts_key(shortcuts, 11, 18, KEYSYM_E, MOD_LOGO, true));
    CHECK(global_shortcuts_key(shortcuts, 12, 38, KEYSYM_L, MOD_LOGO, true));
    CHECK(global_shortcuts_key(shortcuts, 13, 38, KEYSYM_L, MOD_LOGO, false));
    harness_pump();

    // Locking turns the grabs off and tells the host; a held key still releases.
    CHECK(global_shortcuts_key(shortcuts, 14, 38, KEYSYM_L, MOD_LOGO, true));
    session_locked = true;
    global_shortcuts_lock_changed(shortcuts);
    harness_pump();
    CHECK(state.active == 0);
    const int before_release = state.events;
    CHECK(global_shortcuts_key(shortcuts, 15, 38, KEYSYM_L, MOD_LOGO, false));
    harness_pump();
    CHECK(state.events == before_release + 1 && state.state == MYTOP_GLOBAL_SHORTCUTS_V1_KEY_STATE_RELEASED);
    CHECK(!global_shortcuts_key(shortcuts, 16, 38, KEYSYM_L, MOD_LOGO, true));
    session_locked = false;
    global_shortcuts_lock_changed(shortcuts);
    harness_pump();
    CHECK(state.active == 1);
    CHECK(global_shortcuts_key(shortcuts, 17, 38, KEYSYM_L, MOD_LOGO, true));
    CHECK(global_shortcuts_key(shortcuts, 18, 38, KEYSYM_L, MOD_LOGO, false));

    // Tracker #1040, item 04: duplicate grabs hold one key once; a keyboard unplugged with grabbed keys down makes
    // the host hear their releases, and the held slots free up, so more unplugs than slots never stop the grabs.
    mytop_global_shortcuts_v1_clear_grabs(proxy);
    grab(proxy, KEYSYM_L, MOD_LOGO);
    grab(proxy, KEYSYM_L, MOD_LOGO);
    commit(proxy);
    CHECK(global_shortcuts_key(shortcuts, 30, 38, KEYSYM_L, MOD_LOGO, true));
    CHECK(global_shortcuts_held(shortcuts) == 1);
    CHECK(global_shortcuts_key(shortcuts, 31, 38, KEYSYM_L, MOD_LOGO, false));
    CHECK(global_shortcuts_held(shortcuts) == 0);
    harness_pump();
    const int before_unplugs = state.events;
    for (uint32_t round = 0; round < 100; round++) {
        CHECK(global_shortcuts_key(shortcuts, 100 + round, 38, KEYSYM_L, MOD_LOGO, true));
        global_shortcuts_release_all(shortcuts, 300 + round);
        CHECK(global_shortcuts_held(shortcuts) == 0);
        if (round % 20 == 0) harness_pump();
    }
    harness_pump();
    CHECK(state.events == before_unplugs + 200);
    CHECK(state.state == MYTOP_GLOBAL_SHORTCUTS_V1_KEY_STATE_RELEASED && state.keycode == 38
        && state.keysym == KEYSYM_L);
    // The key the unplugged keyboard never released belongs to clients when it comes; grabs still work.
    CHECK(!global_shortcuts_key(shortcuts, 500, 38, KEYSYM_L, MOD_LOGO, false));
    CHECK(global_shortcuts_key(shortcuts, 501, 38, KEYSYM_L, MOD_LOGO, true));
    CHECK(global_shortcuts_key(shortcuts, 502, 38, KEYSYM_L, MOD_LOGO, false));
    harness_pump();

    // A second host is refused while the first one is bound.
    struct mytop_global_shortcuts_v1 *second =
        harness_bind(shell_client, &mytop_global_shortcuts_v1_interface, 1);
    REQUIRE(second != NULL);
    harness_pump();
    CHECK(wl_display_get_error(shell_client->display) != 0);

    // The protocol error above disconnects that client; a host that is gone
    // owns no keys, so every key goes to clients again.
    CHECK(!global_shortcuts_has_host(shortcuts));
    CHECK(!global_shortcuts_key(shortcuts, 19, 38, KEYSYM_L, MOD_LOGO, true));
    CHECK(!global_shortcuts_key(shortcuts, 20, 38, KEYSYM_L, MOD_LOGO, false));

    // After the host reconnects it starts with no grabs, and the limit is enforced.
    struct harness_client *again = harness_connect(&host_client);
    struct mytop_global_shortcuts_v1 *rebound =
        harness_bind(again, &mytop_global_shortcuts_v1_interface, 1);
    REQUIRE(rebound != NULL);
    harness_pump();
    CHECK(global_shortcuts_has_host(shortcuts));
    CHECK(!global_shortcuts_key(shortcuts, 21, 38, KEYSYM_L, MOD_LOGO, true));
    for (int i = 0; i < GLOBAL_SHORTCUTS_MAX_GRABS; i++) {
        grab(rebound, 0x100 + i, 0);
    }
    harness_pump();
    CHECK(wl_display_get_error(again->display) == 0);
    grab(rebound, 0x5000, 0);
    harness_pump();
    CHECK(wl_display_get_error(again->display) != 0);
    CHECK(!global_shortcuts_has_host(shortcuts));
    (void)stranger;

    const int result = harness_finish("global shortcuts");
    global_shortcuts_destroy(shortcuts);
    wl_display_destroy(harness_display);
    return result;
}
