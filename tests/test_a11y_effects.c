// SPDX-License-Identifier: GPL-3.0-only
// Visual accessibility effects: KWin's zoom shortcuts and tracking maths, colour correction, bell, transforms.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "a11y_effects.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define NEAR(a, b) (fabs((double)(a) - (double)(b)) < 1e-4)

static void test_shortcuts(void) {
    CHECK(a11y_shortcut(A11Y_MOD_LOGO, XKB_KEY_equal) == A11Y_ACTION_ZOOM_IN);
    CHECK(a11y_shortcut(A11Y_MOD_LOGO | A11Y_MOD_SHIFT, XKB_KEY_plus) == A11Y_ACTION_ZOOM_IN);
    CHECK(a11y_shortcut(A11Y_MOD_LOGO | A11Y_MOD_SHIFT, XKB_KEY_equal) == A11Y_ACTION_ZOOM_IN);
    CHECK(a11y_shortcut(A11Y_MOD_LOGO, XKB_KEY_KP_Add) == A11Y_ACTION_ZOOM_IN);
    CHECK(a11y_shortcut(A11Y_MOD_LOGO, XKB_KEY_minus) == A11Y_ACTION_ZOOM_OUT);
    CHECK(a11y_shortcut(A11Y_MOD_LOGO, XKB_KEY_0) == A11Y_ACTION_ZOOM_RESET);
    CHECK(a11y_shortcut(A11Y_MOD_LOGO | A11Y_MOD_CTRL, XKB_KEY_i) == A11Y_ACTION_INVERT);
    CHECK(a11y_shortcut(A11Y_MOD_LOGO | A11Y_MOD_CTRL, XKB_KEY_I) == A11Y_ACTION_INVERT);
    CHECK(a11y_shortcut(0, XKB_KEY_equal) == A11Y_ACTION_NONE);
    CHECK(a11y_shortcut(A11Y_MOD_CTRL, XKB_KEY_minus) == A11Y_ACTION_NONE);
    CHECK(a11y_shortcut(A11Y_MOD_LOGO | A11Y_MOD_ALT, XKB_KEY_0) == A11Y_ACTION_NONE);
    CHECK(a11y_shortcut(A11Y_MOD_LOGO, XKB_KEY_i) == A11Y_ACTION_NONE);
}

static void test_bell(void) {
    struct a11y_settings s;
    a11y_settings_defaults(&s);
    CHECK(!s.visible_bell && s.bell_ms == 500 && NEAR(s.bell_color[0], 1.0));
    a11y_settings_parse_bell(&s, "[Bell]\nVisibleBell=true\nVisibleBellColor=0,128,255\nVisibleBellPause=250\n");
    CHECK(s.visible_bell && !s.bell_invert && s.bell_ms == 250);
    CHECK(NEAR(s.bell_color[1], 128.0 / 255.0) && NEAR(s.bell_color[2], 1.0));
    a11y_settings_parse_bell(&s, "[Bell]\nVisibleBellColor=999,0,0\nVisibleBellPause=junk\n");
    CHECK(NEAR(s.bell_color[1], 128.0 / 255.0) && s.bell_ms == 250);

    struct a11y_state state;
    a11y_state_init(&state, 1.0);
    CHECK(a11y_bell(&state, &s, 1000));
    struct a11y_frame frame;
    const struct a11y_rect out = {0, 0, 1000, 800};
    a11y_build_frame(&state, &s, out, out, 0, (struct a11y_point){10, 10}, 1100, &frame);
    CHECK(frame.active && frame.tint[3] > 0 && !frame.invert);
    a11y_build_frame(&state, &s, out, out, 0, (struct a11y_point){10, 10}, 1300, &frame);
    CHECK(!frame.active);
    s.bell_invert = true;
    a11y_bell(&state, &s, 2000);
    a11y_build_frame(&state, &s, out, out, 0, (struct a11y_point){10, 10}, 2100, &frame);
    CHECK(frame.active && frame.invert && frame.tint[3] == 0);
    s.visible_bell = false;
    CHECK(!a11y_bell(&state, &s, 3000));
}

