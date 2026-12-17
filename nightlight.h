#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Night Light: the screen colour temperature follows the time of day, as in
// KWin. This is the logic without the compositor or the bus: reading the
// `[NightColor]` group of kwinrc, the day and night schedule, the temperature
// for a moment in time, and the gamma ramp for a temperature.

#define NIGHTLIGHT_NEUTRAL_K 6500
#define NIGHTLIGHT_MIN_K 1000
#define NIGHTLIGHT_MAX_K 10000
#define NIGHTLIGHT_MAX_DAYS 8

enum nightlight_mode { NIGHTLIGHT_CONSTANT = 0, NIGHTLIGHT_DARK_LIGHT = 1 };

struct nightlight_config {
    bool active;
    enum nightlight_mode mode;
    int day_k, night_k;
};

// One day of the schedule, as Unix milliseconds (the org.kde.NightTime format).
struct nightlight_day {
    int64_t noon, morning_start, morning_end, evening_start, evening_end;
};

struct nightlight_schedule {
    size_t count;
    struct nightlight_day days[NIGHTLIGHT_MAX_DAYS];
};

// Defaults, then the values found in `text` (the contents of kwinrc).
void nightlight_parse_config(const char *text, struct nightlight_config *config);

// The temperature at `now_ms`. With no schedule, DarkLight mode uses fixed
// times of the local day: night from 20:00 to 07:00 (`local_ms_of_day` is the
// local time of day in milliseconds). `daylight` reports day or night time.
int nightlight_temperature(const struct nightlight_config *config, const struct nightlight_schedule *schedule,
    int64_t now_ms, int64_t local_ms_of_day, bool *daylight);

// Per-channel multipliers (0..1) for a temperature; 6500 K gives 1, 1, 1.
void nightlight_white_point(int kelvin, float rgb[3]);
// Fills three gamma ramps of `size` entries.
void nightlight_fill_ramp(uint16_t *red, uint16_t *green, uint16_t *blue, size_t size, const float rgb[3]);
