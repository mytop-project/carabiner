// SPDX-License-Identifier: GPL-3.0-only
#include "a11y_effects.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "kconfig_file.h"

#define MAX_ZOOM 100.0
// KWin's magnifier and zoom draw the pointer inside the zoomed image; the lens gets a thin frame.
#define LENS_FRAME_PX 2.0

enum a11y_action a11y_shortcut(uint32_t modifiers, uint32_t keysym) {
    modifiers &= A11Y_MOD_SHIFT | A11Y_MOD_CTRL | A11Y_MOD_ALT | A11Y_MOD_LOGO;
    if (modifiers == A11Y_MOD_LOGO || modifiers == (A11Y_MOD_LOGO | A11Y_MOD_SHIFT)) {
        // Meta++ is Meta+Shift+= on most layouts; KWin binds both Meta++ and Meta+=.
        if (keysym == XKB_KEY_plus || keysym == XKB_KEY_KP_Add || keysym == XKB_KEY_equal) {
            return A11Y_ACTION_ZOOM_IN;
        }
    }
    if (modifiers == A11Y_MOD_LOGO) {
        switch (keysym) {
        case XKB_KEY_minus:
        case XKB_KEY_KP_Subtract: return A11Y_ACTION_ZOOM_OUT;
        case XKB_KEY_0: return A11Y_ACTION_ZOOM_RESET;
        default: break;
        }
    }
    if (modifiers == (A11Y_MOD_LOGO | A11Y_MOD_CTRL) && (keysym == XKB_KEY_i || keysym == XKB_KEY_I)) {
        return A11Y_ACTION_INVERT;
    }
    return A11Y_ACTION_NONE;
}

void a11y_settings_defaults(struct a11y_settings *settings) {
    memset(settings, 0, sizeof(*settings));
    settings->zoom = true;
    settings->zoom_factor = 1.2;
    settings->tracking = A11Y_TRACK_PROPORTIONAL;
    settings->lens_width = 200;
    settings->lens_height = 200;
    settings->colorblind_intensity = 1.0;
    settings->duration_factor = 1.0;
    settings->bell_color[0] = 1.0f;   // KDE's default visible bell colour is red
    settings->bell_ms = 500;
}

static bool parse_bool(const char *word, bool *value) {
    if (strcasecmp(word, "true") == 0 || strcmp(word, "1") == 0) {
        *value = true;
        return true;
    }
    if (strcasecmp(word, "false") == 0 || strcmp(word, "0") == 0) {
        *value = false;
        return true;
    }
    return false;
}

void a11y_settings_parse_bell(struct a11y_settings *settings, const char *kaccessrc) {
    if (!kaccessrc) return;
    char word[64];
    if (kconfig_text_value(kaccessrc, "Bell", "VisibleBell", word, sizeof(word))) {
        parse_bool(word, &settings->visible_bell);
    }
    if (kconfig_text_value(kaccessrc, "Bell", "VisibleBellInvert", word, sizeof(word))) {
        parse_bool(word, &settings->bell_invert);
    }
    if (kconfig_text_value(kaccessrc, "Bell", "VisibleBellColor", word, sizeof(word))) {
        int r, g, b;
        if (sscanf(word, "%d,%d,%d", &r, &g, &b) == 3 && r >= 0 && r <= 255 && g >= 0 && g <= 255
                && b >= 0 && b <= 255) {
            settings->bell_color[0] = (float)r / 255.0f;
            settings->bell_color[1] = (float)g / 255.0f;
            settings->bell_color[2] = (float)b / 255.0f;
        }
    }
    if (kconfig_text_value(kaccessrc, "Bell", "VisibleBellPause", word, sizeof(word))) {
        char *end = NULL;
        const long ms = strtol(word, &end, 10);
        if (end != word && *end == '\0' && ms > 0 && ms <= 10000) settings->bell_ms = (uint32_t)ms;
    }
}

void a11y_state_init(struct a11y_state *state, double initial_zoom) {
    memset(state, 0, sizeof(*state));
    if (!(initial_zoom >= 1.0)) initial_zoom = 1.0;
    if (initial_zoom > MAX_ZOOM) initial_zoom = MAX_ZOOM;
    state->zoom = state->target = state->source = initial_zoom;
    state->prev_zoom = initial_zoom;
}

static uint32_t zoom_anim_ms(const struct a11y_settings *settings) {
    // KWin: animationTime(150 ms * zoom factor) for the whole distance.
    if (!(settings->duration_factor > 0.0)) return 0;
    const double ms = 150.0 * settings->zoom_factor * settings->duration_factor;
    return ms > 10000.0 ? 10000u : (uint32_t)lround(ms);
}