static void test_zoom_steps(void) {
    struct a11y_settings s;
    a11y_settings_defaults(&s);
    struct a11y_state state;
    a11y_state_init(&state, 1.0);
    const struct a11y_point cursor = {500, 400};
    a11y_apply(&state, &s, A11Y_ACTION_ZOOM_IN, cursor, 0);
    CHECK(NEAR(state.target, 1.2));
    // KWin: 150 ms times the zoom factor for the whole step.
    CHECK(state.anim_ms == 180);
    CHECK(a11y_update(&state, &s, 90) && NEAR(state.zoom, 1.1));
    CHECK(!a11y_update(&state, &s, 200) && NEAR(state.zoom, 1.2));
    a11y_apply(&state, &s, A11Y_ACTION_ZOOM_IN, cursor, 300);
    CHECK(NEAR(state.target, 1.44));
    a11y_apply(&state, &s, A11Y_ACTION_ZOOM_OUT, cursor, 300);
    CHECK(NEAR(state.target, 1.2));
    a11y_apply(&state, &s, A11Y_ACTION_ZOOM_OUT, cursor, 300);
    CHECK(NEAR(state.target, 1.0));                   // snaps to 1
    a11y_apply(&state, &s, A11Y_ACTION_ZOOM_IN, cursor, 400);
    a11y_apply(&state, &s, A11Y_ACTION_ZOOM_RESET, cursor, 400);
    CHECK(NEAR(state.target, 1.0));
    for (int i = 0; i < 100; i++) a11y_apply(&state, &s, A11Y_ACTION_ZOOM_IN, cursor, 500);
    CHECK(state.target <= 100.0);
    s.duration_factor = 0;
    a11y_apply(&state, &s, A11Y_ACTION_ZOOM_RESET, cursor, 600);
    CHECK(NEAR(state.zoom, 1.0));                     // no animation at factor 0
    a11y_apply(&state, &s, A11Y_ACTION_INVERT, cursor, 600);
    CHECK(state.inverted);
    a11y_apply(&state, &s, A11Y_ACTION_INVERT, cursor, 600);
    CHECK(!state.inverted);
}

static void test_zoom_source(void) {
    struct a11y_settings s;
    a11y_settings_defaults(&s);
    struct a11y_state state;
    a11y_state_init(&state, 2.0);
    const struct a11y_rect screen = {0, 0, 1920, 1080};
    struct a11y_rect src;
    // Proportional: the pointer stays over the same content.
    const struct a11y_point p = {480, 270};
    CHECK(a11y_zoom_source(&state, &s, screen, screen, p, &src));
    CHECK(NEAR(src.width, 960) && NEAR(src.height, 540));
    CHECK(NEAR(src.x + (p.x - screen.x) / 2.0, p.x) && NEAR(src.y + (p.y - screen.y) / 2.0, p.y));
    // Corners map to corners.
    CHECK(a11y_zoom_source(&state, &s, screen, screen, (struct a11y_point){0, 0}, &src));
    CHECK(NEAR(src.x, 0) && NEAR(src.y, 0));
    CHECK(a11y_zoom_source(&state, &s, screen, screen, (struct a11y_point){1919.999, 1079.999}, &src));
    CHECK(fabs(src.x + src.width - 1920) < 0.01 && fabs(src.y + src.height - 1080) < 0.01);
    // Centered strict puts the pointer in the middle (clamped to this display's image).
    s.tracking = A11Y_TRACK_CENTERED_STRICT;
    CHECK(a11y_zoom_source(&state, &s, screen, screen, (struct a11y_point){960, 540}, &src));
    CHECK(NEAR(src.x + src.width / 2, 960) && NEAR(src.y + src.height / 2, 540));
    // Only the display with the pointer zooms.
    s.tracking = A11Y_TRACK_PROPORTIONAL;
    const struct a11y_rect left = {0, 0, 1920, 1080}, right = {1920, 0, 1280, 1024};
    const struct a11y_rect both = {0, 0, 3200, 1080};
    CHECK(!a11y_zoom_source(&state, &s, right, both, (struct a11y_point){100, 100}, &src));
    CHECK(a11y_zoom_source(&state, &s, right, both, (struct a11y_point){2000, 100}, &src));
    CHECK(src.x >= right.x && src.x + src.width <= right.x + right.width + 1e-6);
    CHECK(a11y_zoom_source(&state, &s, left, both, (struct a11y_point){100, 100}, &src));
    // No zoom, no source.
    a11y_state_init(&state, 1.0);
    CHECK(!a11y_zoom_source(&state, &s, screen, screen, p, &src));
    // Push: the view stays still until the pointer reaches the edge.
    a11y_state_init(&state, 2.0);
    s.tracking = A11Y_TRACK_PUSH;
    state.prev = (struct a11y_point){960, 540};
    state.prev_zoom = 2.0;
    CHECK(a11y_zoom_source(&state, &s, screen, screen, (struct a11y_point){1000, 560}, &src));
    const double x1 = src.x;
    CHECK(a11y_zoom_source(&state, &s, screen, screen, (struct a11y_point){1010, 560}, &src));
    CHECK(NEAR(src.x, x1));
    CHECK(a11y_zoom_source(&state, &s, screen, screen, (struct a11y_point){1900, 560}, &src));
    CHECK(src.x > x1);
}

static void apply3(const float m[9], const double in[3], double out[3]) {
    for (int i = 0; i < 3; i++) out[i] = m[i * 3] * in[0] + m[i * 3 + 1] * in[1] + m[i * 3 + 2] * in[2];
}

