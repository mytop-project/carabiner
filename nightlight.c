#include "nightlight.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static int clamp_kelvin(long value) {
    if (value < NIGHTLIGHT_MIN_K) return NIGHTLIGHT_MIN_K;
    if (value > NIGHTLIGHT_MAX_K) return NIGHTLIGHT_MAX_K;
    return (int)value;
}

void nightlight_parse_config(const char *text, struct nightlight_config *config) {
    *config = (struct nightlight_config){.active = false, .mode = NIGHTLIGHT_DARK_LIGHT,
        .day_k = NIGHTLIGHT_NEUTRAL_K, .night_k = 4500};
    if (!text) {
        return;
    }
    bool in_group = false;
    const char *line = text;
    while (*line) {
        const char *end = strchr(line, '\n');
        size_t length = end ? (size_t)(end - line) : strlen(line);
        char buffer[160];
        if (length >= sizeof(buffer)) {
            length = sizeof(buffer) - 1;
        }
        memcpy(buffer, line, length);
        buffer[length] = '\0';
        line = end ? end + 1 : line + strlen(line);
        if (buffer[0] == '[') {
            in_group = !strcmp(buffer, "[NightColor]");
            continue;
        }
        if (!in_group) {
            continue;
        }
        char *equals = strchr(buffer, '=');
        if (!equals) {
            continue;
        }
        *equals = '\0';
        const char *key = buffer, *value = equals + 1;
        if (!strcmp(key, "Active")) {
            config->active = !strcmp(value, "true");
        } else if (!strcmp(key, "Mode")) {
            config->mode = atoi(value) == 0 ? NIGHTLIGHT_CONSTANT : NIGHTLIGHT_DARK_LIGHT;
        } else if (!strcmp(key, "DayTemperature")) {
            config->day_k = clamp_kelvin(atol(value));
        } else if (!strcmp(key, "NightTemperature")) {
            config->night_k = clamp_kelvin(atol(value));
        }
    }
}

static int interpolate(int from_k, int to_k, int64_t start, int64_t end, int64_t now) {
    if (end <= start || now >= end) return to_k;
    if (now <= start) return from_k;
    const double progress = (double)(now - start) / (double)(end - start);
    return (int)lround(from_k + (to_k - from_k) * progress);
}

int nightlight_temperature(const struct nightlight_config *config, const struct nightlight_schedule *schedule,
        int64_t now_ms, int64_t local_ms_of_day, bool *daylight) {
    bool day = false;
    int kelvin = config->night_k;
    if (!config->active) {
        if (daylight) *daylight = true;
        return NIGHTLIGHT_NEUTRAL_K;
    }
    if (config->mode == NIGHTLIGHT_CONSTANT) {
        if (daylight) *daylight = false;
        return config->night_k;
    }
    if (schedule && schedule->count > 0) {
        // Before the first morning and after the last evening it is night.
        for (size_t i = 0; i < schedule->count; i++) {
            const struct nightlight_day *d = &schedule->days[i];
            if (now_ms >= d->morning_start && now_ms < d->evening_end) {
                if (now_ms < d->morning_end) {
                    kelvin = interpolate(config->night_k, config->day_k, d->morning_start, d->morning_end, now_ms);
                } else if (now_ms < d->evening_start) {
                    kelvin = config->day_k;
                } else {
                    kelvin = interpolate(config->day_k, config->night_k, d->evening_start, d->evening_end, now_ms);
                }
                day = now_ms >= d->morning_end && now_ms < d->evening_start;
                if (daylight) *daylight = day;
                return kelvin;
            }
        }
    } else {
        // No schedule yet: night from 20:00 to 07:00, with half-hour transitions.
        const int64_t hour = 3600000, half = hour / 2;
        const int64_t morning_start = 6 * hour + half, morning_end = 7 * hour;
        const int64_t evening_start = 19 * hour + half, evening_end = 20 * hour;
        const int64_t t = local_ms_of_day;
        if (t >= morning_end && t < evening_start) {
            kelvin = config->day_k;
            day = true;
        } else if (t >= morning_start && t < morning_end) {
            kelvin = interpolate(config->night_k, config->day_k, morning_start, morning_end, t);
        } else if (t >= evening_start && t < evening_end) {
            kelvin = interpolate(config->day_k, config->night_k, evening_start, evening_end, t);
        }
        if (daylight) *daylight = day;
        return kelvin;
    }
    if (daylight) *daylight = false;
    return config->night_k;
}

static double clamp255(double v) {
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

// Tanner Helland's blackbody approximation, then normalised so that
// 6500 K is the identity.
static void raw_white_point(int kelvin, double rgb[3]) {
    const double t = kelvin / 100.0;
    rgb[0] = t <= 66 ? 255 : clamp255(329.698727446 * pow(t - 60, -0.1332047592));
    rgb[1] = t <= 66 ? clamp255(99.4708025861 * log(t) - 161.1195681661)
                     : clamp255(288.1221695283 * pow(t - 60, -0.0755148492));
    rgb[2] = t >= 66 ? 255 : t <= 19 ? 0 : clamp255(138.5177312231 * log(t - 10) - 305.0447927307);
}

void nightlight_white_point(int kelvin, float rgb[3]) {
    double neutral[3], target[3];
    raw_white_point(NIGHTLIGHT_NEUTRAL_K, neutral);
    raw_white_point(kelvin < NIGHTLIGHT_MIN_K ? NIGHTLIGHT_MIN_K : kelvin > NIGHTLIGHT_MAX_K ? NIGHTLIGHT_MAX_K : kelvin, target);
    for (int i = 0; i < 3; i++) {
        double value = neutral[i] > 0 ? target[i] / neutral[i] : 1.0;
        rgb[i] = (float)(value > 1.0 ? 1.0 : value < 0.0 ? 0.0 : value);
    }
}

void nightlight_fill_ramp(uint16_t *red, uint16_t *green, uint16_t *blue, size_t size, const float rgb[3]) {
    for (size_t i = 0; i < size; i++) {
        const double base = size > 1 ? (double)i / (double)(size - 1) : 1.0;
        red[i] = (uint16_t)lround(base * rgb[0] * 65535.0);
        green[i] = (uint16_t)lround(base * rgb[1] * 65535.0);
        blue[i] = (uint16_t)lround(base * rgb[2] * 65535.0);
    }
}
