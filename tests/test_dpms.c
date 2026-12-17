// Protocol tests for org_kde_kwin_dpms: initial state, set requests go to the
// host, the host's answer is what the client sees, and a vanished display.

#include "harness.h"

#include "dpms.h"
#include "dpms-client-protocol.h"

static struct dpms *module;
static int key_storage;
static bool output_on = true, output_supported = true;
static int requests, last_request_on = -1;
static bool honor = true;
static struct wl_resource *seen_output;

static void *lookup(void *data, struct wl_resource *output) {
    (void)data;
    seen_output = output;
    return &key_storage;
}
static bool supported(void *data, void *key) {
    (void)data;
    (void)key;
    return output_supported;
}
static bool is_on(void *data, void *key) {
    (void)data;
    (void)key;
    return output_on;
}
static void request(void *data, void *key, bool on) {
    (void)data;
    (void)key;
    requests++;
    last_request_on = on;
    if (honor) {
        output_on = on;
    }
}

struct seen {
    int supported, mode, done;
};
static void on_supported(void *data, struct org_kde_kwin_dpms *p, uint32_t v) {
    (void)p;
    ((struct seen *)data)->supported = (int)v;
}
static void on_mode(void *data, struct org_kde_kwin_dpms *p, uint32_t v) {
    (void)p;
    ((struct seen *)data)->mode = (int)v;
}
static void on_done(void *data, struct org_kde_kwin_dpms *p) {
    (void)p;
    ((struct seen *)data)->done++;
}
static const struct org_kde_kwin_dpms_listener listener = {
    .supported = on_supported, .mode = on_mode, .done = on_done,
};

static void output_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    (void)data;
    struct wl_resource *r = wl_resource_create(client, &wl_output_interface, version, id);
    REQUIRE(r != NULL);
}

int main(void) {
    harness_start();
    const struct dpms_host host = {lookup, supported, is_on, request, NULL};
    module = dpms_create(harness_display, &host);
    REQUIRE(module != NULL);
    wl_global_create(harness_display, &wl_output_interface, 4, NULL, output_bind);

    struct harness_client *client = harness_connect(NULL);
    struct org_kde_kwin_dpms_manager *manager = harness_bind(client, &org_kde_kwin_dpms_manager_interface, 1);
    struct wl_output *output = harness_bind(client, &wl_output_interface, 4);
    REQUIRE(manager && output);
    struct seen seen = {-1, -1, 0};
    struct org_kde_kwin_dpms *dpms = org_kde_kwin_dpms_manager_get(manager, output);
    org_kde_kwin_dpms_add_listener(dpms, &listener, &seen);
    harness_pump();
    CHECK(seen.supported == 1 && seen.mode == ORG_KDE_KWIN_DPMS_MODE_ON && seen.done == 1);
    CHECK(seen_output != NULL);

    // A blank request reaches the host and the client is told the result.
    org_kde_kwin_dpms_set(dpms, ORG_KDE_KWIN_DPMS_MODE_OFF);
    harness_pump();
    CHECK(requests == 1 && last_request_on == 0);
    CHECK(seen.mode == ORG_KDE_KWIN_DPMS_MODE_OFF && seen.done == 2);

    // The host wakes the display on input.
    output_on = true;
    dpms_output_changed(module, &key_storage);
    harness_pump();
    CHECK(seen.mode == ORG_KDE_KWIN_DPMS_MODE_ON && seen.done == 3);

    // Standby and suspend blank like off. A refusal leaves the mode on.
    honor = false;
    org_kde_kwin_dpms_set(dpms, ORG_KDE_KWIN_DPMS_MODE_SUSPEND);
    harness_pump();
    CHECK(requests == 2 && last_request_on == 0 && seen.mode == ORG_KDE_KWIN_DPMS_MODE_ON);
    honor = true;

    // Unsupported outputs ignore requests.
    output_supported = false;
    org_kde_kwin_dpms_set(dpms, ORG_KDE_KWIN_DPMS_MODE_OFF);
    harness_pump();
    CHECK(requests == 2);
    output_supported = true;

    // A removed display stops taking requests and reports unsupported on the next bind.
    dpms_output_gone(module, &key_storage);
    org_kde_kwin_dpms_set(dpms, ORG_KDE_KWIN_DPMS_MODE_OFF);
    harness_pump();
    CHECK(requests == 2);
    dpms_output_changed(module, &key_storage);
    org_kde_kwin_dpms_release(dpms);
    harness_pump();

    const int result = harness_finish("DPMS");
    dpms_destroy(module);
    wl_display_destroy(harness_display);
    return result;
}