static void test_colorblind(void) {
    float m[9];
    for (uint32_t mode = 0; mode < 3; mode++) {
        a11y_colorblind_matrix(mode, 1.0, m);
        // Greys carry no colour error, so correction leaves them nearly alone.
        const double grey[3] = {0.5, 0.5, 0.5};
        double out[3];
        apply3(m, grey, out);
        CHECK(fabs(out[0] - 0.5) < 0.02 && fabs(out[1] - 0.5) < 0.02 && fabs(out[2] - 0.5) < 0.02);
        // Intensity 0 is the identity.
        a11y_colorblind_matrix(mode, 0.0, m);
        for (int i = 0; i < 9; i++) CHECK(NEAR(m[i], (i % 4) == 0 ? 1.0 : 0.0));
    }
    // Protanopia moves reds' error into green and blue; red never gains.
    a11y_colorblind_matrix(0, 1.0, m);
    const double red[3] = {1, 0, 0};
    double out[3];
    apply3(m, red, out);
    CHECK(NEAR(out[0], 1.0));
    CHECK(fabs(out[1]) > 0.01 || fabs(out[2]) > 0.01);
    // Monochrome: every channel the same luminance.
    a11y_colorblind_matrix(3, 1.0, m);
    apply3(m, red, out);
    CHECK(NEAR(out[0], 0.2126) && NEAR(out[1], 0.2126) && NEAR(out[2], 0.2126));
}

static void test_transforms(void) {
    for (int t = 0; t < 8; t++) {
        const double pts[3][2] = {{0.25, 0.75}, {0, 0}, {1, 0.5}};
        for (int i = 0; i < 3; i++) {
            double x, y, bx, by;
            a11y_point_transform(t, pts[i][0], pts[i][1], &x, &y);
            a11y_point_transform(a11y_transform_invert(t), x, y, &bx, &by);
            CHECK(NEAR(bx, pts[i][0]) && NEAR(by, pts[i][1]));
        }
    }
    double x, y;
    a11y_point_transform(1, 0, 0, &x, &y);   // wlr_box_transform, 90: (h - y - h_box, x)
    CHECK(NEAR(x, 1) && NEAR(y, 0));
    struct a11y_settings s;
    a11y_settings_defaults(&s);
    struct a11y_state state;
    a11y_state_init(&state, 1.0);
    struct a11y_frame frame;
    const struct a11y_rect out = {0, 0, 1000, 800};
    a11y_build_frame(&state, &s, out, out, 0, (struct a11y_point){1, 1}, 0, &frame);
    CHECK(!frame.active);
    const float identity[6] = {1, 0, 0, 0, 1, 0};
    for (int i = 0; i < 6; i++) CHECK(NEAR(frame.to_logical[i], identity[i]) && NEAR(frame.to_buffer[i], identity[i]));
    // Zoomed: the frame asks for a software pointer and a source rectangle.
    a11y_state_init(&state, 2.0);
    a11y_build_frame(&state, &s, out, out, 0, (struct a11y_point){500, 400}, 0, &frame);
    CHECK(frame.active && frame.zoom && frame.software_cursor);
    CHECK(NEAR(frame.source[2], 0.5) && NEAR(frame.source[3], 0.5));
    // Magnifier: a lens around the pointer instead.
    s.magnifier = true;
    a11y_build_frame(&state, &s, out, out, 0, (struct a11y_point){500, 400}, 0, &frame);
    CHECK(frame.active && frame.lens && !frame.zoom);
    CHECK(NEAR(frame.lens_rect[0], 0.4) && NEAR(frame.lens_rect[2], 0.2) && NEAR(frame.lens_zoom, 2.0));
}

static void test_lut(void) {
    CHECK(!a11y_lut_size_ok(1) && a11y_lut_size_ok(2) && a11y_lut_size_ok(64) && !a11y_lut_size_ok(65));
    // A 3-point table that maps (r, g, b) to (b, r, g) with a few out-of-range values.
    enum { N = 3 };
    float rgb[N * N * N * 3];
    for (int b = 0; b < N; b++) {
        for (int g = 0; g < N; g++) {
            for (int r = 0; r < N; r++) {
                float *e = rgb + 3 * (r + N * (g + N * b));
                e[0] = b / 2.0f;
                e[1] = r / 2.0f;
                e[2] = g / 2.0f;
            }
        }
    }
    rgb[0] = -1.0f;
    rgb[1] = 2.0f;
    uint8_t texels[N * N * N * 4];
    a11y_lut_pack(rgb, N, texels);
    for (int y = 0; y < N; y++) {
        for (int x = 0; x < N * N; x++) {
            const uint8_t *t = texels + 4 * (y * N * N + x);
            const int r = x % N, g = y, b = x / N;
            if (r == 0 && g == 0 && b == 0) {
                CHECK(t[0] == 0 && t[1] == 255);
                continue;
            }
            CHECK(t[0] == (uint8_t)(b * 255 / 2 + (b == 1)) && t[1] == (uint8_t)(r * 255 / 2 + (r == 1)));
            CHECK(t[2] == (uint8_t)(g * 255 / 2 + (g == 1)) && t[3] == 255);
        }
    }
}

int main(void) {
    test_shortcuts();
    test_bell();
    test_zoom_steps();
    test_zoom_source();
    test_colorblind();
    test_transforms();
    test_lut();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
