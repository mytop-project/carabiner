#include "form_factor.h"

#include <stdlib.h>

#include "mytop-form-factor-v1-server-protocol.h"

#define DEFAULT_DEBOUNCE_MS 500

struct form_factor {
    struct wl_global *global;
    struct wl_event_source *timer;
    struct form_factor_host host;
    struct wl_list resources;
    struct form_factor_inputs pending, settled;
    uint32_t override_mode, profile_choice;
    bool available, engaged;
    enum form_factor_profile profile;
};

void form_factor_compute(const struct form_factor_inputs *inputs, uint32_t override_mode,
        bool *available, bool *engaged) {
    // KWin's TabletModeManager: "available" is what the hardware can do (a
    // tablet-mode switch, or any touchscreen), and the Touch Mode setting only
    // changes whether tablet mode is on, never whether it is available.
    *available = inputs->has_tablet_switch || inputs->touch_devices > 0;
    if (override_mode == MYTOP_FORM_FACTOR_V1_OVERRIDE_ON) {
        *engaged = true;
    } else if (override_mode == MYTOP_FORM_FACTOR_V1_OVERRIDE_OFF) {
        *engaged = false;
    } else if (inputs->has_tablet_switch) {
        *engaged = inputs->tablet_switch_on;
    } else {
        *engaged = inputs->touch_devices > 0 && inputs->pointer_devices == 0;
    }
}

static enum form_factor_profile effective_profile(const struct form_factor *form_factor) {
    switch (form_factor->profile_choice) {
    case MYTOP_FORM_FACTOR_V1_PROFILE_TOUCH: return FORM_FACTOR_PROFILE_TOUCH;
    case MYTOP_FORM_FACTOR_V1_PROFILE_DOCKED: return FORM_FACTOR_PROFILE_DOCKED;
    case MYTOP_FORM_FACTOR_V1_PROFILE_DESKTOP: return FORM_FACTOR_PROFILE_DESKTOP;
    default:
        // Tablet hardware with a monitor attached is used like a desktop, as Plasma's convergence does.
        if (form_factor->engaged && form_factor->settled.external_display) {
            return FORM_FACTOR_PROFILE_DOCKED;
        }
        return form_factor->engaged ? FORM_FACTOR_PROFILE_TOUCH : FORM_FACTOR_PROFILE_DESKTOP;
    }
}

static void send_state(const struct form_factor *form_factor, struct wl_resource *resource) {
    mytop_form_factor_v1_send_available(resource, form_factor->available);
    mytop_form_factor_v1_send_engaged(resource, form_factor->engaged);
    mytop_form_factor_v1_send_profile(resource, form_factor->profile);
    mytop_form_factor_v1_send_done(resource);
}

// Recomputes everything from the settled inputs and tells the clients and the
// host when something changed.
static void recompute(struct form_factor *form_factor) {
    bool available, engaged;
    form_factor_compute(&form_factor->settled, form_factor->override_mode, &available, &engaged);
    const bool changed = available != form_factor->available || engaged != form_factor->engaged;
    form_factor->available = available;
    form_factor->engaged = engaged;
    const enum form_factor_profile profile = effective_profile(form_factor);
    const bool profile_changed = profile != form_factor->profile;
    form_factor->profile = profile;
    if (changed || profile_changed) {
        struct wl_resource *resource;
        wl_resource_for_each(resource, &form_factor->resources) {
            send_state(form_factor, resource);
        }
    }
    if (changed && form_factor->host.state_changed) {
        form_factor->host.state_changed(form_factor->host.data);
    }
    if (profile_changed && form_factor->host.profile_changed) {
        form_factor->host.profile_changed(form_factor->host.data, profile);
    }
}

static int timer_fired(void *data) {
    struct form_factor *form_factor = data;
    form_factor->settled = form_factor->pending;
    recompute(form_factor);
    return 0;
}

static void destroy_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void set_override_request(struct wl_client *client, struct wl_resource *resource, uint32_t mode) {
    (void)client;
    struct form_factor *form_factor = wl_resource_get_user_data(resource);
    if (mode > MYTOP_FORM_FACTOR_V1_OVERRIDE_OFF) {
        wl_resource_post_error(resource, MYTOP_FORM_FACTOR_V1_ERROR_INVALID_VALUE, "unknown override %u", mode);
        return;
    }
    const bool changed = form_factor->override_mode != mode;
    form_factor->override_mode = mode;
    recompute(form_factor);
    if (changed && form_factor->host.override_changed) {
        form_factor->host.override_changed(form_factor->host.data, mode);
    }
}