static void set_target(struct a11y_state *state, const struct a11y_settings *settings, double target,
        int64_t now_ms) {
    if (target < 1.0) target = 1.0;
    if (target > MAX_ZOOM) target = MAX_ZOOM;
    state->source = state->zoom;
    state->target = target;
    state->anim_start_ms = now_ms;
    state->anim_ms = zoom_anim_ms(settings);
    if (state->anim_ms == 0) state->zoom = target;
}

void a11y_apply(struct a11y_state *state, const struct a11y_settings *settings, enum a11y_action action,
        struct a11y_point cursor, int64_t now_ms) {
    const double factor = settings->zoom_factor > 0.0 ? settings->zoom_factor : 1.2;
    switch (action) {
    case A11Y_ACTION_ZOOM_IN:
        set_target(state, settings, state->target * factor, now_ms);
        if (settings->tracking == A11Y_TRACK_DISABLED) state->prev = cursor;
        break;
    case A11Y_ACTION_ZOOM_OUT: {
        double target = state->target / factor;
        // KWin snaps back to 1 once it gets within 1 %.
        if ((factor > 1 && target < 1.01) || (factor < 1 && target > 0.99)) target = 1.0;
        set_target(state, settings, target, now_ms);
        if (settings->tracking == A11Y_TRACK_DISABLED) state->prev = cursor;
        break;
    }
    case A11Y_ACTION_ZOOM_RESET:
        set_target(state, settings, 1.0, now_ms);
        break;
    case A11Y_ACTION_INVERT:
        state->inverted = !state->inverted;
        break;
    case A11Y_ACTION_NONE:
    default:
        break;
    }
}

bool a11y_update(struct a11y_state *state, const struct a11y_settings *settings, int64_t now_ms) {
    (void)settings;
    if (state->zoom == state->target) return false;
    if (state->anim_ms == 0) {
        state->zoom = state->target;
        return false;
    }
    double t = (double)(now_ms - state->anim_start_ms) / (double)state->anim_ms;
    if (t >= 1.0 || t < 0.0) t = 1.0;
    state->zoom = state->source + (state->target - state->source) * t;
    if (t >= 1.0) {
        state->zoom = state->target;
        return false;
    }
    return true;
}

bool a11y_bell(struct a11y_state *state, const struct a11y_settings *settings, int64_t now_ms) {
    if (!settings->visible_bell) return false;
    state->bell_until_ms = now_ms + settings->bell_ms;
    return true;
}

static bool rect_contains(struct a11y_rect rect, struct a11y_point point) {
    return point.x >= rect.x && point.x < rect.x + rect.width && point.y >= rect.y && point.y < rect.y + rect.height;
}

static double clampd(double value, double min, double max) {
    if (value < min) return min;
    if (value > max) return max;
    return value;
}

bool a11y_zoom_source(struct a11y_state *state, const struct a11y_settings *settings, struct a11y_rect output,
        struct a11y_rect screen, struct a11y_point track, struct a11y_rect *source) {
    const double z = state->zoom;
    if (!(z > 1.0) || output.width <= 0 || output.height <= 0 || !rect_contains(output, track)) {
        return false;
    }
    // KWin works in coordinates of the whole virtual screen with its origin at 0,0.
    const double sw = screen.width, sh = screen.height;
    const struct a11y_point p = {track.x - screen.x, track.y - screen.y};
    double tx = 0, ty = 0;
    switch (settings->tracking) {
    case A11Y_TRACK_CENTERED:
        tx = fmin(0, fmax(sw - sw * z, sw / 2 - p.x * z));
        ty = fmin(0, fmax(sh - sh * z, sh / 2 - p.y * z));
        break;
    case A11Y_TRACK_CENTERED_STRICT:
        tx = sw / 2 - p.x * z;
        ty = sh / 2 - p.y * z;
        break;
    case A11Y_TRACK_DISABLED: {
        const struct a11y_point anchor = {state->prev.x - screen.x, state->prev.y - screen.y};
        tx = fmin(0, fmax(sw - sw * z, sw / 2 - anchor.x * z));
        ty = fmin(0, fmax(sh - sh * z, sh / 2 - anchor.y * z));
        break;
    }
    case A11Y_TRACK_PUSH: {
        // The view only moves when the pointer pushes against the edge of the display.
        struct a11y_point anchor = {state->prev.x - screen.x, state->prev.y - screen.y};
        if (state->prev_zoom != z && state->prev_zoom > 1.0 && z > 1.0) {
            // Zoom towards the pointer, keeping it at the same place on the screen.
            anchor.x = p.x + (anchor.x - p.x) * ((state->prev_zoom - 1.0) / (z - 1.0));
            anchor.y = p.y + (anchor.y - p.y) * ((state->prev_zoom - 1.0) / (z - 1.0));
        } else if (state->prev_zoom <= 1.0) {
            anchor = p;
        }
        const double threshold = 4;
        const double left = output.x - screen.x + threshold, right = output.x - screen.x + output.width - threshold;
        const double top = output.y - screen.y + threshold, bottom = output.y - screen.y + output.height - threshold;
        const double qx = p.x * z - anchor.x * (z - 1.0), qy = p.y * z - anchor.y * (z - 1.0);
        if (qx < left) anchor.x = (p.x * z - left) / (z - 1.0);
        else if (qx > right) anchor.x = (p.x * z - right) / (z - 1.0);
        if (qy < top) anchor.y = (p.y * z - top) / (z - 1.0);
        else if (qy > bottom) anchor.y = (p.y * z - bottom) / (z - 1.0);
        anchor.x = clampd(anchor.x, 0, sw);
        anchor.y = clampd(anchor.y, 0, sh);
        state->prev.x = anchor.x + screen.x;
        state->prev.y = anchor.y + screen.y;
        tx = -anchor.x * (z - 1.0);
        ty = -anchor.y * (z - 1.0);
        break;
    }
    case A11Y_TRACK_PROPORTIONAL:
    default:
        tx = -p.x * (z - 1.0);
        ty = -p.y * (z - 1.0);
        break;
    }
    state->prev_zoom = z;
    // A point d on the display shows the content at (d - translation) / zoom.
    struct a11y_rect rect = {
        (output.x - screen.x - tx) / z + screen.x,
        (output.y - screen.y - ty) / z + screen.y,
        output.width / z,
        output.height / z,
    };
    // Only this display's own image is available: keep the source inside it.
    rect.x = clampd(rect.x, output.x, output.x + output.width - rect.width);
    rect.y = clampd(rect.y, output.y, output.y + output.height - rect.height);
    *source = rect;
    return true;
}

