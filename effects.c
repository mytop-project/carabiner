// SPDX-License-Identifier: GPL-3.0-only
#include "effects.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "kconfig_file.h"

static const struct {
    const char *name;
    bool enabled_by_default;
} effect_table[EFFECT_COUNT] = {
    [EFFECT_SCALE] = {"scale", true},
    [EFFECT_SQUASH] = {"squash", true},
    [EFFECT_MAXIMIZE] = {"maximize", true},
    [EFFECT_SLIDE] = {"slide", true},
    [EFFECT_FADE] = {"fade", false},
    [EFFECT_DIMINACTIVE] = {"diminactive", false},
    [EFFECT_FADINGPOPUPS] = {"fadingpopups", true},
    [EFFECT_BLUR] = {"blur", true},
    [EFFECT_CONTRAST] = {"contrast", true},
    [EFFECT_ZOOM] = {"zoom", true},
    [EFFECT_MAGNIFIER] = {"magnifier", false},
    [EFFECT_INVERT] = {"invert", false},
    [EFFECT_COLORBLINDNESS] = {"colorblindnesscorrection", false},
    [EFFECT_SHAKECURSOR] = {"shakecursor", true},
};

const char *effects_id_name(enum effect_id id) {
    return id < EFFECT_COUNT ? effect_table[id].name : NULL;
}

bool effects_id_from_name(const char *name, enum effect_id *id) {
    if (!name) return false;
    for (int i = 0; i < EFFECT_COUNT; i++) {
        if (strcmp(effect_table[i].name, name) == 0) {
            if (id) *id = (enum effect_id)i;
            return true;
        }
    }
    return false;
}

bool effects_enabled_by_default(enum effect_id id) {
    return id < EFFECT_COUNT && effect_table[id].enabled_by_default;
}

size_t effects_list(const char **names, size_t max) {
    size_t count = 0;
    for (int i = 0; i < EFFECT_COUNT && count < max; i++) {
        names[count++] = effect_table[i].name;
    }
    return count;
}

static double clamp01(double t) {
    if (!(t > 0.0)) return 0.0;   // also catches NaN
    if (t > 1.0) return 1.0;
    return t;
}

double effects_ease(enum effects_curve curve, double t) {
    t = clamp01(t);
    switch (curve) {
    case EFFECTS_CURVE_IN_CUBIC:
        return t * t * t;
    case EFFECTS_CURVE_OUT_CUBIC: {
        const double u = t - 1.0;
        return u * u * u + 1.0;
    }
    case EFFECTS_CURVE_IN_OUT_CUBIC:
        if (t < 0.5) return 4.0 * t * t * t;
        else {
            const double u = 2.0 * t - 2.0;
            return 0.5 * u * u * u + 1.0;
        }
    case EFFECTS_CURVE_OUT_QUART: {
        const double u = t - 1.0;
        return -(u * u * u * u - 1.0);
    }
    case EFFECTS_CURVE_LINEAR:
    default:
        return t;
    }
}

double effects_lerp(double from, double to, double t) {
    return from + (to - from) * t;
}

struct effects_box effects_box_lerp(struct effects_box from, struct effects_box to, double t) {
    return (struct effects_box){
        effects_lerp(from.x, to.x, t),
        effects_lerp(from.y, to.y, t),
        effects_lerp(from.width, to.width, t),
        effects_lerp(from.height, to.height, t),
    };
}

struct effects_box effects_box_scaled(struct effects_box box, double scale) {
    const double width = box.width * scale, height = box.height * scale;
    return (struct effects_box){
        box.x + (box.width - width) / 2.0,
        box.y + (box.height - height) / 2.0,
        width,
        height,
    };
}

struct effects_box effects_squash_target(struct effects_box window, const struct effects_box *icon) {
    if (icon && icon->width > 0 && icon->height > 0) {
        return *icon;
    }
    return (struct effects_box){window.x + window.width / 2.0, window.y + window.height / 2.0, 0, 0};
}

