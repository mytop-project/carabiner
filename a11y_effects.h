// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// KWin's visual accessibility effects, the logic part (no wlroots, unit-tested):
// zoom (src/plugins/zoom), magnifier, invert (Ctrl+Meta+I), colour-blindness
// correction (src/plugins/colorblindnesscorrection) and the visual bell
// (kaccessrc [Bell]). a11y_render.c draws the result in one post-processing pass.

// Modifier bits, the same values as wlroots' WLR_MODIFIER_*.
enum {
    A11Y_MOD_SHIFT = 1 << 0,
    A11Y_MOD_CTRL = 1 << 2,
    A11Y_MOD_ALT = 1 << 3,
    A11Y_MOD_LOGO = 1 << 6,
};

enum a11y_action {
    A11Y_ACTION_NONE,
    A11Y_ACTION_ZOOM_IN,      // Meta+= and Meta++ (KStandardActions::zoomIn in KWin's zoom)
    A11Y_ACTION_ZOOM_OUT,     // Meta+-
    A11Y_ACTION_ZOOM_RESET,   // Meta+0
    A11Y_ACTION_INVERT,       // Ctrl+Meta+I
};

// KWin's default shortcut for this key, or NONE. `modifiers` uses the bits above; `keysym` is the
// key's unshifted symbol (Meta+Shift+= counts as Meta++).
enum a11y_action a11y_shortcut(uint32_t modifiers, uint32_t keysym);

// Zoom mouse-tracking modes, KWin's MouseTrackingType numbering.
enum a11y_tracking {
    A11Y_TRACK_PROPORTIONAL = 0,
    A11Y_TRACK_CENTERED = 1,
    A11Y_TRACK_PUSH = 2,
    A11Y_TRACK_DISABLED = 3,
    A11Y_TRACK_CENTERED_STRICT = 4,
};

struct a11y_settings {
    bool zoom;                // the zoom effect is loaded
    bool magnifier;           // the magnifier is loaded (zoom then draws a lens instead)
    bool colorblind;          // colour-blindness correction is loaded
    bool invert;              // the invert effect is loaded (its shortcut does nothing otherwise, as in KWin)
    double zoom_factor;       // [Effect-zoom] ZoomFactor
    uint32_t tracking;        // [Effect-zoom] MouseTracking
    uint32_t lens_width, lens_height;   // [Effect-magnifier] Width, Height
    uint32_t colorblind_mode; // 0 protanopia, 1 deuteranopia, 2 tritanopia, 3 monochrome
    double colorblind_intensity;
    double duration_factor;   // kdeglobals AnimationDurationFactor
    // kaccessrc [Bell]
    bool visible_bell;
    bool bell_invert;
    float bell_color[3];
    uint32_t bell_ms;
};

void a11y_settings_defaults(struct a11y_settings *settings);
// kaccessrc [Bell] VisibleBell, VisibleBellInvert, VisibleBellColor (r,g,b), VisibleBellPause (ms).
void a11y_settings_parse_bell(struct a11y_settings *settings, const char *kaccessrc);

struct a11y_point {
    double x, y;
};

struct a11y_rect {
    double x, y, width, height;
};

struct a11y_state {
    double zoom, target, source;
    int64_t anim_start_ms;
    uint32_t anim_ms;
    struct a11y_point prev;      // tracking anchor for Push and Disabled
    double prev_zoom;
    bool inverted;
    int64_t bell_until_ms;
};

void a11y_state_init(struct a11y_state *state, double initial_zoom);
// Runs a shortcut's action; `cursor` is the pointer in layout coordinates.
void a11y_apply(struct a11y_state *state, const struct a11y_settings *settings, enum a11y_action action,
    struct a11y_point cursor, int64_t now_ms);
// Moves the zoom animation on; true while it still runs.
bool a11y_update(struct a11y_state *state, const struct a11y_settings *settings, int64_t now_ms);
// Starts a visual bell flash when the bell is set to be visible; true when it flashed.
bool a11y_bell(struct a11y_state *state, const struct a11y_settings *settings, int64_t now_ms);

// The part of `output` (layout coordinates) that the zoom shows on it, for the pointer at
// `track` and the whole layout `screen`, following KWin's tracking maths. False when this
// output isn't zoomed (zoom 1, or the pointer is on another display: KWin's default zooms
// only the display with the pointer).
bool a11y_zoom_source(struct a11y_state *state, const struct a11y_settings *settings, struct a11y_rect output,
    struct a11y_rect screen, struct a11y_point track, struct a11y_rect *source);

// Colour-blindness correction as one linear-light RGB matrix (row-major), KDE's shader folded:
// rgb + intensity * correction(rgb - error(defect(LMS(rgb)))). Monochrome is KDE's saturation 0.
void a11y_colorblind_matrix(uint32_t mode, double intensity, float matrix[9]);

// wlr_box_transform for a point in a 1x1 space, wl_output transform numbering.
void a11y_point_transform(int transform, double x, double y, double *out_x, double *out_y);
int a11y_transform_invert(int transform);

// What the post-processing pass draws on one output this frame.
struct a11y_frame {
    bool active;              // anything at all to draw
    // Affine maps (row-major 2x3) between buffer texture coordinates and the output's
    // logical coordinates, both normalised to 0..1.
    float to_logical[6], to_buffer[6];
    bool zoom;
    float source[4];          // x, y, width, height in normalised logical coordinates
    bool lens;
    float lens_rect[4];       // the magnifier's lens, normalised logical
    float lens_zoom;
    float lens_frame[2];      // frame thickness, normalised x and y
    bool color;
    float matrix[9];
    bool invert;
    float tint[4];            // the bell's colour flash (alpha 0 for none)
    bool software_cursor;     // the pointer must be drawn into the frame (zoom and lens)
};

// Builds the frame for an output at `output` (layout box) with wl_output `transform`.
void a11y_build_frame(struct a11y_state *state, const struct a11y_settings *settings, struct a11y_rect output,
    struct a11y_rect screen, int transform, struct a11y_point cursor, int64_t now_ms, struct a11y_frame *frame);

// Output colour lookup tables (3D LUTs), as the displays code builds from an ICC profile.
// `rgb` holds size³ RGB triples, red fastest then green then blue: the entry for grid point
// (r, g, b) is rgb[3 * (r + size * (g + size * b))]. Values are 0..1 (clamped), input and output
// both being the encoded values the display receives.
#define A11Y_LUT_MIN_SIZE 2
#define A11Y_LUT_MAX_SIZE 64
bool a11y_lut_size_ok(uint32_t size);
// GLES 2 has no 3D textures, so the table goes up as one 2D RGBA8 image size*size wide and
// size high: the blue slices side by side, red across each slice, green down. Texel (x, y) is
// grid point (r = x % size, g = y, b = x / size). `out` holds size³ * 4 bytes.
void a11y_lut_pack(const float *rgb, uint32_t size, uint8_t *out);
