// Night Light: kwinrc parsing, temperature over a day, and gamma ramps.

#include <math.h>
#include <stdio.h>

#include "nightlight.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

int main(void) {
    struct nightlight_config config;
    nightlight_parse_config(NULL, &config);
    CHECK(!config.active && config.mode == NIGHTLIGHT_DARK_LIGHT && config.day_k == 6500 && config.night_k == 4500);

    nightlight_parse_config("[General]\nActive=true\n[NightColor]\nActive=true\nMode=0\nNightTemperature=3800\n"
        "DayTemperature=99999\n[Other]\nActive=false\n", &config);
    CHECK(config.active && config.mode == NIGHTLIGHT_CONSTANT && config.night_k == 3800 && config.day_k == 10000);

    bool daylight;
    CHECK(nightlight_temperature(&config, NULL, 0, 0, &daylight) == 3800 && !daylight);
    config.active = false;
    CHECK(nightlight_temperature(&config, NULL, 0, 0, &daylight) == 6500 && daylight);

    // A schedule: morning 06:00-07:00, evening 19:00-20:00 (milliseconds, arbitrary day).
    config = (struct nightlight_config){.active = true, .mode = NIGHTLIGHT_DARK_LIGHT, .day_k = 6500, .night_k = 4500};
    const int64_t h = 3600000, base = 1000 * h;
    struct nightlight_schedule schedule = {.count = 1, .days = {{
        .noon = base + 12 * h, .morning_start = base + 6 * h, .morning_end = base + 7 * h,
        .evening_start = base + 19 * h, .evening_end = base + 20 * h}}};
    CHECK(nightlight_temperature(&config, &schedule, base + 12 * h, 0, &daylight) == 6500 && daylight);
    CHECK(nightlight_temperature(&config, &schedule, base + 3 * h, 0, &daylight) == 4500 && !daylight);
    CHECK(nightlight_temperature(&config, &schedule, base + 22 * h, 0, &daylight) == 4500 && !daylight);
    CHECK(nightlight_temperature(&config, &schedule, base + 6 * h + h / 2, 0, &daylight) == 5500);
    CHECK(nightlight_temperature(&config, &schedule, base + 19 * h + h / 2, 0, &daylight) == 5500 && !daylight);

    // Without a schedule the local clock decides.
    CHECK(nightlight_temperature(&config, NULL, 0, 12 * h, &daylight) == 6500 && daylight);
    CHECK(nightlight_temperature(&config, NULL, 0, 23 * h, &daylight) == 4500 && !daylight);

    // The neutral point does nothing; warmer points drop blue first.
    float neutral[3], warm[3], candle[3];
    nightlight_white_point(6500, neutral);
    nightlight_white_point(4500, warm);
    nightlight_white_point(1900, candle);
    CHECK(fabsf(neutral[0] - 1) < 0.001f && fabsf(neutral[1] - 1) < 0.001f && fabsf(neutral[2] - 1) < 0.001f);
    CHECK(warm[0] >= warm[1] && warm[1] > warm[2] && warm[2] < 1.0f);
    CHECK(candle[2] < warm[2] && candle[1] < warm[1]);

    uint16_t r[4], g[4], b[4];
    nightlight_fill_ramp(r, g, b, 4, warm);
    CHECK(r[0] == 0 && g[0] == 0 && b[0] == 0 && r[3] > g[3] && g[3] > b[3] && r[1] < r[2]);
    return failures ? 1 : 0;
}
