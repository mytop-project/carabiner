#include "auto_rotate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-server-protocol.h>

bool auto_rotate_parse(const char *orientation, int *transform) {
    if (!orientation) {
        return false;
    }
    // The proxy reports orientation relative to the panel, as KWin assumes.
    if (!strcmp(orientation, "normal")) {
        *transform = WL_OUTPUT_TRANSFORM_NORMAL;
    } else if (!strcmp(orientation, "bottom-up")) {
        *transform = WL_OUTPUT_TRANSFORM_180;
    } else if (!strcmp(orientation, "left-up")) {
        *transform = WL_OUTPUT_TRANSFORM_90;
    } else if (!strcmp(orientation, "right-up")) {
        *transform = WL_OUTPUT_TRANSFORM_270;
    } else {
        return false;
    }
    return true;
}

bool auto_rotate_policy_wants(unsigned policy, bool tablet_mode) {
    return policy == AUTO_ROTATE_POLICY_ALWAYS || (policy == AUTO_ROTATE_POLICY_IN_TABLET_MODE && tablet_mode);
}

#if defined(MYTOP_HAVE_LOGIND)

#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <wlr/util/log.h>

#define PROXY_SERVICE "net.hadess.SensorProxy"
#define PROXY_PATH "/net/hadess/SensorProxy"
#define PROXY_INTERFACE "net.hadess.SensorProxy"

struct auto_rotate {
    struct auto_rotate_callbacks callbacks;
    sd_bus *bus;
    sd_event *event;
    struct wl_event_source *source;
    sd_bus_slot *match;
    char *service;
    bool wanted, claimed, has_accelerometer;
    bool valid;
    int transform;
};

static void read_orientation(struct auto_rotate *auto_rotate) {
    char *value = NULL;
    int transform = 0;
    if (sd_bus_get_property_string(auto_rotate->bus, auto_rotate->service, PROXY_PATH, PROXY_INTERFACE,
            "AccelerometerOrientation", NULL, &value) < 0) {
        return;
    }
    const bool valid = auto_rotate_parse(value, &transform);
    free(value);
    if (!valid) {
        // Face up, face down or undefined: keep the rotation we already have.
        return;
    }
    if (auto_rotate->valid && transform == auto_rotate->transform) {
        return;
    }
    auto_rotate->valid = true;
    auto_rotate->transform = transform;
    if (auto_rotate->callbacks.changed) {
        auto_rotate->callbacks.changed(auto_rotate->callbacks.data, true, transform);
    }
}

static int properties_changed(sd_bus_message *message, void *userdata, sd_bus_error *error) {
    (void)error;
    struct auto_rotate *auto_rotate = userdata;
    (void)message;
    // Both HasAccelerometer and AccelerometerOrientation matter; re-read them.
    int has = 0;
    if (sd_bus_get_property_trivial(auto_rotate->bus, auto_rotate->service, PROXY_PATH, PROXY_INTERFACE,
            "HasAccelerometer", NULL, 'b', &has) >= 0) {
        auto_rotate->has_accelerometer = has;
    }
    if (auto_rotate->claimed) {
        read_orientation(auto_rotate);
    }
    return 0;
}

static int bus_ready(int fd, uint32_t mask, void *data) {
    (void)fd;
    (void)mask;
    struct auto_rotate *auto_rotate = data;
    while (sd_event_run(auto_rotate->event, 0) > 0) {
    }
    return 0;
}

struct auto_rotate *auto_rotate_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        const char *service, const struct auto_rotate_callbacks *callbacks) {
    struct auto_rotate *auto_rotate = calloc(1, sizeof(*auto_rotate));
    if (!auto_rotate) {
        return NULL;
    }
    auto_rotate->bus = sd_bus_ref(sd_bus_handle);
    auto_rotate->service = strdup(service ? service : PROXY_SERVICE);
    if (callbacks) {
        auto_rotate->callbacks = *callbacks;
    }
    int has = 0;
    bool ok = auto_rotate->service
        && sd_event_new(&auto_rotate->event) >= 0
        && sd_bus_attach_event(auto_rotate->bus, auto_rotate->event, 0) >= 0
        && sd_bus_get_property_trivial(auto_rotate->bus, auto_rotate->service, PROXY_PATH, PROXY_INTERFACE,
            "HasAccelerometer", NULL, 'b', &has) >= 0;
    auto_rotate->has_accelerometer = has;
    if (ok) {
        char match[256];
        snprintf(match, sizeof(match),
            "type='signal',sender='%s',path='%s',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged'",
            auto_rotate->service, PROXY_PATH);
        ok = sd_bus_add_match(auto_rotate->bus, &auto_rotate->match, match, properties_changed, auto_rotate) >= 0;
    }
    if (ok) {
        auto_rotate->source = wl_event_loop_add_fd(loop, sd_event_get_fd(auto_rotate->event), WL_EVENT_READABLE,
            bus_ready, auto_rotate);
        ok = auto_rotate->source != NULL;
    }
    if (!ok) {
        auto_rotate_destroy(auto_rotate);
        return NULL;
    }
    bus_ready(-1, 0, auto_rotate);
    return auto_rotate;
}

