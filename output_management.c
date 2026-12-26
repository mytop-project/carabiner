#include "output_management.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wlr/backend/headless.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/util/box.h>
#include <wlr/util/log.h>

#include "kde-output-device-v2-server-protocol.h"
#include "kde-output-management-v2-server-protocol.h"

#define DEVICE_VERSION 26
#define MANAGEMENT_VERSION 22
#define REGISTRY_MIN_VERSION 21

// Versions that introduced the events and requests used below.
#define SINCE_DEVICE_NAME 2
#define SINCE_DEVICE_MODE_FLAGS 19
#define SINCE_DEVICE_PRIORITY 18
#define SINCE_DEVICE_REMOVED 21
#define SINCE_CAPABILITY_DISABLE 25
#define SINCE_CONFIG_FAILURE_REASON 12
#define SINCE_DEVICE_AUTO_ROTATE 4
#define AUTO_ROTATE_POLICY_ALWAYS 2

struct om_output;
struct om_device;

struct om_mode {
    struct wl_list link;            // om_output.modes
    struct om_output *output;
    struct wlr_output_mode *handle; // NULL for a mode that only exists as the current custom mode
    int32_t width, height, refresh;
    bool preferred, custom;
    struct wl_list resources;       // om_mode_res.mode_link
};

struct om_mode_res {
    struct wl_list mode_link;       // om_mode.resources
    struct wl_list device_link;     // om_device.mode_res
    struct wl_resource *resource;
    struct om_mode *mode;           // NULL once the output is gone
    struct om_device *device;
};

struct om_device {
    struct wl_list link;            // om_output.devices
    struct wl_resource *resource;
    struct om_output *output;       // NULL once the output is gone
    struct wl_list mode_res;
};

struct om_snapshot {
    bool enabled, in_layout;
    int x, y;
    int32_t width, height, refresh;
    float scale;
    int transform;
    uint32_t vrr_policy;
    int priority;
    uint32_t auto_rotate;
};

struct om_output {
    struct wl_list link;            // output_management.outputs
    struct output_management *om;
    struct wlr_output *wlr;
    uint64_t serial;
    struct wl_list modes;
    struct wl_list devices;
    int x, y;
    bool placed;
    uint32_t vrr_policy;
    bool dirty, sent_valid;
    struct om_snapshot sent;
    struct wl_listener commit, destroy;
};

struct om_ref {
    struct wl_list link;
    struct wl_resource *resource;
    struct output_management *om;
};

struct om_change {
    struct wl_list link;
    uint64_t serial;
    bool has_enable, enable;
    bool has_mode, custom_mode;
    int32_t mode_width, mode_height, mode_refresh;
    bool has_transform;
    int32_t transform;
    bool has_position;
    int32_t x, y;
    bool has_scale;
    double scale;
    bool has_vrr;
    uint32_t vrr_policy;
    bool has_priority;
    uint32_t priority;
    bool has_auto_rotate;
    uint32_t auto_rotate;
};

struct om_config {
    struct output_management *om;
    struct wl_resource *resource;
    struct wl_list link;            // output_management.configs
    struct wl_list changes;
    bool applied;
    char problem[128];              // first thing that already makes the request unusable
};

struct output_management {
    struct wl_display *display;
    struct wl_event_loop *loop;
    struct wlr_output_layout *layout;
    struct output_management_host host;
    struct wl_global *registry_global, *management_global;
    struct wl_list outputs;
    struct wl_list registries;      // om_ref
    struct wl_list managements;     // om_ref, management and mode list resources
    struct wl_list configs;
    struct wl_event_source *idle;
    struct wl_listener layout_change;
    uint64_t next_serial;
};

static const struct kde_output_device_v2_interface device_implementation;
static const struct kde_output_device_mode_v2_interface mode_implementation;

static enum output_management_tier client_tier(const struct output_management *om, const struct wl_client *client) {
    return om->host.tier ? om->host.tier(om->host.data, client) : OUTPUT_MANAGEMENT_NONE;
}

static int host_priority(const struct om_output *output) {
    const struct output_management *om = output->om;
    return om->host.get_priority ? om->host.get_priority(om->host.data, output->wlr) : 0;
}

static bool host_can_auto_rotate(const struct om_output *output) {
    const struct output_management *om = output->om;
    return om->host.can_auto_rotate && om->host.can_auto_rotate(om->host.data, output->wlr);
}

static uint32_t host_auto_rotate(const struct om_output *output) {
    const struct output_management *om = output->om;
    return om->host.get_auto_rotate ? om->host.get_auto_rotate(om->host.data, output->wlr) : 0;
}

// ---------------------------------------------------------------- snapshots

static void snapshot_take(struct om_output *output, struct om_snapshot *snapshot) {
    const struct wlr_output *wlr = output->wlr;
    const struct wlr_output_layout_output *placement = wlr_output_layout_get(output->om->layout, output->wlr);
    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->enabled = wlr->enabled;
    snapshot->in_layout = placement != NULL;
    snapshot->x = placement ? placement->x : output->x;
    snapshot->y = placement ? placement->y : output->y;
    snapshot->width = wlr->width;
    snapshot->height = wlr->height;
    snapshot->refresh = wlr->refresh;
    snapshot->scale = wlr->scale;
    snapshot->transform = (int)wlr->transform;
    if (wlr->adaptive_sync_status == WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED) {
        snapshot->vrr_policy = output->vrr_policy == KDE_OUTPUT_DEVICE_V2_VRR_POLICY_NEVER
            ? KDE_OUTPUT_DEVICE_V2_VRR_POLICY_ALWAYS : output->vrr_policy;
    } else {
        snapshot->vrr_policy = KDE_OUTPUT_DEVICE_V2_VRR_POLICY_NEVER;
    }
    snapshot->priority = host_priority(output);
    snapshot->auto_rotate = host_auto_rotate(output);
}

static bool snapshot_equal(const struct om_snapshot *a, const struct om_snapshot *b) {
    return a->enabled == b->enabled && a->in_layout == b->in_layout && a->x == b->x && a->y == b->y
        && a->width == b->width && a->height == b->height && a->refresh == b->refresh
        && fabsf(a->scale - b->scale) < 0.0001f && a->transform == b->transform
        && a->vrr_policy == b->vrr_policy && a->priority == b->priority && a->auto_rotate == b->auto_rotate;
}

// ------------------------------------------------------------------- modes

static struct om_mode *mode_add(struct om_output *output, struct wlr_output_mode *handle,
        int32_t width, int32_t height, int32_t refresh, bool preferred) {
    struct om_mode *mode = calloc(1, sizeof(*mode));
    if (!mode) {
        return NULL;
    }
    mode->output = output;
    mode->handle = handle;
    mode->width = width;
    mode->height = height;
    mode->refresh = refresh;
    mode->preferred = preferred;
    mode->custom = handle == NULL;
    wl_list_init(&mode->resources);
    wl_list_insert(output->modes.prev, &mode->link);
    return mode;
}

static struct om_mode *mode_find(struct om_output *output, int32_t width, int32_t height, int32_t refresh) {
    struct om_mode *mode;
    wl_list_for_each(mode, &output->modes, link) {
        if (mode->width == width && mode->height == height && mode->refresh == refresh) {
            return mode;
        }
    }
    return NULL;
}