void effects_config_defaults(struct effects_config *config) {
    memset(config, 0, sizeof(*config));
    for (int i = 0; i < EFFECT_COUNT; i++) {
        config->enabled[i] = effect_table[i].enabled_by_default;
    }
    config->duration_factor = 1.0;
    config->scale_duration_ms = 200;
    config->scale_in = 0.8;
    config->scale_out = 0.8;
    config->slide_hgap = 45;
    config->slide_vgap = 20;
    config->dim_strength = 25;
    config->dim_panels = false;
    config->dim_keep_above = false;
    config->dim_by_group = true;
    config->dim_fullscreen = true;
    config->zoom_factor = 1.2;
    config->zoom_tracking = 0;
    config->zoom_initial = 1.0;
    config->magnifier_width = 200;
    config->magnifier_height = 200;
    config->colorblind_mode = 0;
    config->colorblind_intensity = 1.0;
    config->shake_interval_ms = 1000;
    config->shake_sensitivity = 4.0;
    config->shake_magnification = 3.0;
    config->shake_over_magnification = 1.0;
    config->blur_strength = 15;
    config->blur_noise = 5;
    config->blur_saturation = 150;
}

static bool text_value(const char *text, const char *group, const char *key, char *out, size_t size) {
    return text && kconfig_text_value(text, group, key, out, size);
}

static void read_bool(const char *text, const char *group, const char *key, bool *value) {
    char word[32];
    if (!text_value(text, group, key, word, sizeof(word))) return;
    if (strcasecmp(word, "true") == 0 || strcmp(word, "1") == 0 || strcasecmp(word, "on") == 0
            || strcasecmp(word, "yes") == 0) {
        *value = true;
    } else if (strcasecmp(word, "false") == 0 || strcmp(word, "0") == 0 || strcasecmp(word, "off") == 0
            || strcasecmp(word, "no") == 0) {
        *value = false;
    }
}

static void read_double(const char *text, const char *group, const char *key, double *value,
        double min, double max) {
    char word[64];
    if (!text_value(text, group, key, word, sizeof(word))) return;
    char *end = NULL;
    const double parsed = strtod(word, &end);
    if (end == word || *end != '\0' || !isfinite(parsed)) return;
    *value = parsed < min ? min : parsed > max ? max : parsed;
}

static void read_uint(const char *text, const char *group, const char *key, uint32_t *value,
        uint32_t min, uint32_t max) {
    char word[32];
    if (!text_value(text, group, key, word, sizeof(word))) return;
    char *end = NULL;
    const long long parsed = strtoll(word, &end, 10);
    if (end == word || *end != '\0') return;
    *value = parsed < (long long)min ? min : parsed > (long long)max ? max : (uint32_t)parsed;
}

static void read_int(const char *text, const char *group, const char *key, int *value, int min, int max) {
    char word[32];
    if (!text_value(text, group, key, word, sizeof(word))) return;
    char *end = NULL;
    const long long parsed = strtoll(word, &end, 10);
    if (end == word || *end != '\0') return;
    *value = parsed < min ? min : parsed > max ? max : (int)parsed;
}

