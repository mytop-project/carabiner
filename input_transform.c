#include "input_transform.h"

#include <math.h>
#include <wayland-server-protocol.h>

void input_transform_point(int transform, double x, double y, double *out_x, double *out_y) {
    double u = x, v = y;
    switch (transform & 3) {
    case WL_OUTPUT_TRANSFORM_90:
        u = 1.0 - y;
        v = x;
        break;
    case WL_OUTPUT_TRANSFORM_180:
        u = 1.0 - x;
        v = 1.0 - y;
        break;
    case WL_OUTPUT_TRANSFORM_270:
        u = y;
        v = 1.0 - x;
        break;
    default:
        break;
    }
    // The flipped transforms (4 to 7) mirror horizontally before rotating,
    // so undoing them mirrors the logical result.
    if (transform & WL_OUTPUT_TRANSFORM_FLIPPED) {
        u = 1.0 - u;
    }
    *out_x = u;
    *out_y = v;
}

static bool size_matches(double device, int output) {
    return output > 0 && fabs(device - output) <= 0.10 * output;
}

int input_touch_output_pick(const struct input_output_candidate *outputs, size_t count,
        bool device_external, bool has_size, double width_mm, double height_mm) {
    int match = -1;
    if (has_size && width_mm > 0 && height_mm > 0) {
        for (size_t i = 0; i < count; i++) {
            const struct input_output_candidate *output = &outputs[i];
            if (!output->enabled) continue;
            const bool same = size_matches(width_mm, output->phys_width_mm)
                && size_matches(height_mm, output->phys_height_mm);
            const bool swapped = size_matches(width_mm, output->phys_height_mm)
                && size_matches(height_mm, output->phys_width_mm);
            if (!same && !swapped) continue;
            if (match < 0 || (output->internal && !outputs[match].internal)) match = (int)i;
        }
        if (match >= 0) return match;
    }
    if (device_external) return -1;
    for (size_t i = 0; i < count; i++) {
        if (!outputs[i].enabled || !outputs[i].internal) continue;
        if (match >= 0) return -1; // more than one built-in panel: no guess
        match = (int)i;
    }
    return match;
}
