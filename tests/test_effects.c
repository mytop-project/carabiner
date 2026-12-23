// SPDX-License-Identifier: GPL-3.0-only
// Desktop effects logic: KDE's settings and defaults, KWin's easing curves, spring and geometry.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "effects.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define NEAR(a, b) (fabs((double)(a) - (double)(b)) < 1e-6)

static void test_names(void) {
    enum effect_id id;
    CHECK(strcmp(effects_id_name(EFFECT_SCALE), "scale") == 0);
    CHECK(strcmp(effects_id_name(EFFECT_COLORBLINDNESS), "colorblindnesscorrection") == 0);
    CHECK(effects_id_from_name("slide", &id) && id == EFFECT_SLIDE);
    CHECK(!effects_id_from_name("wobblywindows", &id));
    CHECK(!effects_id_from_name(NULL, &id));
    const char *names[EFFECT_COUNT + 4];
    CHECK(effects_list(names, EFFECT_COUNT + 4) == EFFECT_COUNT);
    CHECK(effects_list(names, 3) == 3);
}

static void test_defaults(void) {
    struct effects_config c;
    effects_config_defaults(&c);
    // KDE's EnabledByDefault.
    CHECK(c.enabled[EFFECT_SCALE] && c.enabled[EFFECT_SQUASH] && c.enabled[EFFECT_MAXIMIZE]);
    CHECK(c.enabled[EFFECT_SLIDE] && c.enabled[EFFECT_BLUR] && c.enabled[EFFECT_ZOOM]);
    CHECK(c.enabled[EFFECT_SHAKECURSOR]);
    CHECK(!c.enabled[EFFECT_FADE] && !c.enabled[EFFECT_DIMINACTIVE] && !c.enabled[EFFECT_MAGNIFIER]);
    CHECK(!c.enabled[EFFECT_INVERT] && !c.enabled[EFFECT_COLORBLINDNESS]);
    CHECK(NEAR(c.duration_factor, 1.0));
    CHECK(c.scale_duration_ms == 200 && NEAR(c.scale_in, 0.8) && NEAR(c.scale_out, 0.8));
    CHECK(c.slide_hgap == 45 && c.slide_vgap == 20);
    CHECK(c.dim_strength == 25 && c.dim_by_group && !c.dim_panels);
    CHECK(NEAR(c.zoom_factor, 1.2) && c.zoom_tracking == 0);
    CHECK(c.magnifier_width == 200 && c.magnifier_height == 200);
    CHECK(c.shake_interval_ms == 1000 && NEAR(c.shake_sensitivity, 4.0) && NEAR(c.shake_magnification, 3.0));
    CHECK(c.blur_strength == 15 && c.blur_noise == 5 && c.blur_saturation == 150);
}

static void test_parse(void) {
    struct effects_config c;
    const char *kwinrc =
        "[Plugins]\n"
        "slideEnabled=false\n"
        "diminactiveEnabled=true\n"
        "magnifierEnabled=true\n"
        "colorblindnesscorrectionEnabled=true\n"
        "\n"
        "[Effect-scale]\nDuration=0\nInScale=0.5\n"
        "[Effect-slide]\nHorizontalGap=10\n"
        "[Effect-diminactive]\nStrength=60\nDimPanels=true\n"
        "[Effect-zoom]\nZoomFactor=2\nMouseTracking=9\n"
        "[Effect-colorblindnesscorrection]\nMode=2\nIntensity=0.5\n"
        "[Effect-shakecursor]\nSensitivity=junk\nMagnification=5\n"
        "[Effect-blur]\nBlurStrength=40\n";
    const char *kdeglobals = "[KDE]\nAnimationDurationFactor=0.5\n";
    effects_config_parse(&c, kwinrc, kdeglobals);
    CHECK(!c.enabled[EFFECT_SLIDE]);
    CHECK(c.enabled[EFFECT_DIMINACTIVE]);
    CHECK(c.enabled[EFFECT_MAGNIFIER] && !c.enabled[EFFECT_ZOOM]);   // the two are alternatives
    CHECK(c.enabled[EFFECT_COLORBLINDNESS]);
    CHECK(c.enabled[EFFECT_SCALE]);                                  // untouched keys keep defaults
    CHECK(c.scale_duration_ms == 200);                               // 0 means KWin's default
    CHECK(NEAR(c.scale_in, 0.5) && NEAR(c.scale_out, 0.8));
    CHECK(c.slide_hgap == 10);
    CHECK(c.dim_strength == 60 && c.dim_panels);
    CHECK(NEAR(c.zoom_factor, 2.0) && c.zoom_tracking == 4);         // clamped to the known modes
    CHECK(c.colorblind_mode == 2 && NEAR(c.colorblind_intensity, 0.5));
    CHECK(NEAR(c.shake_sensitivity, 4.0) && NEAR(c.shake_magnification, 5.0));
    CHECK(c.blur_strength == 15);                                    // clamped to KDE's slider
    CHECK(NEAR(c.duration_factor, 0.5));
    CHECK(effects_duration_ms(&c, 250) == 125);

    effects_config_parse(&c, NULL, "[KDE]\nAnimationDurationFactor=0\n");
    CHECK(effects_duration_ms(&c, 250) == 0);
    CHECK(!effects_animates(&c, EFFECT_SCALE));
    effects_config_parse(&c, NULL, NULL);
    CHECK(effects_animates(&c, EFFECT_SCALE) && !effects_animates(&c, EFFECT_FADE));
}