struct auto_rotate *auto_rotate_create(struct wl_event_loop *loop, const struct auto_rotate_callbacks *callbacks) {
    sd_bus *bus = NULL;
    if (sd_bus_open_system(&bus) < 0) {
        return NULL;
    }
    struct auto_rotate *auto_rotate = auto_rotate_create_on_bus(loop, bus, PROXY_SERVICE, callbacks);
    sd_bus_unref(bus);
    if (!auto_rotate) {
        wlr_log(WLR_INFO, "No accelerometer service (iio-sensor-proxy): automatic rotation is off");
    }
    return auto_rotate;
}

void auto_rotate_destroy(struct auto_rotate *auto_rotate) {
    if (!auto_rotate) {
        return;
    }
    if (auto_rotate->source) {
        wl_event_source_remove(auto_rotate->source);
    }
    if (auto_rotate->claimed && auto_rotate->bus) {
        sd_bus_call_method(auto_rotate->bus, auto_rotate->service, PROXY_PATH, PROXY_INTERFACE,
            "ReleaseAccelerometer", NULL, NULL, NULL);
    }
    sd_bus_slot_unref(auto_rotate->match);
    if (auto_rotate->bus) {
        sd_bus_detach_event(auto_rotate->bus);
        sd_bus_flush_close_unref(auto_rotate->bus);
    }
    sd_event_unref(auto_rotate->event);
    free(auto_rotate->service);
    free(auto_rotate);
}

void auto_rotate_set_wanted(struct auto_rotate *auto_rotate, bool wanted) {
    if (!auto_rotate || auto_rotate->wanted == wanted) {
        return;
    }
    auto_rotate->wanted = wanted;
    if (wanted && !auto_rotate->claimed) {
        if (sd_bus_call_method(auto_rotate->bus, auto_rotate->service, PROXY_PATH, PROXY_INTERFACE,
                "ClaimAccelerometer", NULL, NULL, NULL) >= 0) {
            auto_rotate->claimed = true;
            read_orientation(auto_rotate);
        } else {
            wlr_log(WLR_ERROR, "Could not claim the accelerometer");
        }
    } else if (!wanted && auto_rotate->claimed) {
        sd_bus_call_method(auto_rotate->bus, auto_rotate->service, PROXY_PATH, PROXY_INTERFACE,
            "ReleaseAccelerometer", NULL, NULL, NULL);
        auto_rotate->claimed = false;
        auto_rotate->valid = false;
    }
}

bool auto_rotate_has_accelerometer(const struct auto_rotate *auto_rotate) {
    return auto_rotate && auto_rotate->has_accelerometer;
}

#else

struct auto_rotate *auto_rotate_create(struct wl_event_loop *loop, const struct auto_rotate_callbacks *callbacks) {
    (void)loop;
    (void)callbacks;
    return NULL;
}
struct auto_rotate *auto_rotate_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
        const char *service, const struct auto_rotate_callbacks *callbacks) {
    (void)loop; (void)sd_bus_handle; (void)service; (void)callbacks;
    return NULL;
}
void auto_rotate_destroy(struct auto_rotate *auto_rotate) { (void)auto_rotate; }
void auto_rotate_set_wanted(struct auto_rotate *auto_rotate, bool wanted) { (void)auto_rotate; (void)wanted; }
bool auto_rotate_has_accelerometer(const struct auto_rotate *auto_rotate) { (void)auto_rotate; return false; }

#endif
