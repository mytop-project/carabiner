// SPDX-License-Identifier: GPL-3.0-only
#include "harness.h"
#include "plasma_shell.h"

static struct wl_client *desktop_client;
static struct plasma_shell *module;

static struct wl_client *authorized(void *data) {
    (void)data;
    return desktop_client;
}

static void changed(void *data, const struct wlr_surface *surface) {
    (void)data;
    (void)surface;
}

static bool filter(const struct wl_client *client, const struct wl_global *global, void *data) {
    (void)data;
    bool visible = false;
    return !plasma_shell_filter_global(module, client, global, &visible) || visible;
}

int main(void) {
    harness_start();
    const struct plasma_shell_host host = {.authorized_client = authorized, .changed = changed};
    module = plasma_shell_create(harness_display, &host);
    REQUIRE(module != NULL);
    wl_display_set_global_filter(harness_display, filter, NULL);

    struct harness_client *desktop = harness_connect(&desktop_client);
    struct harness_client *ordinary = harness_connect(NULL);
    const struct harness_global *shell = harness_find(desktop, "org_kde_plasma_shell");
    CHECK(shell && shell->version == 8);
    CHECK(harness_find(ordinary, "org_kde_plasma_shell") == NULL);

    const int result = harness_finish("Plasma shell metadata");
    wl_display_set_global_filter(harness_display, NULL, NULL);
    plasma_shell_destroy(module);
    wl_display_destroy(harness_display);
    return result;
}