void effects_config_parse(struct effects_config *config, const char *kwinrc, const char *kdeglobals) {
    effects_config_defaults(config);
    for (int i = 0; i < EFFECT_COUNT; i++) {
        char key[64];
        snprintf(key, sizeof(key), "%sEnabled", effect_table[i].name);
        read_bool(kwinrc, "Plugins", key, &config->enabled[i]);
    }
    // KDE offers zoom and magnifier as alternatives; magnifier wins when both are on,
    // because turning it on is the explicit choice (zoom is on by default).
    if (config->enabled[EFFECT_MAGNIFIER]) {
        config->enabled[EFFECT_ZOOM] = false;
    }
    read_double(kdeglobals, "KDE", "AnimationDurationFactor", &config->duration_factor, 0.0, 20.0);

    uint32_t duration = config->scale_duration_ms;
    read_uint(kwinrc, "Effect-scale", "Duration", &duration, 0, 10000);
    // KWin's scale uses its default when Duration is 0.
    config->scale_duration_ms = duration ? duration : 200;
    read_double(kwinrc, "Effect-scale", "InScale", &config->scale_in, 0.0, 2.0);
    read_double(kwinrc, "Effect-scale", "OutScale", &config->scale_out, 0.0, 2.0);

    read_uint(kwinrc, "Effect-slide", "HorizontalGap", &config->slide_hgap, 0, 4000);
    read_uint(kwinrc, "Effect-slide", "VerticalGap", &config->slide_vgap, 0, 4000);

    read_int(kwinrc, "Effect-diminactive", "Strength", &config->dim_strength, 0, 100);
    read_bool(kwinrc, "Effect-diminactive", "DimPanels", &config->dim_panels);
    read_bool(kwinrc, "Effect-diminactive", "DimKeepAbove", &config->dim_keep_above);
    read_bool(kwinrc, "Effect-diminactive", "DimByGroup", &config->dim_by_group);
    read_bool(kwinrc, "Effect-diminactive", "DimFullScreen", &config->dim_fullscreen);

    read_double(kwinrc, "Effect-zoom", "ZoomFactor", &config->zoom_factor, 0.1, 100.0);
    read_uint(kwinrc, "Effect-zoom", "MouseTracking", &config->zoom_tracking, 0, 4);
    read_double(kwinrc, "Effect-zoom", "InitialZoom", &config->zoom_initial, 1.0, 100.0);
    read_uint(kwinrc, "Effect-magnifier", "Width", &config->magnifier_width, 1, 8192);
    read_uint(kwinrc, "Effect-magnifier", "Height", &config->magnifier_height, 1, 8192);

    read_uint(kwinrc, "Effect-colorblindnesscorrection", "Mode", &config->colorblind_mode, 0, 3);
    read_double(kwinrc, "Effect-colorblindnesscorrection", "Intensity", &config->colorblind_intensity, 0.0, 1.0);

    read_uint(kwinrc, "Effect-shakecursor", "TimeInterval", &config->shake_interval_ms, 1, 60000);
    read_double(kwinrc, "Effect-shakecursor", "Sensitivity", &config->shake_sensitivity, 0.1, 100.0);
    read_double(kwinrc, "Effect-shakecursor", "Magnification", &config->shake_magnification, 1.0, 20.0);
    read_double(kwinrc, "Effect-shakecursor", "OverMagnification", &config->shake_over_magnification, 0.0, 20.0);

    read_int(kwinrc, "Effect-blur", "BlurStrength", &config->blur_strength, 1, 15);
    read_int(kwinrc, "Effect-blur", "NoiseStrength", &config->blur_noise, 0, 14);
    read_int(kwinrc, "Effect-blur", "Saturation", &config->blur_saturation, 0, 300);
}

char *effects_config_text(const char *name) {
    char path[4096];
    if (!kconfig_config_path(name, path, sizeof(path))) return NULL;
    FILE *file = fopen(path, "re");
    if (!file) return NULL;
    const size_t limit = 256 * 1024;
    char *text = malloc(limit + 1);
    if (!text) {
        fclose(file);
        return NULL;
    }
    const size_t length = fread(text, 1, limit, file);
    const bool too_long = length == limit && fgetc(file) != EOF;
    fclose(file);
    if (too_long) {
        free(text);
        return NULL;
    }
    text[length] = '\0';
    return text;
}

void effects_config_load(struct effects_config *config) {
    char *kwinrc = effects_config_text("kwinrc");
    char *kdeglobals = effects_config_text("kdeglobals");
    effects_config_parse(config, kwinrc, kdeglobals);
    free(kwinrc);
    free(kdeglobals);
}

uint32_t effects_duration_ms(const struct effects_config *config, uint32_t base_ms) {
    const double factor = config->duration_factor;
    if (!(factor > 0.0)) return 0;
    const double ms = (double)base_ms * factor;
    return ms > 60000.0 ? 60000u : (uint32_t)lround(ms);
}

bool effects_animates(const struct effects_config *config, enum effect_id id) {
    return id < EFFECT_COUNT && config->enabled[id] && config->duration_factor > 0.0;
}

void effects_spring_init(struct effects_spring *spring, double stiffness, double damping_ratio) {
    memset(spring, 0, sizeof(*spring));
    spring->stiffness = stiffness;
    spring->damping = 2.0 * sqrt(stiffness) * damping_ratio;
    spring->epsilon = 1.0;
}

bool effects_spring_moving(const struct effects_spring *spring) {
    return fabs(spring->position - spring->anchor) > spring->epsilon || fabs(spring->velocity) > spring->epsilon;
}

struct spring_slope {
    double dp, dv;
};

static struct spring_slope spring_evaluate(const struct effects_spring *spring, double position, double velocity,
        double dt, struct spring_slope slope) {
    const double p = position + slope.dp * dt;
    const double v = velocity + slope.dv * dt;
    const double acceleration = (spring->anchor - p) * spring->stiffness - v * spring->damping;
    return (struct spring_slope){v, acceleration};
}

