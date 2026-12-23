#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

// Tablet mode and window profile (audit item G3): the private
// mytop_form_factor_v1 interface.

enum form_factor_profile {
    FORM_FACTOR_PROFILE_TOUCH = 1,
    FORM_FACTOR_PROFILE_DOCKED = 2,
    FORM_FACTOR_PROFILE_DESKTOP = 3,
};

// What the compositor knows about its input devices.
struct form_factor_inputs {
    bool has_tablet_switch;      // a switch device reported a tablet-mode state
    bool tablet_switch_on;
    bool external_display;       // a display other than the built-in panel is in use
    unsigned touch_devices;
    unsigned pointer_devices;
};

struct form_factor_host {
    void *data;
    struct wl_client *(*authorized_client)(void *data);
    // Called when the effective profile changes.
    void (*profile_changed)(void *data, enum form_factor_profile profile);
    // Called when availability or engagement of tablet mode changes.
    void (*state_changed)(void *data);
    // Called when a client changes the override (0 auto, 1 on, 2 off), so the host can keep it.
    void (*override_changed)(void *data, uint32_t mode);
    // Debounce for input changes in milliseconds. Zero means 500.
    int debounce_ms;
};

struct form_factor;

struct form_factor *form_factor_create(struct wl_display *display, const struct form_factor_host *host);
void form_factor_destroy(struct form_factor *form_factor);
bool form_factor_filter_global(const struct form_factor *form_factor,
    const struct wl_client *client, const struct wl_global *global, bool *visible);

// Reports the current device situation. The state settles after the debounce.
void form_factor_set_inputs(struct form_factor *form_factor, const struct form_factor_inputs *inputs);

// Sets the override without telling the host (for a saved choice at startup).
void form_factor_load_override(struct form_factor *form_factor, uint32_t mode);

enum form_factor_profile form_factor_profile(const struct form_factor *form_factor);
// True when the shell chose the profile (Lilac's environment settings do), false when it follows the hardware.
bool form_factor_profile_chosen(const struct form_factor *form_factor);
bool form_factor_available(const struct form_factor *form_factor);
bool form_factor_engaged(const struct form_factor *form_factor);

// The tablet-mode rules as a pure function. `override_mode` is 0 auto, 1 on, 2 off.
void form_factor_compute(const struct form_factor_inputs *inputs, uint32_t override_mode,
    bool *available, bool *engaged);
