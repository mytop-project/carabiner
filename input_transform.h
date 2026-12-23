#pragma once

#include <stdbool.h>
#include <stddef.h>

// Touchscreen and pen points follow the screen, as in KWin
// (kwin/src/backends/libinput/connection.cpp, devicePointToGlobalPosition and
// applyScreenToDevice). Pure functions, no compositor state.

// A touch or pen point arrives in the panel's own orientation, 0..1 on both
// axes. Turns it into the same spot in the output's logical orientation, which
// is what is on screen after the output is rotated. `transform` is a
// wl_output_transform value. Flipped transforms mirror the result as well.
void input_transform_point(int transform, double x, double y, double *out_x, double *out_y);

struct input_output_candidate {
    bool enabled;
    bool internal;             // the built-in panel (eDP, LVDS, DSI)
    int phys_width_mm;         // as the output reports it, in its own orientation; 0 when unknown
    int phys_height_mm;
};

// Picks the output for a touchscreen that udev did not tie to an output.
// A display whose physical size matches the touchscreen's (within 10 %) wins,
// the built-in panel first on a tie. Otherwise a touchscreen that is not on
// USB or Bluetooth goes to the only enabled built-in panel. Returns the index
// of the chosen output, or -1 to keep spanning the whole layout.
int input_touch_output_pick(const struct input_output_candidate *outputs, size_t count,
    bool device_external, bool has_size, double width_mm, double height_mm);
