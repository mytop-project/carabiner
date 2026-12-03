#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

struct wlr_output;
struct wlr_output_layout;

// KScreen-compatible display arrangement: kde_output_device_registry_v2 and
// kde_output_device_v2 (version 26) describe the outputs, and
// kde_output_management_v2 (version 22) applies a configuration atomically.

enum output_management_tier {
    OUTPUT_MANAGEMENT_NONE = 0,   // sees neither global
    OUTPUT_MANAGEMENT_READ,       // sees the device registry only
    OUTPUT_MANAGEMENT_WRITE,      // may also bind the management global
};

struct output_management_host {
    void *data;
    // Trust tier of a client. Evaluated when the global list is filtered, when
    // a global is bound and when a configuration is applied.
    enum output_management_tier (*tier)(void *data, const struct wl_client *client);
    // True while writes must be refused, for example under a session lock.
    bool (*busy)(void *data);
    // Output order priority. Lower non-zero values come first, zero is unset.
    int (*get_priority)(void *data, struct wlr_output *output);
    void (*set_priority)(void *data, struct wlr_output *output, int priority);
    // Called before an output that is not enabled is tested for enabling, so
    // the host can initialise rendering for it. Returning false fails the apply.
    bool (*prepare_enable)(void *data, struct wlr_output *output);
    // Called after the output was enabled, when it is not in the layout. The
    // host adds it to the layout and its scene. Returning false rolls back.
    bool (*attach)(void *data, struct wlr_output *output, int x, int y);
    // Called after the output was disabled. The host removes it from the layout.
    void (*detach)(void *data, struct wlr_output *output);
    // Called once per output whose state changed, after a successful apply.
    void (*applied)(void *data, struct wlr_output *output);
};

struct output_management;

struct output_management *output_management_create(struct wl_display *display,
    struct wlr_output_layout *layout, const struct output_management_host *host);
void output_management_destroy(struct output_management *management);

// The compositor tells the module about every connector it knows, including
// the ones it left disabled. The module removes an output when it is destroyed.
void output_management_add_output(struct output_management *management, struct wlr_output *output);

// Re-reads state the module cannot observe by itself, such as a priority.
void output_management_output_changed(struct output_management *management, struct wlr_output *output);

// For wl_display_set_global_filter: returns true when the global belongs to
// this module, and stores whether the client may see it.
bool output_management_filter_global(const struct output_management *management,
    const struct wl_client *client, const struct wl_global *global, bool *visible);
