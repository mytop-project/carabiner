// Touch points follow the output's rotation the way KWin turns them, and an
// unnamed touchscreen is tied to the right display.

#include <math.h>
#include <stdio.h>
#include <wayland-server-protocol.h>

#include "input_transform.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static bool near(double a, double b) {
    return fabs(a - b) < 1e-9;
}

static void check_point(int transform, double x, double y, double want_x, double want_y) {
    double u = -1, v = -1;
    input_transform_point(transform, x, y, &u, &v);
    if (!near(u, want_x) || !near(v, want_y)) {
        fprintf(stderr, "transform %d (%g, %g): got (%g, %g), want (%g, %g)\n", transform, x, y, u, v,
            want_x, want_y);
        failures++;
    }
}

int main(void) {
    // A point near the panel's top-left corner, in the panel's own orientation.
    check_point(WL_OUTPUT_TRANSFORM_NORMAL, 0.1, 0.2, 0.1, 0.2);
    // Same formulas as KWin: Rotate90 (H - y, x), Rotate180 (W - x, H - y), Rotate270 (y, W - x).
    check_point(WL_OUTPUT_TRANSFORM_90, 0.1, 0.2, 0.8, 0.1);
    check_point(WL_OUTPUT_TRANSFORM_180, 0.1, 0.2, 0.9, 0.8);
    check_point(WL_OUTPUT_TRANSFORM_270, 0.1, 0.2, 0.2, 0.9);
    check_point(WL_OUTPUT_TRANSFORM_FLIPPED, 0.1, 0.2, 0.9, 0.2);
    check_point(WL_OUTPUT_TRANSFORM_FLIPPED_90, 0.1, 0.2, 0.2, 0.1);
    check_point(WL_OUTPUT_TRANSFORM_FLIPPED_180, 0.1, 0.2, 0.1, 0.8);
    check_point(WL_OUTPUT_TRANSFORM_FLIPPED_270, 0.1, 0.2, 0.8, 0.9);
    // Every transform keeps the centre and keeps corners on corners.
    for (int t = 0; t < 8; t++) {
        check_point(t, 0.5, 0.5, 0.5, 0.5);
        double u, v;
        input_transform_point(t, 1.0, 0.0, &u, &v);
        CHECK((near(u, 0) || near(u, 1)) && (near(v, 0) || near(v, 1)));
    }
    // Turning by 90 four times gets back where it started.
    double u = 0.3, v = 0.7;
    for (int i = 0; i < 4; i++) input_transform_point(WL_OUTPUT_TRANSFORM_90, u, v, &u, &v);
    CHECK(near(u, 0.3) && near(v, 0.7));

    const struct input_output_candidate laptop_and_monitor[] = {
        {.enabled = true, .internal = false, .phys_width_mm = 600, .phys_height_mm = 340},
        {.enabled = true, .internal = true, .phys_width_mm = 294, .phys_height_mm = 165},
    };
    // A built-in touchscreen with no size goes to the built-in panel, not the monitor.
    CHECK(input_touch_output_pick(laptop_and_monitor, 2, false, false, 0, 0) == 1);
    // A size that matches the panel picks it, also when the device reports it turned.
    CHECK(input_touch_output_pick(laptop_and_monitor, 2, false, true, 290, 163) == 1);
    CHECK(input_touch_output_pick(laptop_and_monitor, 2, false, true, 163, 290) == 1);
    // A USB touch monitor whose size matches the monitor picks the monitor.
    CHECK(input_touch_output_pick(laptop_and_monitor, 2, true, true, 598, 336) == 0);
    // A USB touchscreen that matches nothing keeps spanning the layout.
    CHECK(input_touch_output_pick(laptop_and_monitor, 2, true, true, 200, 100) == -1);
    CHECK(input_touch_output_pick(laptop_and_monitor, 2, true, false, 0, 0) == -1);
    // A disabled panel is never picked.
    const struct input_output_candidate lid_closed[] = {
        {.enabled = true, .internal = false, .phys_width_mm = 600, .phys_height_mm = 340},
        {.enabled = false, .internal = true, .phys_width_mm = 294, .phys_height_mm = 165},
    };
    CHECK(input_touch_output_pick(lid_closed, 2, false, true, 294, 165) == -1);
    // Two built-in panels and no size: no guess.
    const struct input_output_candidate two_panels[] = {
        {.enabled = true, .internal = true, .phys_width_mm = 294, .phys_height_mm = 165},
        {.enabled = true, .internal = true, .phys_width_mm = 294, .phys_height_mm = 165},
    };
    CHECK(input_touch_output_pick(two_panels, 2, false, false, 0, 0) == -1);
    // On a size tie the built-in panel wins.
    CHECK(input_touch_output_pick(two_panels, 2, false, true, 294, 165) == 0);
    CHECK(input_touch_output_pick(NULL, 0, false, false, 0, 0) == -1);
    return failures ? 1 : 0;
}