// The mode the output runs now, or NULL while it has none (for example while disabled).
static struct om_mode *mode_current(struct om_output *output, bool create) {
    const struct wlr_output *wlr = output->wlr;
    struct om_mode *mode;
    if (wlr->current_mode) {
        wl_list_for_each(mode, &output->modes, link) {
            if (mode->handle == wlr->current_mode) {
                return mode;
            }
        }
    }
    if (wlr->width <= 0 || wlr->height <= 0) {
        return NULL;
    }
    mode = mode_find(output, wlr->width, wlr->height, wlr->refresh);
    if (!mode && create) {
        mode = mode_add(output, NULL, wlr->width, wlr->height, wlr->refresh, false);
    }
    return mode;
}

static struct om_mode_res *device_mode_res(const struct om_device *device, const struct om_mode *mode) {
    struct om_mode_res *res;
    wl_list_for_each(res, &device->mode_res, device_link) {
        if (res->mode == mode) {
            return res;
        }
    }
    return NULL;
}

static void mode_res_destroy(struct wl_resource *resource) {
    struct om_mode_res *res = wl_resource_get_user_data(resource);
    wl_list_remove(&res->mode_link);
    wl_list_remove(&res->device_link);
    free(res);
}

static void mode_release(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct kde_output_device_mode_v2_interface mode_implementation = {
    .release = mode_release,
};

static struct om_mode_res *device_announce_mode(struct om_device *device, struct om_mode *mode) {
    struct om_mode_res *res = calloc(1, sizeof(*res));
    if (!res) {
        wl_resource_post_no_memory(device->resource);
        return NULL;
    }
    const uint32_t version = wl_resource_get_version(device->resource);
    res->resource = wl_resource_create(wl_resource_get_client(device->resource),
        &kde_output_device_mode_v2_interface, version, 0);
    if (!res->resource) {
        free(res);
        wl_resource_post_no_memory(device->resource);
        return NULL;
    }
    res->mode = mode;
    res->device = device;
    wl_list_insert(&mode->resources, &res->mode_link);
    wl_list_insert(&device->mode_res, &res->device_link);
    wl_resource_set_implementation(res->resource, &mode_implementation, res, mode_res_destroy);
    kde_output_device_v2_send_mode(device->resource, res->resource);
    kde_output_device_mode_v2_send_size(res->resource, mode->width, mode->height);
    kde_output_device_mode_v2_send_refresh(res->resource, mode->refresh);
    if (mode->preferred) {
        kde_output_device_mode_v2_send_preferred(res->resource);
    }
    if (version >= SINCE_DEVICE_MODE_FLAGS) {
        kde_output_device_mode_v2_send_flags(res->resource, mode->custom ? KDE_OUTPUT_DEVICE_MODE_V2_FLAGS_CUSTOM : 0);
    }
    return res;
}

// ----------------------------------------------------------------- devices

static uint32_t device_capabilities(const struct om_output *output, uint32_t version) {
    uint32_t flags = 0;
    if (output->wlr->adaptive_sync_supported) {
        flags |= KDE_OUTPUT_DEVICE_V2_CAPABILITY_VRR;
    }
    if (version >= SINCE_CAPABILITY_DISABLE) {
        flags |= KDE_OUTPUT_DEVICE_V2_CAPABILITY_DISABLE;
    }
    if (version >= SINCE_DEVICE_AUTO_ROTATE && host_can_auto_rotate(output)) {
        flags |= KDE_OUTPUT_DEVICE_V2_CAPABILITY_AUTO_ROTATE;
    }
    return flags;
}

static void device_send_state(struct om_device *device, const struct om_snapshot *snapshot) {
    struct om_output *output = device->output;
    const uint32_t version = wl_resource_get_version(device->resource);
    struct wl_resource *resource = device->resource;
    const struct wlr_output *wlr = output->wlr;
    kde_output_device_v2_send_geometry(resource, snapshot->x, snapshot->y, wlr->phys_width, wlr->phys_height,
        (int32_t)wlr->subpixel, wlr->make ? wlr->make : "", wlr->model ? wlr->model : "", snapshot->transform);
    struct om_mode *current = mode_current(output, true);
    if (current) {
        struct om_mode_res *res = device_mode_res(device, current);
        if (!res) {
            res = device_announce_mode(device, current);
        }
        if (res) {
            kde_output_device_v2_send_current_mode(resource, res->resource);
        }
    }
    kde_output_device_v2_send_scale(resource, wl_fixed_from_double(snapshot->scale));
    kde_output_device_v2_send_enabled(resource, snapshot->enabled ? 1 : 0);
    kde_output_device_v2_send_vrr_policy(resource, snapshot->vrr_policy);
    if (version >= SINCE_DEVICE_PRIORITY) {
        kde_output_device_v2_send_priority(resource, (uint32_t)(snapshot->priority < 0 ? 0 : snapshot->priority));
    }
    if (version >= SINCE_DEVICE_AUTO_ROTATE) {
        kde_output_device_v2_send_auto_rotate_policy(resource, snapshot->auto_rotate);
    }
    kde_output_device_v2_send_done(resource);
}

static void device_send_initial(struct om_device *device) {
    struct om_output *output = device->output;
    struct wl_resource *resource = device->resource;
    const uint32_t version = wl_resource_get_version(resource);
    struct om_mode *mode;
    // Modes first, so the current mode event can refer to one of them.
    wl_list_for_each(mode, &output->modes, link) {
        device_announce_mode(device, mode);
    }
    const struct wlr_output *wlr = output->wlr;
    kde_output_device_v2_send_uuid(resource, wlr->name);
    kde_output_device_v2_send_serial_number(resource, wlr->serial ? wlr->serial : "");
    kde_output_device_v2_send_eisa_id(resource, wlr->make ? wlr->make : "");
    kde_output_device_v2_send_capabilities(resource, device_capabilities(output, version));
    kde_output_device_v2_send_overscan(resource, 0);
    kde_output_device_v2_send_rgb_range(resource, KDE_OUTPUT_DEVICE_V2_RGB_RANGE_AUTOMATIC);
    if (version >= SINCE_DEVICE_NAME) {
        kde_output_device_v2_send_name(resource, wlr->name);
    }
    struct om_snapshot snapshot;
    snapshot_take(output, &snapshot);
    device_send_state(device, &snapshot);
}

static void device_destroy(struct wl_resource *resource) {
    struct om_device *device = wl_resource_get_user_data(resource);
    struct om_mode_res *res, *next;
    wl_list_for_each_safe(res, next, &device->mode_res, device_link) {
        // The mode objects belong to the client, which releases them itself.
        wl_list_remove(&res->device_link);
        wl_list_init(&res->device_link);
        res->device = NULL;
    }
    wl_list_remove(&device->link);
    free(device);
}

static void device_release(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static const struct kde_output_device_v2_interface device_implementation = {
    .release = device_release,
};

static struct om_device *device_create(struct om_output *output, struct wl_resource *registry) {
    struct om_device *device = calloc(1, sizeof(*device));
    if (!device) {
        wl_resource_post_no_memory(registry);
        return NULL;
    }
    device->resource = wl_resource_create(wl_resource_get_client(registry), &kde_output_device_v2_interface,
        wl_resource_get_version(registry), 0);
    if (!device->resource) {
        free(device);
        wl_resource_post_no_memory(registry);
        return NULL;
    }
    device->output = output;
    wl_list_init(&device->mode_res);
    wl_list_insert(&output->devices, &device->link);
    wl_resource_set_implementation(device->resource, &device_implementation, device, device_destroy);
    kde_output_device_registry_v2_send_output(registry, device->resource);
    device_send_initial(device);
    return device;
}

// --------------------------------------------------------------- registries

static void registry_stop(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    kde_output_device_registry_v2_send_finished(resource);
    wl_resource_destroy(resource);
}

static const struct kde_output_device_registry_v2_interface registry_implementation = {
    .stop = registry_stop,
};

static void om_ref_destroy(struct wl_resource *resource) {
    struct om_ref *ref = wl_resource_get_user_data(resource);
    wl_list_remove(&ref->link);
    free(ref);
}

static struct om_ref *om_ref_add(struct output_management *om, struct wl_list *list, struct wl_resource *resource) {
    struct om_ref *ref = calloc(1, sizeof(*ref));
    if (!ref) {
        return NULL;
    }
    ref->om = om;
    ref->resource = resource;
    wl_list_insert(list, &ref->link);
    return ref;
}

static void bind_registry(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct output_management *om = data;
    struct wl_resource *resource = wl_resource_create(client, &kde_output_device_registry_v2_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    struct om_ref *ref = om_ref_add(om, &om->registries, resource);
    if (!ref) {
        wl_resource_destroy(resource);
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &registry_implementation, ref, om_ref_destroy);
    if (client_tier(om, client) < OUTPUT_MANAGEMENT_READ) {
        wl_client_post_implementation_error(client, "output devices are not available to this client");
        return;
    }
    if (version < REGISTRY_MIN_VERSION) {
        wl_resource_post_error(resource, KDE_OUTPUT_DEVICE_REGISTRY_V2_ERROR_UNSUPPORTED_VERSION,
            "kde_output_device_registry_v2 needs version %d", REGISTRY_MIN_VERSION);
        return;
    }
    struct om_output *output;
    wl_list_for_each(output, &om->outputs, link) {
        device_create(output, resource);
    }
}

// ----------------------------------------------------------- state updates

static void flush_dirty(void *data) {
    struct output_management *om = data;
    om->idle = NULL;
    struct om_output *output;
    wl_list_for_each(output, &om->outputs, link) {
        if (!output->dirty) {
            continue;
        }
        output->dirty = false;
        struct om_snapshot snapshot;
        snapshot_take(output, &snapshot);
        if (output->sent_valid && snapshot_equal(&snapshot, &output->sent)) {
            continue;
        }
        output->sent = snapshot;
        output->sent_valid = true;
        if (snapshot.in_layout) {
            output->x = snapshot.x;
            output->y = snapshot.y;
            output->placed = true;
        }
        struct om_device *device;
        wl_list_for_each(device, &output->devices, link) {
            device_send_state(device, &snapshot);
        }
    }
}

static void schedule_flush(struct output_management *om) {
    if (!om->idle) {
        om->idle = wl_event_loop_add_idle(om->loop, flush_dirty, om);
        if (!om->idle) {
            flush_dirty(om);
        }
    }
}

static void output_mark_dirty(struct om_output *output) {
    output->dirty = true;
    schedule_flush(output->om);
}

static void output_committed(struct wl_listener *listener, void *data) {
    (void)data;
    struct om_output *output = wl_container_of(listener, output, commit);
    struct om_snapshot snapshot;
    snapshot_take(output, &snapshot);
    if (!output->sent_valid || !snapshot_equal(&snapshot, &output->sent)) {
        output_mark_dirty(output);
    }
}

static void layout_changed(struct wl_listener *listener, void *data) {
    (void)data;
    struct output_management *om = wl_container_of(listener, om, layout_change);
    struct om_output *output;
    wl_list_for_each(output, &om->outputs, link) {
        output_mark_dirty(output);
    }
}

static void output_free(struct om_output *output) {
    struct om_device *device, *next;
    wl_list_for_each_safe(device, next, &output->devices, link) {
        struct om_mode_res *res;
        wl_list_for_each(res, &device->mode_res, device_link) {
            kde_output_device_mode_v2_send_removed(res->resource);
        }
        if (wl_resource_get_version(device->resource) >= SINCE_DEVICE_REMOVED) {
            kde_output_device_v2_send_removed(device->resource);
        }
        // The client still owns the resources and releases them itself.
        wl_list_remove(&device->link);
        wl_list_init(&device->link);
        device->output = NULL;
    }
    struct om_mode *mode, *next_mode;
    wl_list_for_each_safe(mode, next_mode, &output->modes, link) {
        struct om_mode_res *res, *next_res;
        wl_list_for_each_safe(res, next_res, &mode->resources, mode_link) {
            wl_list_remove(&res->mode_link);
            wl_list_init(&res->mode_link);
            res->mode = NULL;
        }
        wl_list_remove(&mode->link);
        free(mode);
    }
    wl_list_remove(&output->link);
    wl_list_remove(&output->commit.link);
    wl_list_remove(&output->destroy.link);
    free(output);
}

static void output_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct om_output *output = wl_container_of(listener, output, destroy);
    output_free(output);
}

void output_management_add_output(struct output_management *om, struct wlr_output *wlr) {
    if (!om || !wlr || wlr->non_desktop) {
        return;
    }
    struct om_output *existing;
    wl_list_for_each(existing, &om->outputs, link) {
        if (existing->wlr == wlr) {
            return;
        }
    }
    struct om_output *output = calloc(1, sizeof(*output));
    if (!output) {
        return;
    }
    output->om = om;
    output->wlr = wlr;
    output->serial = ++om->next_serial;
    wl_list_init(&output->modes);
    wl_list_init(&output->devices);
    struct wlr_output_mode *wlr_mode;
    wl_list_for_each(wlr_mode, &wlr->modes, link) {
        mode_add(output, wlr_mode, wlr_mode->width, wlr_mode->height, wlr_mode->refresh, wlr_mode->preferred);
    }
    mode_current(output, true);
    const struct wlr_output_layout_output *placement = wlr_output_layout_get(om->layout, wlr);
    if (placement) {
        output->x = placement->x;
        output->y = placement->y;
        output->placed = true;
    }
    wl_list_insert(om->outputs.prev, &output->link);
    output->commit.notify = output_committed;
    wl_signal_add(&wlr->events.commit, &output->commit);
    output->destroy.notify = output_destroyed;
    wl_signal_add(&wlr->events.destroy, &output->destroy);
    struct om_ref *registry;
    wl_list_for_each(registry, &om->registries, link) {
        if (client_tier(om, wl_resource_get_client(registry->resource)) >= OUTPUT_MANAGEMENT_READ
                && wl_resource_get_version(registry->resource) >= REGISTRY_MIN_VERSION) {
            device_create(output, registry->resource);
        }
    }
    output->dirty = true;
    schedule_flush(om);
}

void output_management_output_changed(struct output_management *om, struct wlr_output *wlr) {
    if (!om) {
        return;
    }
    struct om_output *output;
    wl_list_for_each(output, &om->outputs, link) {
        if (output->wlr == wlr) {
            output_mark_dirty(output);
            return;
        }
    }
}

// -------------------------------------------------------------- apply logic

static struct om_output *find_output(struct output_management *om, uint64_t serial) {
    struct om_output *output;
    wl_list_for_each(output, &om->outputs, link) {
        if (output->serial == serial) {
            return output;
        }
    }
    return NULL;
}

struct plan {
    struct om_output *output;
    struct om_change *change;
    // Target state.
    bool enabled, mode_change;
    struct wlr_output_mode *mode;       // NULL selects the custom mode below
    int32_t width, height, refresh;
    float scale;
    int transform;
    bool vrr;
    uint32_t vrr_policy;
    bool position_change;
    int x, y;
    bool priority_change;
    int priority;
    bool auto_rotate_change;
    uint32_t auto_rotate;
    bool state_change;
    // State to return to.
    bool old_enabled, old_vrr, old_in_layout, old_auto_position;
    struct wlr_output_mode *old_mode;
    int32_t old_width, old_height, old_refresh;
    float old_scale;
    enum wl_output_transform old_transform;
    uint32_t old_vrr_policy;
    int old_x, old_y, old_priority;
    // Progress, for the rollback.
    bool committed, layout_done, priority_done;
};

static void fail_reason(char *reason, size_t size, const char *format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(reason, size, format, args);
    va_end(args);
}

static bool build_state(const struct plan *plan, struct wlr_output_state *state) {
    struct wlr_output *wlr = plan->output->wlr;
    wlr_output_state_init(state);
    wlr_output_state_set_enabled(state, plan->enabled);
    if (!plan->enabled) {
        return true;
    }
    if (plan->mode_change || !wlr->enabled) {
        if (plan->mode_change) {
            if (plan->mode) {
                wlr_output_state_set_mode(state, plan->mode);
            } else {
                wlr_output_state_set_custom_mode(state, plan->width, plan->height, plan->refresh);
            }
        } else if (wlr->current_mode) {
            wlr_output_state_set_mode(state, wlr->current_mode);
        } else if (wlr_output_preferred_mode(wlr)) {
            wlr_output_state_set_mode(state, wlr_output_preferred_mode(wlr));
        } else if (wlr->width > 0 && wlr->height > 0) {
            wlr_output_state_set_custom_mode(state, wlr->width, wlr->height, wlr->refresh);
        }
    }
    if (fabsf(plan->scale - wlr->scale) > 0.0001f || !wlr->enabled) {
        wlr_output_state_set_scale(state, plan->scale);
    }
    if (plan->transform != (int)wlr->transform || !wlr->enabled) {
        wlr_output_state_set_transform(state, (enum wl_output_transform)plan->transform);
    }
    if (wlr->adaptive_sync_supported
            && plan->vrr != (wlr->adaptive_sync_status == WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED)) {
        wlr_output_state_set_adaptive_sync_enabled(state, plan->vrr);
    }
    return true;
}

static bool build_restore_state(const struct plan *plan, struct wlr_output_state *state) {
    const struct wlr_output *wlr = plan->output->wlr;
    wlr_output_state_init(state);
    wlr_output_state_set_enabled(state, plan->old_enabled);
    if (!plan->old_enabled) {
        return true;
    }
    if (plan->old_mode) {
        wlr_output_state_set_mode(state, plan->old_mode);
    } else if (plan->old_width > 0 && plan->old_height > 0) {
        wlr_output_state_set_custom_mode(state, plan->old_width, plan->old_height, plan->old_refresh);
    }
    wlr_output_state_set_scale(state, plan->old_scale);
    wlr_output_state_set_transform(state, plan->old_transform);
    if (wlr->adaptive_sync_supported) {
        wlr_output_state_set_adaptive_sync_enabled(state, plan->old_vrr);
    }
    return true;
}

static void auto_position(const struct output_management *om, int *x, int *y) {
    struct wlr_box box = {0};
    wlr_output_layout_get_box(om->layout, NULL, &box);
    *x = box.x + box.width;
    *y = box.y;
}

static bool plan_change(struct output_management *om, struct om_change *change, struct plan *plan,
        char *reason, size_t reason_size) {
    struct om_output *output = find_output(om, change->serial);
    if (!output) {
        fail_reason(reason, reason_size, "An output in the configuration was disconnected");
        return false;
    }
    struct wlr_output *wlr = output->wlr;
    const struct wlr_output_layout_output *placement = wlr_output_layout_get(om->layout, wlr);
    memset(plan, 0, sizeof(*plan));
    plan->output = output;
    plan->change = change;
    plan->old_enabled = wlr->enabled;
    plan->old_mode = wlr->current_mode;
    plan->old_width = wlr->width;
    plan->old_height = wlr->height;
    plan->old_refresh = wlr->refresh;
    plan->old_scale = wlr->scale;
    plan->old_transform = wlr->transform;
    plan->old_vrr = wlr->adaptive_sync_status == WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED;
    plan->old_vrr_policy = output->vrr_policy;
    plan->old_in_layout = placement != NULL;
    plan->old_auto_position = placement && placement->auto_configured;
    plan->old_x = placement ? placement->x : output->x;
    plan->old_y = placement ? placement->y : output->y;
    plan->old_priority = host_priority(output);

    plan->enabled = change->has_enable ? change->enable : wlr->enabled;
    plan->scale = change->has_scale ? (float)change->scale : wlr->scale;
    if (!(plan->scale > 0.0f) || plan->scale > 16.0f || !isfinite(plan->scale)) {
        fail_reason(reason, reason_size, "Scale %.3f of %s is out of range", change->scale, wlr->name);
        return false;
    }
    if (change->has_scale) {
        // Clients learn the scale in 120ths (wp_fractional_scale_v1). Use the same
        // value, so what the compositor applies is what clients draw for.
        plan->scale = roundf(plan->scale * 120.0f) / 120.0f;
        if (!(plan->scale > 0.0f)) {
            fail_reason(reason, reason_size, "Scale %.3f of %s is too small", change->scale, wlr->name);
            return false;
        }
    }
    plan->transform = change->has_transform ? change->transform : (int)wlr->transform;
    if (plan->transform < WL_OUTPUT_TRANSFORM_NORMAL || plan->transform > WL_OUTPUT_TRANSFORM_FLIPPED_270) {
        fail_reason(reason, reason_size, "Transform %d of %s is not valid", plan->transform, wlr->name);
        return false;
    }
    if (change->has_auto_rotate) {
        if (change->auto_rotate > AUTO_ROTATE_POLICY_ALWAYS) {
            fail_reason(reason, reason_size, "Automatic rotation policy %u of %s is not valid", change->auto_rotate,
                wlr->name);
            return false;
        }
        if (!host_can_auto_rotate(output)) {
            fail_reason(reason, reason_size, "%s cannot rotate automatically", wlr->name);
            return false;
        }
        plan->auto_rotate = change->auto_rotate;
        plan->auto_rotate_change = change->auto_rotate != host_auto_rotate(output);
    }
    plan->vrr_policy = change->has_vrr ? change->vrr_policy : output->vrr_policy;
    if (plan->vrr_policy > KDE_OUTPUT_DEVICE_V2_VRR_POLICY_AUTOMATIC) {
        fail_reason(reason, reason_size, "Adaptive sync policy %u of %s is not valid", plan->vrr_policy, wlr->name);
        return false;
    }
    plan->vrr = plan->vrr_policy != KDE_OUTPUT_DEVICE_V2_VRR_POLICY_NEVER;
    if (change->has_vrr && plan->vrr && !wlr->adaptive_sync_supported) {
        fail_reason(reason, reason_size, "%s does not support adaptive sync", wlr->name);
        return false;
    }
    if (!wlr->adaptive_sync_supported) {
        plan->vrr = false;
    }
    plan->width = wlr->width;
    plan->height = wlr->height;
    plan->refresh = wlr->refresh;
    plan->mode = wlr->current_mode;
    if (change->has_mode) {
        struct om_mode *mode = mode_find(output, change->mode_width, change->mode_height, change->mode_refresh);
        if (!mode && (!change->custom_mode || !wlr_output_is_headless(wlr)
                || change->mode_width < 64 || change->mode_width > 4096
                || change->mode_height < 64 || change->mode_height > 4096
                || change->mode_refresh != 60000)) {
            fail_reason(reason, reason_size, "%s has no %dx%d@%d mode", wlr->name,
                change->mode_width, change->mode_height, change->mode_refresh);
            return false;
        }
        plan->mode = mode ? mode->handle : NULL;
        plan->width = mode ? mode->width : change->mode_width;
        plan->height = mode ? mode->height : change->mode_height;
        plan->refresh = mode ? mode->refresh : change->mode_refresh;
        plan->mode_change = plan->mode ? plan->mode != wlr->current_mode
            : (plan->width != wlr->width || plan->height != wlr->height || plan->refresh != wlr->refresh);
    }
    plan->position_change = change->has_position;
    plan->x = change->has_position ? change->x : plan->old_x;
    plan->y = change->has_position ? change->y : plan->old_y;
    plan->priority = (int)(change->has_priority ? change->priority : (uint32_t)plan->old_priority);
    plan->priority_change = change->has_priority && plan->priority != plan->old_priority;

    if (plan->enabled != wlr->enabled) {
        plan->state_change = true;
    } else if (plan->enabled) {
        plan->state_change = plan->mode_change || fabsf(plan->scale - wlr->scale) > 0.0001f
            || plan->transform != (int)wlr->transform
            || (wlr->adaptive_sync_supported
                && plan->vrr != (wlr->adaptive_sync_status == WLR_OUTPUT_ADAPTIVE_SYNC_ENABLED));
    }
    return true;
}

static void restore_plans(struct output_management *om, struct plan *plans, size_t count) {
    for (size_t i = count; i-- > 0;) {
        struct plan *plan = &plans[i];
        if (!plan->committed) {
            continue;
        }
        struct wlr_output_state state;
        build_restore_state(plan, &state);
        if (!wlr_output_commit_state(plan->output->wlr, &state)) {
            wlr_log(WLR_ERROR, "Could not restore the previous state of %s", plan->output->wlr->name);
        }
        wlr_output_state_finish(&state);
        plan->committed = false;
    }
    for (size_t i = count; i-- > 0;) {
        struct plan *plan = &plans[i];
        struct wlr_output *wlr = plan->output->wlr;
        if (plan->layout_done) {
            const bool in_layout = wlr_output_layout_get(om->layout, wlr) != NULL;
            if (plan->old_in_layout && !in_layout && om->host.attach) {
                if (om->host.attach(om->host.data, wlr, plan->old_x, plan->old_y)
                        && plan->old_auto_position)
                    wlr_output_layout_add_auto(om->layout, wlr);
            } else if (plan->old_in_layout && in_layout) {
                if (plan->old_auto_position) wlr_output_layout_add_auto(om->layout, wlr);
                else wlr_output_layout_add(om->layout, wlr, plan->old_x, plan->old_y);
            } else if (!plan->old_in_layout && in_layout && om->host.detach) {
                om->host.detach(om->host.data, wlr);
            }
            plan->layout_done = false;
        }
        if (plan->priority_done && om->host.set_priority) {
            om->host.set_priority(om->host.data, wlr, plan->old_priority);
            plan->priority_done = false;
        }
    }
}

static bool apply_plans(struct output_management *om, struct plan *plans, size_t count,
        char *reason, size_t reason_size) {
    // At least one desktop output has to remain on.
    size_t enabled_before = 0, enabled_after = 0;
    struct om_output *output;
    wl_list_for_each(output, &om->outputs, link) {
        bool after = output->wlr->enabled;
        if (output->wlr->enabled) {
            enabled_before++;
        }
        for (size_t i = 0; i < count; i++) {
            if (plans[i].output == output) {
                after = plans[i].enabled;
            }
        }
        if (after) {
            enabled_after++;
        }
    }
    if (enabled_before > 0 && enabled_after == 0) {
        fail_reason(reason, reason_size, "At least one output must stay enabled");
        return false;
    }

    // Test every state before touching anything.
    for (size_t i = 0; i < count; i++) {
        struct plan *plan = &plans[i];
        if (!plan->state_change) {
            continue;
        }
        if (plan->enabled && !plan->output->wlr->enabled && om->host.prepare_enable
                && !om->host.prepare_enable(om->host.data, plan->output->wlr)) {
            fail_reason(reason, reason_size, "%s could not be prepared for use", plan->output->wlr->name);
            return false;
        }
        struct wlr_output_state state;
        build_state(plan, &state);
        const bool accepted = wlr_output_test_state(plan->output->wlr, &state);
        wlr_output_state_finish(&state);
        if (!accepted) {
            fail_reason(reason, reason_size, "%s rejected the requested state", plan->output->wlr->name);
            return false;
        }
    }

    // Commit what stays enabled first and the outputs to switch off last.
    for (int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < count; i++) {
            struct plan *plan = &plans[i];
            if (!plan->state_change || plan->enabled != (pass == 0)) {
                continue;
            }
            struct wlr_output_state state;
            build_state(plan, &state);
            const bool committed = wlr_output_commit_state(plan->output->wlr, &state);
            wlr_output_state_finish(&state);
            if (!committed) {
                fail_reason(reason, reason_size, "%s could not apply the requested state", plan->output->wlr->name);
                restore_plans(om, plans, count);
                return false;
            }
            plan->committed = true;
        }
    }

    for (size_t i = 0; i < count; i++) {
        struct plan *plan = &plans[i];
        struct wlr_output *wlr = plan->output->wlr;
        const struct wlr_output_layout_output *placement = wlr_output_layout_get(om->layout, wlr);
        if (plan->enabled) {
            int x = plan->x, y = plan->y;
            if (!plan->position_change && !plan->old_in_layout && !plan->output->placed) {
                auto_position(om, &x, &y);
            }
            if (!placement) {
                if (!om->host.attach || !om->host.attach(om->host.data, wlr, x, y)) {
                    fail_reason(reason, reason_size, "%s could not be added to the layout", wlr->name);
                    restore_plans(om, plans, count);
                    return false;
                }
                plan->layout_done = true;
            } else if (plan->position_change && (placement->auto_configured || placement->x != x || placement->y != y)) {
                // An explicit coordinate equal to the current automatic
                // position is still a change of placement policy. Without
                // this, a subsequent manual output moves the old output.
                if (!wlr_output_layout_add(om->layout, wlr, x, y)) {
                    fail_reason(reason, reason_size, "%s could not be positioned", wlr->name);
                    restore_plans(om, plans, count);
                    return false;
                }
                plan->layout_done = true;
            }
        } else if (placement) {
            if (om->host.detach) {
                om->host.detach(om->host.data, wlr);
            }
            plan->layout_done = true;
        }
        if (plan->priority_change && om->host.set_priority) {
            om->host.set_priority(om->host.data, wlr, plan->priority);
            plan->priority_done = true;
        }
    }

    for (size_t i = 0; i < count; i++) {
        struct plan *plan = &plans[i];
        // A change of the variable refresh policy alone is still a change the user made and must be remembered.
        const bool vrr_changed = plan->output->vrr_policy != plan->vrr_policy;
        plan->output->vrr_policy = plan->vrr_policy;
        // So is a change of the automatic rotation policy; the host keeps it and rotates.
        const bool rotate_changed = plan->auto_rotate_change && om->host.set_auto_rotate;
        if (rotate_changed) {
            om->host.set_auto_rotate(om->host.data, plan->output->wlr, plan->auto_rotate);
        }
        if (plan->position_change) {
            plan->output->x = plan->x;
            plan->output->y = plan->y;
            plan->output->placed = true;
        }
        if (plan->committed || plan->layout_done || plan->priority_done || vrr_changed || rotate_changed) {
            if (om->host.applied) {
                om->host.applied(om->host.data, plan->output->wlr);
            }
        }
        output_mark_dirty(plan->output);
    }
    return true;
}

static bool config_apply_changes(struct om_config *config, char *reason, size_t reason_size) {
    struct output_management *om = config->om;
    if (config->problem[0]) {
        fail_reason(reason, reason_size, "%s", config->problem);
        return false;
    }
    if (om->host.busy && om->host.busy(om->host.data)) {
        fail_reason(reason, reason_size, "The session is locked");
        return false;
    }
    size_t count = 0;
    struct om_change *change;
    wl_list_for_each(change, &config->changes, link) {
        count++;
    }
    if (count == 0) {
        return true;
    }
    struct plan *plans = calloc(count, sizeof(*plans));
    if (!plans) {
        fail_reason(reason, reason_size, "Out of memory");
        return false;
    }
    size_t index = 0;
    bool ok = true;
    wl_list_for_each(change, &config->changes, link) {
        if (!plan_change(om, change, &plans[index], reason, reason_size)) {
            ok = false;
            break;
        }
        index++;
    }
    if (ok) {
        ok = apply_plans(om, plans, count, reason, reason_size);
    }
    free(plans);
    return ok;
}

// ----------------------------------------------------------- configuration

static void config_destroy(struct wl_resource *resource) {
    struct om_config *config = wl_resource_get_user_data(resource);
    struct om_change *change, *next;
    wl_list_for_each_safe(change, next, &config->changes, link) {
        wl_list_remove(&change->link);
        free(change);
    }
    wl_list_remove(&config->link);
    free(config);
}

static void config_problem(struct om_config *config, const char *format, ...) {
    if (config->problem[0]) {
        return;
    }
    va_list args;
    va_start(args, format);
    vsnprintf(config->problem, sizeof(config->problem), format, args);
    va_end(args);
}

static struct om_change *config_change(struct om_config *config, struct wl_resource *device_resource) {
    struct om_device *device = wl_resource_get_user_data(device_resource);
    if (!device || !device->output) {
        config_problem(config, "An output in the configuration was disconnected");
        return NULL;
    }
    struct om_change *change;
    wl_list_for_each(change, &config->changes, link) {
        if (change->serial == device->output->serial) {
            return change;
        }
    }
    change = calloc(1, sizeof(*change));
    if (!change) {
        wl_resource_post_no_memory(config->resource);
        return NULL;
    }
    change->serial = device->output->serial;
    wl_list_insert(config->changes.prev, &change->link);
    return change;
}

static void config_enable(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, int32_t enable) {
    (void)client;
    struct om_config *config = wl_resource_get_user_data(resource);
    struct om_change *change = config_change(config, device);
    if (change) {
        change->has_enable = true;
        change->enable = enable != 0;
    }
}

static void config_mode(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, struct wl_resource *mode_resource) {
    (void)client;
    struct om_config *config = wl_resource_get_user_data(resource);
    struct om_change *change = config_change(config, device);
    if (!change) {
        return;
    }
    const struct om_mode_res *res = wl_resource_get_user_data(mode_resource);
    const struct om_device *owner = wl_resource_get_user_data(device);
    if (!res || !res->mode || !owner->output || res->mode->output != owner->output) {
        config_problem(config, "The requested mode does not belong to the output");
        return;
    }
    change->has_mode = true;
    change->mode_width = res->mode->width;
    change->mode_height = res->mode->height;
    change->mode_refresh = res->mode->refresh;
}

static void config_transform(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, int32_t transform) {
    (void)client;
    struct om_change *change = config_change(wl_resource_get_user_data(resource), device);
    if (change) {
        change->has_transform = true;
        change->transform = transform;
    }
}

static void config_position(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, int32_t x, int32_t y) {
    (void)client;
    struct om_change *change = config_change(wl_resource_get_user_data(resource), device);
    if (change) {
        change->has_position = true;
        change->x = x;
        change->y = y;
    }
}

static void config_scale(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, wl_fixed_t scale) {
    (void)client;
    struct om_change *change = config_change(wl_resource_get_user_data(resource), device);
    if (change) {
        change->has_scale = true;
        change->scale = wl_fixed_to_double(scale);
    }
}

static void config_apply(struct wl_client *client, struct wl_resource *resource) {
    struct om_config *config = wl_resource_get_user_data(resource);
    if (config->applied) {
        wl_resource_post_error(resource, KDE_OUTPUT_CONFIGURATION_V2_ERROR_ALREADY_APPLIED,
            "the configuration was already applied");
        return;
    }
    config->applied = true;
    char reason[192] = "";
    bool ok;
    if (client_tier(config->om, client) < OUTPUT_MANAGEMENT_WRITE) {
        fail_reason(reason, sizeof(reason), "This client may not change outputs");
        ok = false;
    } else {
        ok = config_apply_changes(config, reason, sizeof(reason));
    }
    if (ok) {
        kde_output_configuration_v2_send_applied(resource);
        return;
    }
    wlr_log(WLR_INFO, "Refused an output configuration: %s", reason);
    if (wl_resource_get_version(resource) >= SINCE_CONFIG_FAILURE_REASON) {
        kde_output_configuration_v2_send_failure_reason(resource, reason);
    }
    kde_output_configuration_v2_send_failed(resource);
}

static void config_destroy_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void config_overscan(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, uint32_t overscan) {
    (void)client;
    (void)device;
    if (overscan != 0) {
        // wlroots has no overscan support, and no device advertises the capability.
        config_problem(wl_resource_get_user_data(resource), "Overscan is not supported");
    }
}

static void config_set_vrr_policy(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, uint32_t policy) {
    (void)client;
    struct om_change *change = config_change(wl_resource_get_user_data(resource), device);
    if (change) {
        change->has_vrr = true;
        change->vrr_policy = policy;
    }
}

static void config_set_rgb_range(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, uint32_t range) {
    (void)client;
    (void)device;
    if (range != KDE_OUTPUT_DEVICE_V2_RGB_RANGE_AUTOMATIC) {
        config_problem(wl_resource_get_user_data(resource), "The RGB range cannot be changed");
    }
}

static void config_set_priority(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, uint32_t priority) {
    (void)client;
    struct om_change *change = config_change(wl_resource_get_user_data(resource), device);
    if (change) {
        change->has_priority = true;
        change->priority = priority;
    }
}

static void config_set_primary_output(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device) {
    config_set_priority(client, resource, device, 1);
}

#define UNSUPPORTED_UINT(name, label) \
    static void name(struct wl_client *client, struct wl_resource *resource, \
            struct wl_resource *device, uint32_t value) { \
        (void)client; (void)device; (void)value; \
        config_problem(wl_resource_get_user_data(resource), label " is not supported"); \
    }
#define UNSUPPORTED_STRING(name, label) \
    static void name(struct wl_client *client, struct wl_resource *resource, \
            struct wl_resource *device, const char *value) { \
        (void)client; (void)device; (void)value; \
        config_problem(wl_resource_get_user_data(resource), label " is not supported"); \
    }

UNSUPPORTED_UINT(config_set_high_dynamic_range, "High dynamic range")
UNSUPPORTED_UINT(config_set_sdr_brightness, "SDR brightness")
UNSUPPORTED_UINT(config_set_wide_color_gamut, "Wide color gamut")
static void config_set_auto_rotate_policy(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, uint32_t policy) {
    (void)client;
    struct om_change *change = config_change(wl_resource_get_user_data(resource), device);
    if (change) {
        change->has_auto_rotate = true;
        change->auto_rotate = policy;
    }
}
UNSUPPORTED_UINT(config_set_sdr_gamut_wideness, "SDR gamut wideness")
UNSUPPORTED_UINT(config_set_color_profile_source, "Color profile selection")
UNSUPPORTED_UINT(config_set_brightness, "Brightness")
UNSUPPORTED_UINT(config_set_color_power_tradeoff, "Color power trade-off")
UNSUPPORTED_UINT(config_set_dimming, "Dimming")
UNSUPPORTED_UINT(config_set_ddc_ci_allowed, "DDC/CI")
UNSUPPORTED_UINT(config_set_max_bits_per_color, "Maximum bits per color")
UNSUPPORTED_UINT(config_set_edr_policy, "EDR")
UNSUPPORTED_UINT(config_set_sharpness, "Sharpness")
UNSUPPORTED_UINT(config_set_auto_brightness, "Automatic brightness")
UNSUPPORTED_UINT(config_set_hdr_color_profile_source, "HDR color profile selection")
UNSUPPORTED_UINT(config_set_abm_level, "Adaptive backlight")
UNSUPPORTED_STRING(config_set_icc_profile_path, "ICC profiles")
static void config_set_replication_source(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, const char *value) {
    (void)client; (void)device;
    // KScreen sends this for every output; an empty source means "not replicating", which is supported.
    if (value && *value) {
        config_problem(wl_resource_get_user_data(resource), "Output replication is not supported");
    }
}
UNSUPPORTED_STRING(config_set_hdr_icc_profile_path, "HDR ICC profiles")

static void config_set_brightness_overrides(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, int32_t peak, int32_t average, int32_t minimum) {
    (void)client;
    (void)device;
    (void)peak;
    (void)average;
    (void)minimum;
    config_problem(wl_resource_get_user_data(resource), "Brightness overrides are not supported");
}

static void config_set_custom_modes(struct wl_client *client, struct wl_resource *resource,
        struct wl_resource *device, struct wl_resource *modes) {
    (void)client;
    (void)device;
    (void)modes;
    config_problem(wl_resource_get_user_data(resource), "Custom modes are not supported");
}

static const struct kde_output_configuration_v2_interface config_implementation = {
    .enable = config_enable,
    .mode = config_mode,
    .transform = config_transform,
    .position = config_position,
    .scale = config_scale,
    .apply = config_apply,
    .destroy = config_destroy_request,
    .overscan = config_overscan,
    .set_vrr_policy = config_set_vrr_policy,
    .set_rgb_range = config_set_rgb_range,
    .set_primary_output = config_set_primary_output,
    .set_priority = config_set_priority,
    .set_high_dynamic_range = config_set_high_dynamic_range,
    .set_sdr_brightness = config_set_sdr_brightness,
    .set_wide_color_gamut = config_set_wide_color_gamut,
    .set_auto_rotate_policy = config_set_auto_rotate_policy,
    .set_icc_profile_path = config_set_icc_profile_path,
    .set_brightness_overrides = config_set_brightness_overrides,
    .set_sdr_gamut_wideness = config_set_sdr_gamut_wideness,
    .set_color_profile_source = config_set_color_profile_source,
    .set_brightness = config_set_brightness,
    .set_color_power_tradeoff = config_set_color_power_tradeoff,
    .set_dimming = config_set_dimming,
    .set_replication_source = config_set_replication_source,
    .set_ddc_ci_allowed = config_set_ddc_ci_allowed,
    .set_max_bits_per_color = config_set_max_bits_per_color,
    .set_edr_policy = config_set_edr_policy,
    .set_sharpness = config_set_sharpness,
    .set_custom_modes = config_set_custom_modes,
    .set_auto_brightness = config_set_auto_brightness,
    .set_hdr_icc_profile_path = config_set_hdr_icc_profile_path,
    .set_hdr_color_profile_source = config_set_hdr_color_profile_source,
    .set_abm_level = config_set_abm_level,
};

// ------------------------------------------------------- management global

static void mode_list_destroy_request(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    wl_resource_destroy(resource);
}

static void mode_list_add_mode(struct wl_client *client, struct wl_resource *resource) {
    (void)client;
    (void)resource;
}

static void mode_list_set_resolution(struct wl_client *client, struct wl_resource *resource,
        uint32_t width, uint32_t height) {
    (void)client;
    (void)resource;
    (void)width;
    (void)height;
}

static void mode_list_set_refresh_rate(struct wl_client *client, struct wl_resource *resource, uint32_t refresh) {
    (void)client;
    (void)resource;
    (void)refresh;
}

static void mode_list_set_reduced_blanking(struct wl_client *client, struct wl_resource *resource, uint32_t reduced) {
    (void)client;
    (void)resource;
    (void)reduced;
}

static void mode_list_add_cvt(struct wl_client *client, struct wl_resource *resource,
        uint32_t dot_clock, uint32_t hdisplay, uint32_t hsync_start, uint32_t hsync_end, uint32_t htotal,
        uint32_t hskew, uint32_t vdisplay, uint32_t vsync_start, uint32_t vsync_end, uint32_t vtotal,
        uint32_t vscan, uint32_t flags) {
    (void)client;
    (void)resource;
    (void)dot_clock;
    (void)hdisplay;
    (void)hsync_start;
    (void)hsync_end;
    (void)htotal;
    (void)hskew;
    (void)vdisplay;
    (void)vsync_start;
    (void)vsync_end;
    (void)vtotal;
    (void)vscan;
    (void)flags;
}

// Custom mode lists are accepted and ignored: applying them is refused above.
static const struct kde_mode_list_v2_interface mode_list_implementation = {
    .destroy = mode_list_destroy_request,
    .add_mode = mode_list_add_mode,
    .set_resolution = mode_list_set_resolution,
    .set_refresh_rate = mode_list_set_refresh_rate,
    .set_reduced_blanking = mode_list_set_reduced_blanking,
    .add_cvt = mode_list_add_cvt,
};

static void management_create_configuration(struct wl_client *client, struct wl_resource *resource, uint32_t id) {
    struct om_ref *ref = wl_resource_get_user_data(resource);
    struct om_config *config = calloc(1, sizeof(*config));
    if (!config) {
        wl_resource_post_no_memory(resource);
        return;
    }
    config->resource = wl_resource_create(client, &kde_output_configuration_v2_interface,
        wl_resource_get_version(resource), id);
    if (!config->resource) {
        free(config);
        wl_resource_post_no_memory(resource);
        return;
    }
    config->om = ref->om;
    wl_list_init(&config->changes);
    wl_list_insert(&ref->om->configs, &config->link);
    wl_resource_set_implementation(config->resource, &config_implementation, config, config_destroy);
}

static void management_create_mode_list(struct wl_client *client, struct wl_resource *resource, uint32_t id) {
    struct om_ref *ref = wl_resource_get_user_data(resource);
    struct wl_resource *list = wl_resource_create(client, &kde_mode_list_v2_interface,
        wl_resource_get_version(resource), id);
    if (!list) {
        wl_resource_post_no_memory(resource);
        return;
    }
    struct om_ref *entry = om_ref_add(ref->om, &ref->om->managements, list);
    if (!entry) {
        wl_resource_destroy(list);
        wl_resource_post_no_memory(resource);
        return;
    }
    wl_resource_set_implementation(list, &mode_list_implementation, entry, om_ref_destroy);
}

static const struct kde_output_management_v2_interface management_implementation = {
    .create_configuration = management_create_configuration,
    .create_mode_list = management_create_mode_list,
};

static void bind_management(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct output_management *om = data;
    struct wl_resource *resource = wl_resource_create(client, &kde_output_management_v2_interface, version, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    struct om_ref *ref = om_ref_add(om, &om->managements, resource);
    if (!ref) {
        wl_resource_destroy(resource);
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &management_implementation, ref, om_ref_destroy);
    if (client_tier(om, client) < OUTPUT_MANAGEMENT_WRITE) {
        wl_client_post_implementation_error(client, "output management is restricted to the trusted desktop shell");
    }
}

// ---------------------------------------------------------------- lifecycle

bool output_management_filter_global(const struct output_management *om, const struct wl_client *client,
        const struct wl_global *global, bool *visible) {
    if (!om) {
        return false;
    }
    if (global == om->registry_global) {
        *visible = client_tier(om, client) >= OUTPUT_MANAGEMENT_READ;
        return true;
    }
    if (global == om->management_global) {
        *visible = client_tier(om, client) >= OUTPUT_MANAGEMENT_WRITE;
        return true;
    }
    return false;
}

struct output_management *output_management_create(struct wl_display *display,
        struct wlr_output_layout *layout, const struct output_management_host *host) {
    struct output_management *om = calloc(1, sizeof(*om));
    if (!om) {
        return NULL;
    }
    om->display = display;
    om->loop = wl_display_get_event_loop(display);
    om->layout = layout;
    if (host) {
        om->host = *host;
    }
    wl_list_init(&om->outputs);
    wl_list_init(&om->registries);
    wl_list_init(&om->managements);
    wl_list_init(&om->configs);
    om->registry_global = wl_global_create(display, &kde_output_device_registry_v2_interface,
        DEVICE_VERSION, om, bind_registry);
    om->management_global = wl_global_create(display, &kde_output_management_v2_interface,
        MANAGEMENT_VERSION, om, bind_management);
    if (!om->registry_global || !om->management_global) {
        if (om->registry_global) {
            wl_global_destroy(om->registry_global);
        }
        if (om->management_global) {
            wl_global_destroy(om->management_global);
        }
        free(om);
        return NULL;
    }
    om->layout_change.notify = layout_changed;
    wl_signal_add(&layout->events.change, &om->layout_change);
    return om;
}

void output_management_destroy(struct output_management *om) {
    if (!om) {
        return;
    }
    wl_global_destroy(om->registry_global);
    wl_global_destroy(om->management_global);
    if (om->idle) {
        wl_event_source_remove(om->idle);
    }
    wl_list_remove(&om->layout_change.link);
    struct om_ref *ref, *next_ref;
    wl_list_for_each_safe(ref, next_ref, &om->registries, link) {
        wl_resource_destroy(ref->resource);
    }
    wl_list_for_each_safe(ref, next_ref, &om->managements, link) {
        wl_resource_destroy(ref->resource);
    }
    struct om_config *config, *next_config;
    wl_list_for_each_safe(config, next_config, &om->configs, link) {
        wl_resource_destroy(config->resource);
    }
    struct om_output *output, *next_output;
    wl_list_for_each_safe(output, next_output, &om->outputs, link) {
        struct om_device *device, *next_device;
        wl_list_for_each_safe(device, next_device, &output->devices, link) {
            wl_resource_destroy(device->resource);
        }
        output_free(output);
    }
    free(om);
}

// ------------------------------------------------------- Lavender's own API

void output_management_foreach(struct output_management *om, output_management_info_fn fn, void *data) {
    struct output_management_info *info = calloc(1, sizeof(*info));
    if (!info) return;
    struct om_output *output;
    wl_list_for_each(output, &om->outputs, link) {
        memset(info, 0, sizeof(*info));
        const struct wlr_output *wlr = output->wlr;
        struct om_snapshot snapshot;
        snapshot_take(output, &snapshot);
        snprintf(info->name, sizeof(info->name), "%s", wlr->name);
        snprintf(info->make, sizeof(info->make), "%s", wlr->make ? wlr->make : "");
        snprintf(info->model, sizeof(info->model), "%s", wlr->model ? wlr->model : "");
        snprintf(info->serial, sizeof(info->serial), "%s", wlr->serial ? wlr->serial : "");
        info->enabled = snapshot.enabled;
        info->internal = om->host.is_internal && om->host.is_internal(om->host.data, output->wlr);
        info->x = snapshot.x;
        info->y = snapshot.y;
        info->width = snapshot.width;
        info->height = snapshot.height;
        info->refresh = snapshot.refresh;
        info->scale = snapshot.scale;
        info->transform = snapshot.transform;
        info->vrr_policy = snapshot.vrr_policy;
        info->priority = snapshot.priority;
        info->physical_width_mm = wlr->phys_width;
        info->physical_height_mm = wlr->phys_height;
        struct om_mode *mode;
        wl_list_for_each(mode, &output->modes, link) {
            if (info->mode_count == OUTPUT_MANAGEMENT_MAX_MODES) break;
            info->modes[info->mode_count++] = (struct output_management_mode_info){
                .width = mode->width, .height = mode->height, .refresh = mode->refresh, .preferred = mode->preferred};
        }
        fn(data, info);
    }
    free(info);
}

static struct om_output *find_output_by_name(struct output_management *om, const char *name) {
    struct om_output *output;
    wl_list_for_each(output, &om->outputs, link) {
        if (!strcmp(output->wlr->name, name)) return output;
    }
    return NULL;
}

bool output_management_apply_requests(struct output_management *om,
        const struct output_management_request *requests, size_t count, char *reason, size_t reason_size) {
    struct om_config config = {.om = om};
    wl_list_init(&config.changes);
    bool ok = true;
    for (size_t i = 0; i < count && ok; i++) {
        const struct output_management_request *request = &requests[i];
        struct om_output *output = find_output_by_name(om, request->name);
        if (!output) {
            fail_reason(reason, reason_size, "There is no display named %s", request->name);
            ok = false;
            break;
        }
        struct om_change *change = calloc(1, sizeof(*change));
        if (!change) {
            fail_reason(reason, reason_size, "Out of memory");
            ok = false;
            break;
        }
        change->serial = output->serial;
        change->has_enable = request->has_enable;
        change->enable = request->enable;
        change->has_mode = request->has_mode;
        change->custom_mode = request->custom_mode;
        change->mode_width = request->mode_width;
        change->mode_height = request->mode_height;
        change->mode_refresh = request->mode_refresh;
        change->has_transform = request->has_transform;
        change->transform = request->transform;
        change->has_position = request->has_position;
        change->x = request->x;
        change->y = request->y;
        change->has_scale = request->has_scale;
        change->scale = request->scale;
        change->has_vrr = request->has_vrr;
        change->vrr_policy = request->vrr_policy;
        change->has_priority = request->has_priority;
        change->priority = request->priority;
        wl_list_insert(config.changes.prev, &change->link);
    }
    if (ok) {
        ok = config_apply_changes(&config, reason, reason_size);
    }
    struct om_change *change, *next;
    wl_list_for_each_safe(change, next, &config.changes, link) {
        wl_list_remove(&change->link);
        free(change);
    }
    return ok;
}

size_t output_management_capture(struct output_management *om, struct output_management_request *requests, size_t max) {
    size_t count = 0;
    struct om_output *output;
    wl_list_for_each(output, &om->outputs, link) {
        if (count == max) break;
        struct om_snapshot snapshot;
        snapshot_take(output, &snapshot);
        struct output_management_request *request = &requests[count++];
        memset(request, 0, sizeof(*request));
        snprintf(request->name, sizeof(request->name), "%s", output->wlr->name);
        request->has_enable = true;
        request->enable = snapshot.enabled;
        if (snapshot.enabled) {
            request->has_mode = true;
            request->mode_width = snapshot.width;
            request->mode_height = snapshot.height;
            request->mode_refresh = snapshot.refresh;
            request->has_transform = true;
            request->transform = snapshot.transform;
            request->has_position = true;
            request->x = snapshot.x;
            request->y = snapshot.y;
            request->has_scale = true;
            request->scale = snapshot.scale;
            request->has_vrr = true;
            request->vrr_policy = snapshot.vrr_policy;
        }
        request->has_priority = true;
        request->priority = (uint32_t)snapshot.priority;
    }
    return count;
}
