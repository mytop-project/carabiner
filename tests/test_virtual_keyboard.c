// Protocol tests for mytop_virtual_keyboard_v1 (audit item G8): who may bind
// it and how available, enabled, text input support, active and visible relate.

#include "harness.h"

#include "mytop-virtual-keyboard-v1-client-protocol.h"
#include "virtual_keyboard.h"

static struct wl_client *shell_server_side;
static struct virtual_keyboard *module;

static struct wl_client *authorized(void *data) {
    (void)data;
    return shell_server_side;
}

static bool filter(const struct wl_client *client, const struct wl_global *global, void *data) {
    (void)data;
    bool visible = false;
    if (virtual_keyboard_filter_global(module, client, global, &visible)) {
        return visible;
    }
    return true;
}

struct seen {
    int available, enabled, active, visible, supports;
    int events;
};

static void on_state(void *data, struct mytop_virtual_keyboard_v1 *proxy, uint32_t available, uint32_t enabled,
        uint32_t active, uint32_t visible, uint32_t supports) {
    (void)proxy;
    struct seen *seen = data;
    seen->available = (int)available;
    seen->enabled = (int)enabled;
    seen->active = (int)active;
    seen->visible = (int)visible;
    seen->supports = (int)supports;
    seen->events++;
}

static const struct mytop_virtual_keyboard_v1_listener listener = {.state = on_state};

int main(void) {
    harness_start();
    const struct virtual_keyboard_host host = {.authorized_client = authorized};
    module = virtual_keyboard_create(harness_display, &host);
    REQUIRE(module != NULL);
    wl_display_set_global_filter(harness_display, filter, NULL);

    struct harness_client *stranger = harness_connect(NULL);
    struct harness_client *shell = harness_connect(&shell_server_side);
    CHECK(harness_find(stranger, "mytop_virtual_keyboard_v1") == NULL);
    CHECK(harness_find(shell, "mytop_virtual_keyboard_v1") != NULL);

    struct seen seen = {-1, -1, -1, -1, -1, 0};
    struct mytop_virtual_keyboard_v1 *proxy = harness_bind(shell, &mytop_virtual_keyboard_v1_interface, 1);
    REQUIRE(proxy != NULL);
    mytop_virtual_keyboard_v1_add_listener(proxy, &listener, &seen);
    harness_pump();
    CHECK(seen.events == 1 && seen.available == 0 && seen.enabled == 0 && seen.active == 0 && seen.visible == 0);

    // Nothing is active before the shell says a keyboard exists and is enabled.
    virtual_keyboard_set_client_supports_text_input(module, true);
    harness_pump();
    CHECK(seen.supports == 1 && seen.active == 0);
    mytop_virtual_keyboard_v1_set_available(proxy, 1);
    mytop_virtual_keyboard_v1_set_enabled(proxy, 1);
    harness_pump();
    CHECK(seen.active == 1 && seen.visible == 0 && virtual_keyboard_active(module));

    // Show and hide.
    mytop_virtual_keyboard_v1_set_visible(proxy, 1);
    harness_pump();
    CHECK(seen.visible == 1 && virtual_keyboard_visible(module));

    // Losing the text input hides the keyboard.
    virtual_keyboard_set_client_supports_text_input(module, false);
    harness_pump();
    CHECK(seen.active == 0 && seen.visible == 0 && !virtual_keyboard_visible(module));
    // Showing it while not active is ignored.
    mytop_virtual_keyboard_v1_set_visible(proxy, 1);
    harness_pump();
    CHECK(seen.visible == 0);

    // A forced activation works without text input and ends with enabled.
    const int before = seen.events;
    mytop_virtual_keyboard_v1_force_activate(proxy, 1);
    harness_pump();
    CHECK(seen.active == 1 && seen.events == before + 1);
    mytop_virtual_keyboard_v1_set_visible(proxy, 1);
    mytop_virtual_keyboard_v1_set_enabled(proxy, 0);
    harness_pump();
    CHECK(seen.active == 0 && seen.visible == 0);
    mytop_virtual_keyboard_v1_set_enabled(proxy, 1);
    harness_pump();
    CHECK(seen.active == 0);   // the force did not survive being disabled

    // A repeated request that changes nothing sends nothing.
    const int quiet = seen.events;
    mytop_virtual_keyboard_v1_set_enabled(proxy, 1);
    harness_pump();
    CHECK(seen.events == quiet);

    const int result = harness_finish("virtual keyboard");
    virtual_keyboard_destroy(module);
    wl_display_destroy(harness_display);
    return result;
}
