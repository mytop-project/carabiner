#pragma once

#include <stdbool.h>
#include <wayland-server-core.h>

// Accelerometer orientation from iio-sensor-proxy (net.hadess.SensorProxy on
// the system bus), for rotating the built-in panel in tablet mode the way KWin
// does. Carabiner claims the accelerometer only while rotation is wanted, so
// the sensor is not polled the rest of the time.

// Orientation names as the proxy reports them. Returns false for anything else
// (including "undefined", face up and face down, which keep the current rotation).
// `transform` receives a wl_output_transform value as an int.
bool auto_rotate_parse(const char *orientation, int *transform);

// When a display rotates by itself, as KWin's per-output policy says
// (kde_output_device_v2 auto_rotate_policy values).
enum {
    AUTO_ROTATE_POLICY_NEVER = 0,
    AUTO_ROTATE_POLICY_IN_TABLET_MODE = 1,
    AUTO_ROTATE_POLICY_ALWAYS = 2,
};
bool auto_rotate_policy_wants(unsigned policy, bool tablet_mode);

struct auto_rotate_callbacks {
    void *data;
    // The sensor reading changed; `valid` is false when there is no usable reading.
    void (*changed)(void *data, bool valid, int transform);
};

struct auto_rotate;

// NULL without libsystemd, a system bus, or an accelerometer service.
struct auto_rotate *auto_rotate_create(struct wl_event_loop *loop, const struct auto_rotate_callbacks *callbacks);
// The same on a bus the caller holds (for tests); `service` is the bus name to talk to.
struct auto_rotate *auto_rotate_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
    const char *service, const struct auto_rotate_callbacks *callbacks);
void auto_rotate_destroy(struct auto_rotate *auto_rotate);
// Claims or releases the accelerometer. Readings arrive only while claimed.
void auto_rotate_set_wanted(struct auto_rotate *auto_rotate, bool wanted);
bool auto_rotate_has_accelerometer(const struct auto_rotate *auto_rotate);