void form_factor_load_override(struct form_factor *form_factor, uint32_t mode) {
    if (mode <= MYTOP_FORM_FACTOR_V1_OVERRIDE_OFF) {
        form_factor->override_mode = mode;
        recompute(form_factor);
    }
}

static void set_profile_request(struct wl_client *client, struct wl_resource *resource, uint32_t profile) {
    (void)client;
    struct form_factor *form_factor = wl_resource_get_user_data(resource);
    if (profile > MYTOP_FORM_FACTOR_V1_PROFILE_DESKTOP) {
        wl_resource_post_error(resource, MYTOP_FORM_FACTOR_V1_ERROR_INVALID_VALUE, "unknown profile %u", profile);
        return;
    }
    form_factor->profile_choice = profile;
    recompute(form_factor);
}

static const struct mytop_form_factor_v1_interface requests = {
    .destroy = destroy_request,
    .set_override = set_override_request,
    .set_profile = set_profile_request,
};

static void resource_destroyed(struct wl_resource *resource) {
    wl_list_remove(wl_resource_get_link(resource));
}

static void bind_global(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct form_factor *form_factor = data;
    if (!form_factor->host.authorized_client
            || client != form_factor->host.authorized_client(form_factor->host.data)) {
        wl_client_post_implementation_error(client, "form factor is restricted to the private desktop session");
        return;
    }
    struct wl_resource *resource = wl_resource_create(client, &mytop_form_factor_v1_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &requests, form_factor, resource_destroyed);
    wl_list_insert(&form_factor->resources, wl_resource_get_link(resource));
    send_state(form_factor, resource);
}

struct form_factor *form_factor_create(struct wl_display *display, const struct form_factor_host *host) {
    struct form_factor *form_factor = calloc(1, sizeof(*form_factor));
    if (!form_factor) {
        return NULL;
    }
    form_factor->host = *host;
    wl_list_init(&form_factor->resources);
    form_factor->timer = wl_event_loop_add_timer(wl_display_get_event_loop(display), timer_fired, form_factor);
    form_factor->global = wl_global_create(display, &mytop_form_factor_v1_interface, 1, form_factor, bind_global);
    if (!form_factor->timer || !form_factor->global) {
        if (form_factor->timer) {
            wl_event_source_remove(form_factor->timer);
        }
        free(form_factor);
        return NULL;
    }
    form_factor->profile = FORM_FACTOR_PROFILE_DESKTOP;
    recompute(form_factor);
    return form_factor;
}

void form_factor_destroy(struct form_factor *form_factor) {
    if (!form_factor) {
        return;
    }
    struct wl_resource *resource, *next;
    wl_resource_for_each_safe(resource, next, &form_factor->resources) {
        wl_resource_set_destructor(resource, NULL);
        wl_resource_set_user_data(resource, NULL);
        wl_list_remove(wl_resource_get_link(resource));
        wl_list_init(wl_resource_get_link(resource));
    }
    wl_global_destroy(form_factor->global);
    wl_event_source_remove(form_factor->timer);
    free(form_factor);
}

bool form_factor_filter_global(const struct form_factor *form_factor,
        const struct wl_client *client, const struct wl_global *global, bool *visible) {
    if (!form_factor || global != form_factor->global) {
        return false;
    }
    *visible = form_factor->host.authorized_client
        && client == form_factor->host.authorized_client(form_factor->host.data);
    return true;
}

void form_factor_set_inputs(struct form_factor *form_factor, const struct form_factor_inputs *inputs) {
    if (!form_factor) {
        return;
    }
    form_factor->pending = *inputs;
    const int delay = form_factor->host.debounce_ms > 0 ? form_factor->host.debounce_ms : DEFAULT_DEBOUNCE_MS;
    // Each change restarts the wait, so a docking sequence settles once.
    wl_event_source_timer_update(form_factor->timer, delay);
}

bool form_factor_profile_chosen(const struct form_factor *form_factor) {
    return form_factor && form_factor->profile_choice != MYTOP_FORM_FACTOR_V1_PROFILE_AUTO;
}

enum form_factor_profile form_factor_profile(const struct form_factor *form_factor) {
    return form_factor->profile;
}

bool form_factor_available(const struct form_factor *form_factor) {
    return form_factor->available;
}

bool form_factor_engaged(const struct form_factor *form_factor) {
    return form_factor->engaged;
}
