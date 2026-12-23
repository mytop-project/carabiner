// Protocol tests for mytop_form_factor_v1 (audit item G3): the tablet-mode
// rules, the override and profile requests, the input debounce and who may
// bind the global.

#include "harness.h"

#include <time.h>

#include "form_factor.h"
#include "mytop-form-factor-v1-client-protocol.h"

static struct wl_client *shell_server_side;
static struct form_factor *module;
static int profile_callbacks;
static enum form_factor_profile last_profile;

static struct wl_client *authorized(void *data) {
    (void)data;
    return shell_server_side;
}

static void profile_changed(void *data, enum form_factor_profile profile) {
    (void)data;
    profile_callbacks++;
    last_profile = profile;
}

static bool filter(const struct wl_client *client, const struct wl_global *global, void *data) {
    (void)data;
    bool visible = false;
    if (form_factor_filter_global(module, client, global, &visible)) {
        return visible;
    }
    return true;
}

struct seen {
    int available, engaged, profile;
    int done_count;
};

static void on_available(void *data, struct mytop_form_factor_v1 *proxy, uint32_t value) {
    (void)proxy;
    ((struct seen *)data)->available = (int)value;
}

static void on_engaged(void *data, struct mytop_form_factor_v1 *proxy, uint32_t value) {
    (void)proxy;
    ((struct seen *)data)->engaged = (int)value;
}

static void on_profile(void *data, struct mytop_form_factor_v1 *proxy, uint32_t value) {
    (void)proxy;
    ((struct seen *)data)->profile = (int)value;
}

static void on_done(void *data, struct mytop_form_factor_v1 *proxy) {
    (void)proxy;
    ((struct seen *)data)->done_count++;
}

static const struct mytop_form_factor_v1_listener listener = {
    .available = on_available,
    .engaged = on_engaged,
    .profile = on_profile,
    .done = on_done,
};

// Longer than the 30 ms debounce the test configures.
static void settle(void) {
    const struct timespec wait = {.tv_nsec = 80 * 1000 * 1000};
    nanosleep(&wait, NULL);
    harness_pump();
}

static void test_rules(void) {
    bool available, engaged;
    // A touchscreen laptop with a touchpad: tablet mode is available, not on (KWin's rule).
    struct form_factor_inputs desktop = {.touch_devices = 1, .pointer_devices = 1};
    form_factor_compute(&desktop, 0, &available, &engaged);
    CHECK(available && !engaged);
    struct form_factor_inputs plain = {.pointer_devices = 1};
    form_factor_compute(&plain, 0, &available, &engaged);
    CHECK(!available && !engaged);

    struct form_factor_inputs tablet = {.touch_devices = 1};
    form_factor_compute(&tablet, 0, &available, &engaged);
    CHECK(available && engaged);

    // A tablet-mode switch decides by itself, whatever else is plugged in.
    struct form_factor_inputs convertible = {.has_tablet_switch = true, .touch_devices = 1, .pointer_devices = 2};
    form_factor_compute(&convertible, 0, &available, &engaged);
    CHECK(available && !engaged);
    convertible.tablet_switch_on = true;
    form_factor_compute(&convertible, 0, &available, &engaged);
    CHECK(available && engaged);

    // The Touch Mode setting decides on or off both ways; availability stays the hardware's.
    form_factor_compute(&desktop, MYTOP_FORM_FACTOR_V1_OVERRIDE_ON, &available, &engaged);
    CHECK(available && engaged);
    form_factor_compute(&plain, MYTOP_FORM_FACTOR_V1_OVERRIDE_ON, &available, &engaged);
    CHECK(!available && engaged);
    form_factor_compute(&convertible, MYTOP_FORM_FACTOR_V1_OVERRIDE_OFF, &available, &engaged);
    CHECK(available && !engaged);

    struct form_factor_inputs nothing = {0};
    form_factor_compute(&nothing, 0, &available, &engaged);
    CHECK(!available && !engaged);
}

