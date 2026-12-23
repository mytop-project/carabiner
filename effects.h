// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Desktop effects: the logic that doesn't need wlroots, so it can be unit-tested.
// Which effects are on, their settings as KDE stores them, KWin's easing curves
// and spring, and the geometry maths the animations use. Followed from KWin's
// sources (src/plugins/<effect>/, src/effect/springmotion.cpp).
//
// Settings are read from the same files and keys as KDE, so KDE's Desktop
// Effects and Animation settings pages work unchanged:
//   kwinrc [Plugins] <id>Enabled          on/off, KDE's EnabledByDefault otherwise
//   kwinrc [Effect-<id>] <Key>             each effect's .kcfg keys and defaults
//   kdeglobals [KDE] AnimationDurationFactor   KWin's animationTime() factor

enum effect_id {
    EFFECT_SCALE,               // window open/close
    EFFECT_SQUASH,              // minimise/restore
    EFFECT_MAXIMIZE,            // maximise, tile, untile
    EFFECT_SLIDE,               // desktop switch
    EFFECT_FADE,                // KDE's older open/close fade (off by default)
    EFFECT_DIMINACTIVE,         // dim inactive windows (off by default)
    EFFECT_FADINGPOPUPS,
    EFFECT_BLUR,
    EFFECT_CONTRAST,
    EFFECT_ZOOM,
    EFFECT_MAGNIFIER,
    EFFECT_INVERT,
    EFFECT_COLORBLINDNESS,
    EFFECT_SHAKECURSOR,
    EFFECT_COUNT,
};

// KWin's plug-in id ("scale", "colorblindnesscorrection", ...).
const char *effects_id_name(enum effect_id id);
bool effects_id_from_name(const char *name, enum effect_id *id);
// KDE's EnabledByDefault from the effect's metadata.json.
bool effects_enabled_by_default(enum effect_id id);

enum effects_curve {
    EFFECTS_CURVE_LINEAR,
    EFFECTS_CURVE_IN_CUBIC,
    EFFECTS_CURVE_OUT_CUBIC,
    EFFECTS_CURVE_IN_OUT_CUBIC,
    EFFECTS_CURVE_OUT_QUART,
};

// QEasingCurve's value at progress t (clamped to 0..1).
double effects_ease(enum effects_curve curve, double t);
double effects_lerp(double from, double to, double t);

struct effects_box {
    double x, y, width, height;
};

struct effects_box effects_box_lerp(struct effects_box from, struct effects_box to, double t);
// `box` scaled by `scale` around its centre (KWin's Effect.Scale).
struct effects_box effects_box_scaled(struct effects_box box, double scale);
// KDE squash's target: the icon box, or the window's centre with no size when there is no icon.
struct effects_box effects_squash_target(struct effects_box window, const struct effects_box *icon);

struct effects_config {
    bool enabled[EFFECT_COUNT];
    double duration_factor;          // kdeglobals AnimationDurationFactor, 0 means no animations
    // scale
    uint32_t scale_duration_ms;      // [Effect-scale] Duration, 200
    double scale_in, scale_out;      // InScale, OutScale: 0.8
    // slide
    uint32_t slide_hgap, slide_vgap; // HorizontalGap 45, VerticalGap 20
    // diminactive
    int dim_strength;                // Strength, percent, 25
    bool dim_panels, dim_keep_above, dim_by_group, dim_fullscreen;
    // zoom and magnifier
    double zoom_factor;              // ZoomFactor 1.2
    uint32_t zoom_tracking;          // MouseTracking 0: proportional
    double zoom_initial;             // InitialZoom 1.0
    uint32_t magnifier_width, magnifier_height;   // 200 x 200
    // colour-blindness correction
    uint32_t colorblind_mode;        // Mode: 0 protanopia, 1 deuteranopia, 2 tritanopia, 3 monochrome
    double colorblind_intensity;     // Intensity 1.0
    // shake cursor
    uint32_t shake_interval_ms;      // TimeInterval 1000
    double shake_sensitivity;        // Sensitivity 4
    double shake_magnification;      // Magnification 3
    double shake_over_magnification; // OverMagnification 1
    // blur
    int blur_strength;               // BlurStrength 15 (1..15)
    int blur_noise;                  // NoiseStrength 5
    int blur_saturation;             // Saturation 150 (percent)
};

void effects_config_defaults(struct effects_config *config);
// Applies kwinrc and kdeglobals text (either may be NULL) on top of the defaults.
void effects_config_parse(struct effects_config *config, const char *kwinrc, const char *kdeglobals);
// Reads $XDG_CONFIG_HOME/kwinrc and kdeglobals.
void effects_config_load(struct effects_config *config);
// The text of $XDG_CONFIG_HOME/<name> (up to 256 KiB), newly allocated, or NULL.
char *effects_config_text(const char *name);

// KWin's animationTime(): `base_ms` times the duration factor.
uint32_t effects_duration_ms(const struct effects_config *config, uint32_t base_ms);
// True when the effect is on and animations aren't switched off.
bool effects_animates(const struct effects_config *config, enum effect_id id);

// KWin's SpringMotion (mass-spring-damper, RK4), as the slide effect uses it.
struct effects_spring {
    double stiffness, damping;
    double position, velocity, anchor;
    double epsilon;
};

// KWin slide: stiffness 300 / factor, damping ratio 1.1.
void effects_spring_init(struct effects_spring *spring, double stiffness, double damping_ratio);
void effects_spring_advance(struct effects_spring *spring, double milliseconds);
bool effects_spring_moving(const struct effects_spring *spring);

// Time-based animation progress.
struct effects_timeline {
    int64_t start_ms;
    uint32_t duration_ms;
    enum effects_curve curve;
    bool reverse;
};

// Raw progress 0..1 at `now_ms`; 1 when the duration is 0.
double effects_timeline_raw(const struct effects_timeline *timeline, int64_t now_ms);
// Eased progress, running backwards when reversed.
double effects_timeline_value(const struct effects_timeline *timeline, int64_t now_ms);
bool effects_timeline_done(const struct effects_timeline *timeline, int64_t now_ms);

// KWin blur's dual-Kawase settings for BlurStrength 1..15 (BlurEffect::initBlurStrengthValues):
// downsample iterations, sample offset, and how many pixels around the area to read.
struct effects_blur_params {
    int iterations;
    float offset;
    int expand;
};
void effects_blur_params(int strength, struct effects_blur_params *params);

// KWin's colour matrices as rgb' = matrix * rgb + offset (row-major): blur's saturation
// (colorTransformMatrix), and background contrast's contrast, intensity and saturation.
void effects_saturation_matrix(double saturation, float matrix[9]);
void effects_contrast_matrix(double contrast, double intensity, double saturation, float matrix[9], float offset[3]);

// Read-only list for org.kde.KWin.Effects (piece H answers its D-Bus calls from these).
size_t effects_list(const char **names, size_t max);