static void mat3_mul(const double a[9], const double b[9], double out[9]) {
    double r[9];
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            r[i * 3 + j] = a[i * 3] * b[j] + a[i * 3 + 1] * b[3 + j] + a[i * 3 + 2] * b[6 + j];
        }
    }
    memcpy(out, r, sizeof(r));
}

void a11y_colorblind_matrix(uint32_t mode, double intensity, float matrix[9]) {
    intensity = clampd(intensity, 0.0, 1.0);
    double m[9];
    if (mode == 3) {
        // Monochrome: KDE's saturation 0, Rec. 709 luminance in linear light.
        const double lum[3] = {0.2126, 0.7152, 0.0722};
        for (int i = 0; i < 3; i++) {
            for (int j = 0; j < 3; j++) {
                m[i * 3 + j] = (1.0 - intensity) * (i == j ? 1.0 : 0.0) + intensity * lum[j];
            }
        }
    } else {
        // KDE's colorblindnesscorrection.frag, row-major here (GLSL's mat3 literals are column-major).
        static const double srgb_to_lms[9] = {
            17.8824, 43.5161, 4.11935,
            3.45565, 27.1554, 3.86714,
            0.0299566, 0.184309, 1.46709,
        };
        static const double error[9] = {
            0.0809444479, -0.130504409, 0.116721066,
            -0.0102485335, 0.0540193266, -0.113614708,
            -0.000365296938, -0.00412161469, 0.693511405,
        };
        static const double defects[3][9] = {
            // Protanopia (KDE's fallback)
            {0, 2.02344, -2.52581, 0, 1, 0, 0, 0, 1},
            // Deuteranopia
            {1, 0, 0, 0.494207, 0, 1.24827, 0, 0, 1},
            // Tritanopia
            {1, 0, 0, 0, 1, 0, -0.395913, 0.801109, 0},
        };
        static const double correction[9] = {
            0, 0, 0,
            0.7, 1, 0,
            0.7, 0, 1,
        };
        const double *defect = defects[mode < 3 ? mode : 0];
        double k[9];
        mat3_mul(defect, srgb_to_lms, k);
        mat3_mul(error, k, k);
        double diff[9];
        for (int i = 0; i < 9; i++) diff[i] = ((i % 4) == 0 ? 1.0 : 0.0) - k[i];
        double c[9];
        mat3_mul(correction, diff, c);
        for (int i = 0; i < 9; i++) m[i] = ((i % 4) == 0 ? 1.0 : 0.0) + intensity * c[i];
    }
    for (int i = 0; i < 9; i++) matrix[i] = (float)m[i];
}