static void test_curves(void) {
    const enum effects_curve curves[] = {EFFECTS_CURVE_LINEAR, EFFECTS_CURVE_IN_CUBIC, EFFECTS_CURVE_OUT_CUBIC,
        EFFECTS_CURVE_IN_OUT_CUBIC, EFFECTS_CURVE_OUT_QUART};
    for (size_t i = 0; i < sizeof(curves) / sizeof(curves[0]); i++) {
        CHECK(NEAR(effects_ease(curves[i], 0.0), 0.0));
        CHECK(NEAR(effects_ease(curves[i], 1.0), 1.0));
        CHECK(NEAR(effects_ease(curves[i], -3.0), 0.0));
        CHECK(NEAR(effects_ease(curves[i], 7.0), 1.0));
        CHECK(NEAR(effects_ease(curves[i], NAN), 0.0));
        // Monotonic.
        double previous = 0.0;
        for (int step = 1; step <= 100; step++) {
            const double value = effects_ease(curves[i], step / 100.0);
            CHECK(value + 1e-12 >= previous);
            previous = value;
        }
    }
    CHECK(NEAR(effects_ease(EFFECTS_CURVE_IN_CUBIC, 0.5), 0.125));
    CHECK(NEAR(effects_ease(EFFECTS_CURVE_OUT_CUBIC, 0.5), 0.875));
    CHECK(NEAR(effects_ease(EFFECTS_CURVE_IN_OUT_CUBIC, 0.5), 0.5));
    CHECK(NEAR(effects_ease(EFFECTS_CURVE_OUT_QUART, 0.5), 0.9375));
}

static void test_geometry(void) {
    const struct effects_box box = {100, 200, 400, 300};
    const struct effects_box half = effects_box_scaled(box, 0.5);
    CHECK(NEAR(half.x, 200) && NEAR(half.y, 275) && NEAR(half.width, 200) && NEAR(half.height, 150));
    const struct effects_box mid = effects_box_lerp(box, half, 0.5);
    CHECK(NEAR(mid.x, 150) && NEAR(mid.width, 300));
    const struct effects_box centre = effects_squash_target(box, NULL);
    CHECK(NEAR(centre.x, 300) && NEAR(centre.y, 350) && NEAR(centre.width, 0) && NEAR(centre.height, 0));
    const struct effects_box icon = {10, 1000, 32, 32};
    const struct effects_box into_icon = effects_squash_target(box, &icon);
    CHECK(NEAR(into_icon.x, 10) && NEAR(into_icon.width, 32));
    const struct effects_box empty_icon = {10, 1000, 0, 32};
    CHECK(NEAR(effects_squash_target(box, &empty_icon).x, 300));
}