int main(void) {
    test_rules();

    harness_start();
    const struct form_factor_host host = {
        .authorized_client = authorized,
        .profile_changed = profile_changed,
        .debounce_ms = 30,
    };
    module = form_factor_create(harness_display, &host);
    REQUIRE(module != NULL);
    wl_display_set_global_filter(harness_display, filter, NULL);

    struct harness_client *stranger = harness_connect(NULL);
    struct harness_client *shell = harness_connect(&shell_server_side);
    CHECK(harness_find(stranger, "mytop_form_factor_v1") == NULL);
    CHECK(harness_find(shell, "mytop_form_factor_v1") != NULL);

    struct seen seen = {.available = -1, .engaged = -1, .profile = -1};
    struct mytop_form_factor_v1 *proxy = harness_bind(shell, &mytop_form_factor_v1_interface, 1);
    REQUIRE(proxy != NULL);
    mytop_form_factor_v1_add_listener(proxy, &listener, &seen);
    harness_pump();

    // A new desktop: nothing available, desktop profile, one done on bind.
    CHECK(seen.available == 0 && seen.engaged == 0 && seen.profile == MYTOP_FORM_FACTOR_V1_PROFILE_DESKTOP);
    CHECK(seen.done_count == 1);

    // Input changes settle only after the debounce, and as one update.
    struct form_factor_inputs inputs = {.touch_devices = 1};
    form_factor_set_inputs(module, &inputs);
    harness_pump();
    CHECK(!form_factor_available(module) && seen.done_count == 1);
    inputs.pointer_devices = 1;
    form_factor_set_inputs(module, &inputs);   // a mouse arrives before the debounce ends
    settle();
    // One update for both changes: available (a touchscreen), not engaged (a mouse).
    CHECK(form_factor_available(module) && !form_factor_engaged(module) && seen.done_count == 2);
    CHECK(seen.available == 1 && seen.engaged == 0 && profile_callbacks == 0);
    inputs.pointer_devices = 0;
    form_factor_set_inputs(module, &inputs);
    settle();
    CHECK(form_factor_available(module) && form_factor_engaged(module));
    CHECK(seen.available == 1 && seen.engaged == 1 && seen.profile == MYTOP_FORM_FACTOR_V1_PROFILE_TOUCH);
    CHECK(seen.done_count == 3);
    CHECK(profile_callbacks == 1 && last_profile == FORM_FACTOR_PROFILE_TOUCH);
    CHECK(form_factor_profile(module) == FORM_FACTOR_PROFILE_TOUCH);

    // The override forces desktop behaviour; auto returns to the hardware.
    mytop_form_factor_v1_set_override(proxy, MYTOP_FORM_FACTOR_V1_OVERRIDE_OFF);
    harness_pump();
    CHECK(seen.available == 1 && seen.engaged == 0 && seen.profile == MYTOP_FORM_FACTOR_V1_PROFILE_DESKTOP);
    mytop_form_factor_v1_set_override(proxy, MYTOP_FORM_FACTOR_V1_OVERRIDE_AUTO);
    harness_pump();
    CHECK(seen.engaged == 1 && seen.profile == MYTOP_FORM_FACTOR_V1_PROFILE_TOUCH);

    // An explicit profile beats the hardware, docked is only ever explicit.
    CHECK(!form_factor_profile_chosen(module));
    mytop_form_factor_v1_set_profile(proxy, MYTOP_FORM_FACTOR_V1_PROFILE_DOCKED);
    harness_pump();
    CHECK(form_factor_profile_chosen(module));
    CHECK(seen.profile == MYTOP_FORM_FACTOR_V1_PROFILE_DOCKED && seen.engaged == 1);
    CHECK(form_factor_profile(module) == FORM_FACTOR_PROFILE_DOCKED && last_profile == FORM_FACTOR_PROFILE_DOCKED);
    mytop_form_factor_v1_set_profile(proxy, MYTOP_FORM_FACTOR_V1_PROFILE_AUTO);
    harness_pump();
    CHECK(!form_factor_profile_chosen(module));
    CHECK(seen.profile == MYTOP_FORM_FACTOR_V1_PROFILE_TOUCH);

    // A tablet-mode switch turning off while a mouse is attached.
    struct form_factor_inputs switch_off = {.has_tablet_switch = true, .touch_devices = 1, .pointer_devices = 1};
    form_factor_set_inputs(module, &switch_off);
    settle();
    CHECK(seen.available == 1 && seen.engaged == 0 && seen.profile == MYTOP_FORM_FACTOR_V1_PROFILE_DESKTOP);

    // Tablet mode with a monitor attached is the docked profile.
    struct form_factor_inputs docked = {.has_tablet_switch = true, .tablet_switch_on = true,
        .touch_devices = 1, .pointer_devices = 1, .external_display = true};
    form_factor_set_inputs(module, &docked);
    settle();
    CHECK(seen.engaged == 1 && seen.profile == MYTOP_FORM_FACTOR_V1_PROFILE_DOCKED);
    form_factor_set_inputs(module, &switch_off);
    settle();
    CHECK(seen.engaged == 0 && seen.profile == MYTOP_FORM_FACTOR_V1_PROFILE_DESKTOP);

    // Invalid values are protocol errors, and a late joiner gets the full state.
    struct harness_client *late = harness_connect(&shell_server_side);
    struct seen late_seen = {.available = -1, .engaged = -1, .profile = -1};
    struct mytop_form_factor_v1 *late_proxy = harness_bind(late, &mytop_form_factor_v1_interface, 1);
    REQUIRE(late_proxy != NULL);
    mytop_form_factor_v1_add_listener(late_proxy, &listener, &late_seen);
    harness_pump();
    CHECK(late_seen.available == 1 && late_seen.engaged == 0 && late_seen.done_count == 1);
    mytop_form_factor_v1_set_override(late_proxy, 7);
    harness_pump();
    CHECK(wl_display_get_error(late->display) != 0);

    const int result = harness_finish("form factor");
    form_factor_destroy(module);
    wl_display_destroy(harness_display);
    return result;
}