void a11y_point_transform(int transform, double x, double y, double *out_x, double *out_y) {
    double rx = x, ry = y;
    switch (transform & 7) {
    case 1: rx = 1 - y; ry = x; break;          // 90
    case 2: rx = 1 - x; ry = 1 - y; break;      // 180
    case 3: rx = y; ry = 1 - x; break;          // 270
    case 4: rx = 1 - x; ry = y; break;          // flipped
    case 5: rx = y; ry = x; break;              // flipped 90
    case 6: rx = x; ry = 1 - y; break;          // flipped 180
    case 7: rx = 1 - y; ry = 1 - x; break;      // flipped 270
    default: break;
    }
    *out_x = rx;
    *out_y = ry;
}

int a11y_transform_invert(int transform) {
    transform &= 7;
    if (transform == 1) return 3;
    if (transform == 3) return 1;
    return transform;
}

static void affine_of(int transform, float out[6]) {
    double ox, oy, xx, xy, yx, yy;
    a11y_point_transform(transform, 0, 0, &ox, &oy);
    a11y_point_transform(transform, 1, 0, &xx, &xy);
    a11y_point_transform(transform, 0, 1, &yx, &yy);
    out[0] = (float)(xx - ox);
    out[1] = (float)(yx - ox);
    out[2] = (float)ox;
    out[3] = (float)(xy - oy);
    out[4] = (float)(yy - oy);
    out[5] = (float)oy;
}

void a11y_build_frame(struct a11y_state *state, const struct a11y_settings *settings, struct a11y_rect output,
        struct a11y_rect screen, int transform, struct a11y_point cursor, int64_t now_ms, struct a11y_frame *frame) {
    memset(frame, 0, sizeof(*frame));
    // Buffer texture coordinates go to logical coordinates by the output's transform; logical
    // to buffer by its inverse (wlroots transforms logical damage with the inverse).
    affine_of(transform, frame->to_logical);
    affine_of(a11y_transform_invert(transform), frame->to_buffer);
    if (output.width <= 0 || output.height <= 0) return;
    if (settings->magnifier) {
        if (state->zoom > 1.0 && rect_contains(output, cursor)) {
            frame->lens = true;
            frame->lens_rect[0] = (float)((cursor.x - output.x - settings->lens_width / 2.0) / output.width);
            frame->lens_rect[1] = (float)((cursor.y - output.y - settings->lens_height / 2.0) / output.height);
            frame->lens_rect[2] = (float)(settings->lens_width / output.width);
            frame->lens_rect[3] = (float)(settings->lens_height / output.height);
            frame->lens_zoom = (float)state->zoom;
            frame->lens_frame[0] = (float)(LENS_FRAME_PX / output.width);
            frame->lens_frame[1] = (float)(LENS_FRAME_PX / output.height);
        }
    } else if (settings->zoom) {
        struct a11y_rect source;
        if (a11y_zoom_source(state, settings, output, screen, cursor, &source)) {
            frame->zoom = true;
            frame->source[0] = (float)((source.x - output.x) / output.width);
            frame->source[1] = (float)((source.y - output.y) / output.height);
            frame->source[2] = (float)(source.width / output.width);
            frame->source[3] = (float)(source.height / output.height);
        }
    }
    frame->software_cursor = frame->zoom || frame->lens;
    if (settings->colorblind) {
        frame->color = true;
        a11y_colorblind_matrix(settings->colorblind_mode, settings->colorblind_intensity, frame->matrix);
    }
    const bool bell = now_ms < state->bell_until_ms;
    frame->invert = (settings->invert && state->inverted) != (bell && settings->bell_invert);
    if (bell && !settings->bell_invert) {
        frame->tint[0] = settings->bell_color[0];
        frame->tint[1] = settings->bell_color[1];
        frame->tint[2] = settings->bell_color[2];
        frame->tint[3] = 0.5f;
    }
    frame->active = frame->zoom || frame->lens || frame->color || frame->invert || frame->tint[3] > 0.0f;
}

bool a11y_lut_size_ok(uint32_t size) {
    return size >= A11Y_LUT_MIN_SIZE && size <= A11Y_LUT_MAX_SIZE;
}

static uint8_t lut_byte(float value) {
    if (!(value > 0.0f)) return 0;   // also NaN
    if (value >= 1.0f) return 255;
    return (uint8_t)lrintf(value * 255.0f);
}

void a11y_lut_pack(const float *rgb, uint32_t size, uint8_t *out) {
    const size_t width = (size_t)size * size;
    for (uint32_t b = 0; b < size; b++) {
        for (uint32_t g = 0; g < size; g++) {
            for (uint32_t r = 0; r < size; r++) {
                const float *in = rgb + 3 * (r + (size_t)size * (g + (size_t)size * b));
                uint8_t *texel = out + 4 * ((size_t)g * width + (size_t)b * size + r);
                texel[0] = lut_byte(in[0]);
                texel[1] = lut_byte(in[1]);
                texel[2] = lut_byte(in[2]);
                texel[3] = 255;
            }
        }
    }
}
