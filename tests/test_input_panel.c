// The on-screen keyboard's window: only the keyboard's connection may bind
// zwp_input_panel_v1, the surface gets the panel role, and the host hears the
// mode, the commits and the end of the surface.

#include "harness.h"

#include <wlr/types/wlr_compositor.h>
#include <wlr/util/log.h>

#include "input-method-unstable-v1-client-protocol.h"
#include "input_panel.h"

static struct wl_client *keyboard_server_side;
static struct input_panel *module;

static struct wl_client *authorized(void *data) {
    (void)data;
    return keyboard_server_side;
}

static bool filter(const struct wl_client *client, const struct wl_global *global, void *data) {
    (void)data;
    bool visible = false;
    if (input_panel_filter_global(module, client, global, &visible)) {
        return visible;
    }
    return true;
}

struct host_seen {
    struct wlr_surface *surface;
    enum input_panel_mode mode;
    int mode_calls, commits, removed;
};

static void on_mode(void *data, struct wlr_surface *surface, enum input_panel_mode mode) {
    struct host_seen *seen = data;
    seen->surface = surface;
    seen->mode = mode;
    seen->mode_calls++;
}

static void on_commit(void *data, struct wlr_surface *surface) {
    struct host_seen *seen = data;
    CHECK(surface == seen->surface);
    seen->commits++;
}

static void bind_output(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    (void)data;
    struct wl_resource *resource = wl_resource_create(client, &wl_output_interface, version, id);
    if (resource) wl_resource_set_implementation(resource, NULL, NULL, NULL);
}

static void on_removed(void *data, struct wlr_surface *surface) {
    struct host_seen *seen = data;
    CHECK(surface == seen->surface);
    seen->removed++;
}

int main(void) {
    wlr_log_init(WLR_SILENT, NULL);
    harness_start();
    REQUIRE(wlr_compositor_create(harness_display, 6, NULL) != NULL);
    REQUIRE(wl_global_create(harness_display, &wl_output_interface, 3, NULL, bind_output) != NULL);
    struct host_seen seen = {0};
    const struct input_panel_host host = {
        .data = &seen,
        .authorized_client = authorized,
        .mode_set = on_mode,
        .committed = on_commit,
        .removed = on_removed,
    };
    module = input_panel_create(harness_display, &host);
    REQUIRE(module != NULL);
    wl_display_set_global_filter(harness_display, filter, NULL);

    struct harness_client *app = harness_connect(NULL);
    struct harness_client *keyboard = harness_connect(&keyboard_server_side);
    CHECK(harness_find(app, "zwp_input_panel_v1") == NULL);
    CHECK(harness_find(keyboard, "zwp_input_panel_v1") != NULL);

    struct wl_compositor *compositor = harness_bind(keyboard, &wl_compositor_interface, 4);
    struct zwp_input_panel_v1 *panel = harness_bind(keyboard, &zwp_input_panel_v1_interface, 1);
    struct wl_output *output = harness_bind(keyboard, &wl_output_interface, 3);
    REQUIRE(compositor != NULL && panel != NULL && output != NULL);
    struct wl_surface *surface = wl_compositor_create_surface(compositor);
    struct zwp_input_panel_surface_v1 *panel_surface = zwp_input_panel_v1_get_input_panel_surface(panel, surface);
    harness_pump();
    CHECK(seen.mode_calls == 0);

    // set_toplevel is the keyboard itself; a commit without a buffer still reaches the host.
    zwp_input_panel_surface_v1_set_toplevel(panel_surface, output, ZWP_INPUT_PANEL_SURFACE_V1_POSITION_CENTER_BOTTOM);
    harness_pump();
    CHECK(seen.mode_calls == 1 && seen.mode == INPUT_PANEL_TOPLEVEL && seen.surface != NULL);
    CHECK(input_panel_surface_mode(seen.surface) == INPUT_PANEL_TOPLEVEL);
    wl_surface_commit(surface);
    harness_pump();
    CHECK(seen.commits == 1);

    // The candidate popup mode.
    zwp_input_panel_surface_v1_set_overlay_panel(panel_surface);
    harness_pump();
    CHECK(seen.mode == INPUT_PANEL_OVERLAY && seen.mode_calls == 2);

    // A second panel object for the same surface is a protocol error.
    zwp_input_panel_v1_get_input_panel_surface(panel, surface);
    harness_pump();
    CHECK(wl_display_get_error(keyboard->display) != 0);
    CHECK(seen.removed == 1);   // the keyboard's connection was closed with its surface

    const int result = harness_finish("input panel");
    input_panel_destroy(module);
    wl_display_destroy(harness_display);
    return result;
}