void effects_spring_advance(struct effects_spring *spring, double milliseconds) {
    if (!effects_spring_moving(spring)) return;
    if (!isfinite(spring->stiffness)) {
        spring->position = spring->anchor;
        spring->velocity = 0;
        return;
    }
    // KWin integrates in fixed 10 ms steps (timestep 1/100 s).
    const double step = 1.0 / 100.0;
    double remaining = milliseconds / 1000.0;
    while (remaining > 1e-9) {
        const double dt = remaining < step ? remaining : step;
        const struct spring_slope zero = {0, 0};
        const struct spring_slope k1 = spring_evaluate(spring, spring->position, spring->velocity, 0.0, zero);
        const struct spring_slope k2 = spring_evaluate(spring, spring->position, spring->velocity, 0.5 * dt, k1);
        const struct spring_slope k3 = spring_evaluate(spring, spring->position, spring->velocity, 0.5 * dt, k2);
        const struct spring_slope k4 = spring_evaluate(spring, spring->position, spring->velocity, dt, k3);
        spring->position += (k1.dp + 2 * k2.dp + 2 * k3.dp + k4.dp) / 6.0 * dt;
        spring->velocity += (k1.dv + 2 * k2.dv + 2 * k3.dv + k4.dv) / 6.0 * dt;
        remaining -= dt;
    }
    if (!effects_spring_moving(spring)) {
        spring->position = spring->anchor;
        spring->velocity = 0;
    }
}

double effects_timeline_raw(const struct effects_timeline *timeline, int64_t now_ms) {
    if (timeline->duration_ms == 0) return 1.0;
    const double elapsed = (double)(now_ms - timeline->start_ms);
    return clamp01(elapsed / (double)timeline->duration_ms);
}

double effects_timeline_value(const struct effects_timeline *timeline, int64_t now_ms) {
    const double raw = effects_timeline_raw(timeline, now_ms);
    return effects_ease(timeline->curve, timeline->reverse ? 1.0 - raw : raw);
}

bool effects_timeline_done(const struct effects_timeline *timeline, int64_t now_ms) {
    return effects_timeline_raw(timeline, now_ms) >= 1.0;
}

void effects_blur_params(int strength, struct effects_blur_params *params) {
    // {minOffset, maxOffset, expandSize} per downsample level, spread over 15 strength steps.
    static const struct {
        float min, max;
        int expand;
    } levels[4] = {{1.0f, 2.0f, 10}, {2.0f, 3.0f, 20}, {2.0f, 5.0f, 50}, {3.0f, 8.0f, 150}};
    const int steps = 15;
    if (strength < 1) strength = 1;
    if (strength > steps) strength = steps;
    float sum = 0;
    for (int i = 0; i < 4; i++) sum += levels[i].max - levels[i].min;
    int remaining = steps, index = 0;
    for (int i = 0; i < 4; i++) {
        int count = (int)ceil((levels[i].max - levels[i].min) / sum * steps);
        remaining -= count;
        if (remaining < 0) count += remaining;
        const float difference = levels[i].max - levels[i].min;
        for (int j = 1; j <= count; j++) {
            if (++index == strength) {
                params->iterations = i + 1;
                params->offset = levels[i].min + difference / (float)count * (float)j;
                params->expand = levels[i].expand;
                return;
            }
        }
    }
    params->iterations = 4;
    params->offset = 8.0f;
    params->expand = 150;
}

static void saturation_rows(double saturation, double m[9]) {
    const double weights[3] = {0.2126, 0.7152, 0.0722};
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            m[i * 3 + j] = (1.0 - saturation) * weights[j] + (i == j ? saturation : 0.0);
        }
    }
}

void effects_saturation_matrix(double saturation, float matrix[9]) {
    double m[9];
    saturation_rows(saturation, m);
    for (int i = 0; i < 9; i++) matrix[i] = (float)m[i];
}

void effects_contrast_matrix(double contrast, double intensity, double saturation, float matrix[9], float offset[3]) {
    // KWin applies contrast (c * rgb + (1 - c) / 2), then saturation, then intensity.
    double m[9];
    saturation_rows(saturation, m);
    const double shift = (1.0 - contrast) / 2.0;
    for (int i = 0; i < 3; i++) {
        double row_sum = 0;
        for (int j = 0; j < 3; j++) {
            row_sum += m[i * 3 + j];
            matrix[i * 3 + j] = (float)(intensity * contrast * m[i * 3 + j]);
        }
        offset[i] = (float)(intensity * shift * row_sum);
    }
}