static void test_spring(void) {
    struct effects_spring spring;
    effects_spring_init(&spring, 300.0, 1.1);
    spring.position = 1965;   // one 1920 px desktop plus the 45 px gap
    spring.anchor = 0;
    CHECK(effects_spring_moving(&spring));
    double previous = spring.position;
    int frames = 0;
    bool overshot = false;
    while (effects_spring_moving(&spring) && frames < 1000) {
        effects_spring_advance(&spring, 8.0);
        if (spring.position < -1.0) overshot = true;
        CHECK(spring.position <= previous + 1e-9);   // overdamped: always closing in
        previous = spring.position;
        frames++;
    }
    CHECK(!overshot);
    CHECK(!effects_spring_moving(&spring) && NEAR(spring.position, 0.0));
    // KWin's slide settles in roughly half a second at the default speed.
    CHECK(frames * 8 > 200 && frames * 8 < 1500);

    // Faster animation factor: stiffer spring, shorter slide.
    struct effects_spring fast;
    effects_spring_init(&fast, 300.0 / 0.25, 1.1);
    fast.position = 1965;
    int fast_frames = 0;
    while (effects_spring_moving(&fast) && fast_frames < 1000) {
        effects_spring_advance(&fast, 8.0);
        fast_frames++;
    }
    CHECK(fast_frames < frames);

    struct effects_spring instant;
    effects_spring_init(&instant, INFINITY, 1.1);
    instant.position = 500;
    effects_spring_advance(&instant, 8.0);
    CHECK(NEAR(instant.position, 0.0) && !effects_spring_moving(&instant));
}

static void test_timeline(void) {
    struct effects_timeline timeline = {.start_ms = 1000, .duration_ms = 200, .curve = EFFECTS_CURVE_LINEAR};
    CHECK(NEAR(effects_timeline_raw(&timeline, 1000), 0.0));
    CHECK(NEAR(effects_timeline_raw(&timeline, 1100), 0.5));
    CHECK(NEAR(effects_timeline_raw(&timeline, 900), 0.0));
    CHECK(!effects_timeline_done(&timeline, 1199));
    CHECK(effects_timeline_done(&timeline, 1200));
    timeline.reverse = true;
    CHECK(NEAR(effects_timeline_value(&timeline, 1050), 0.75));
    timeline.duration_ms = 0;
    CHECK(effects_timeline_done(&timeline, 0));
}

static void test_blur(void) {
    struct effects_blur_params p;
    effects_blur_params(1, &p);
    CHECK(p.iterations == 1 && NEAR(p.offset, 1.5) && p.expand == 10);
    effects_blur_params(2, &p);
    CHECK(p.iterations == 1 && NEAR(p.offset, 2.0));
    effects_blur_params(3, &p);
    CHECK(p.iterations == 2 && NEAR(p.offset, 2.5) && p.expand == 20);
    effects_blur_params(5, &p);
    CHECK(p.iterations == 3 && fabs(p.offset - 2.6) < 1e-5 && p.expand == 50);
    effects_blur_params(15, &p);   // KDE's default
    CHECK(p.iterations == 4 && NEAR(p.offset, 8.0) && p.expand == 150);
    effects_blur_params(99, &p);
    CHECK(p.iterations == 4);
    effects_blur_params(10, &p);
    CHECK(p.iterations == 4 && fabs(p.offset - (3.0 + 5.0 / 6.0)) < 1e-5);

    float m[9], o[3];
    effects_saturation_matrix(1.0, m);
    for (int i = 0; i < 9; i++) CHECK(NEAR(m[i], (i % 4) == 0 ? 1.0 : 0.0));
    effects_saturation_matrix(0.0, m);
    CHECK(NEAR(m[0], 0.2126) && NEAR(m[3], 0.2126) && NEAR(m[1], 0.7152));
    effects_contrast_matrix(1.0, 1.0, 1.0, m, o);
    for (int i = 0; i < 9; i++) CHECK(NEAR(m[i], (i % 4) == 0 ? 1.0 : 0.0));
    CHECK(NEAR(o[0], 0) && NEAR(o[1], 0) && NEAR(o[2], 0));
    // Lower contrast pulls towards mid grey; mid grey stays.
    effects_contrast_matrix(0.5, 1.0, 1.0, m, o);
    CHECK(NEAR(m[0] * 0.5 + o[0], 0.5) && NEAR(m[0] * 1.0 + o[0], 0.75));
    effects_contrast_matrix(1.0, 0.5, 1.0, m, o);
    CHECK(NEAR(m[0], 0.5) && NEAR(o[0], 0));
}

int main(void) {
    test_names();
    test_defaults();
    test_parse();
    test_curves();
    test_geometry();
    test_spring();
    test_timeline();
    test_blur();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
