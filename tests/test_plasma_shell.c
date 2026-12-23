// SPDX-License-Identifier: GPL-3.0-only
#include "harness.h"
#include "plasma_shell.h"
#include "plasma-shell-client-protocol.h"

#include <wlr/types/wlr_compositor.h>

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
    REQUIRE(wlr_compositor_create(harness_display, 6, NULL) != NULL);
    module = plasma_shell_create(harness_display, &host);
    REQUIRE(module != NULL);
    wl_display_set_global_filter(harness_display, filter, NULL);

    struct harness_client *desktop = harness_connect(&desktop_client);
    struct harness_client *ordinary = harness_connect(NULL);
    const struct harness_global *shell = harness_find(desktop, "org_kde_plasma_shell");
    CHECK(shell && shell->version == 8);
    CHECK(harness_find(ordinary, "org_kde_plasma_shell") == NULL);

    // The shell may destroy a popup's wl_surface before its org_kde_plasma_surface (Lavender's
    // notifications do). The compositor must keep the plasma surface until the client destroys it;
    // destroying it itself made the client's next request on it end the connection ("invalid object").
    struct wl_compositor *compositor = harness_bind(desktop, &wl_compositor_interface, 4);
    struct org_kde_plasma_shell *plasma = harness_bind(desktop, &org_kde_plasma_shell_interface, 8);
    REQUIRE(compositor && plasma);
    struct wl_surface *surface = wl_compositor_create_surface(compositor);
    struct org_kde_plasma_surface *metadata = org_kde_plasma_shell_get_surface(plasma, surface);
    org_kde_plasma_surface_set_role(metadata, ORG_KDE_PLASMA_SURFACE_ROLE_NOTIFICATION);
    org_kde_plasma_surface_set_position(metadata, 36, 555);
    harness_pump();
    wl_surface_destroy(surface);
    harness_pump();
    org_kde_plasma_surface_set_position(metadata, 656, 573);
    org_kde_plasma_surface_set_role(metadata, ORG_KDE_PLASMA_SURFACE_ROLE_TOOLTIP);
    org_kde_plasma_surface_destroy(metadata);
    harness_pump();
    CHECK(wl_display_get_error(desktop->display) == 0);
    // A new surface can still be registered afterwards.
    struct wl_surface *second = wl_compositor_create_surface(compositor);
    struct org_kde_plasma_surface *second_metadata = org_kde_plasma_shell_get_surface(plasma, second);
    harness_pump();
    CHECK(wl_display_get_error(desktop->display) == 0);
    org_kde_plasma_surface_destroy(second_metadata);
    wl_surface_destroy(second);
    harness_pump();
    CHECK(wl_display_get_error(desktop->display) == 0);

    const int result = harness_finish("Plasma shell metadata");
    wl_display_set_global_filter(harness_display, NULL, NULL);
    plasma_shell_destroy(module);
    wl_display_destroy(harness_display);
    return result;
}
