// Quick tiling as KWin does it: combining directions, the tile boxes, the next display, the shortcut and the
// drag zones (tracker #1017, piece E, K8).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tiling.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static bool box_is(struct tile_box box, int x, int y, int width, int height) {
    const bool equal = box.x == x && box.y == y && box.width == width && box.height == height;
    if (!equal) fprintf(stderr, "box %d,%d %dx%d, want %d,%d %dx%d\n", box.x, box.y, box.width, box.height,
        x, y, width, height);
    return equal;
}

static void test_combine(void) {
    // From a half, a crossing side makes the quarter; the opposite side goes straight to that half.
    CHECK(tiling_combine(TILE_TOP, TILE_LEFT) == (TILE_TOP | TILE_LEFT));
    CHECK(tiling_combine(TILE_BOTTOM, TILE_RIGHT) == (TILE_BOTTOM | TILE_RIGHT));
    CHECK(tiling_combine(TILE_RIGHT, TILE_LEFT) == TILE_RIGHT);
    CHECK(tiling_combine(TILE_LEFT, TILE_TOP) == (TILE_TOP | TILE_LEFT));
    CHECK(tiling_combine(TILE_BOTTOM, TILE_TOP) == TILE_BOTTOM);
    // The same side again changes nothing.
    CHECK(tiling_combine(TILE_LEFT, TILE_LEFT) == TILE_LEFT);
    // From a quarter, the opposite side drops that side and leaves the half; the same side stays.
    CHECK(tiling_combine(TILE_RIGHT, TILE_TOP | TILE_LEFT) == TILE_TOP);
    CHECK(tiling_combine(TILE_BOTTOM, TILE_TOP | TILE_LEFT) == TILE_LEFT);
    CHECK(tiling_combine(TILE_LEFT, TILE_TOP | TILE_LEFT) == (TILE_TOP | TILE_LEFT));
    // From nothing, the side itself.
    CHECK(tiling_combine(TILE_TOP, TILE_NONE) == TILE_TOP);
}

static void test_sanitize_and_names(void) {
    CHECK(tiling_sanitize(TILE_LEFT | TILE_RIGHT) == TILE_NONE);
    CHECK(tiling_sanitize(TILE_LEFT | TILE_RIGHT | TILE_TOP) == TILE_TOP);
    CHECK(tiling_sanitize(TILE_HORIZONTAL | TILE_VERTICAL) == TILE_NONE);
    CHECK(tiling_sanitize(1u << 4 | TILE_LEFT) == TILE_LEFT);
    CHECK(!strcmp(tiling_mode_name(TILE_BOTTOM | TILE_RIGHT), "bottom-right"));
    CHECK(!strcmp(tiling_mode_name(TILE_NONE), "none"));
}

static void test_geometry(void) {
    const struct tile_box area = {100, 30, 1921, 1051};
    struct tile_box box;
    CHECK(tiling_geometry(TILE_LEFT, area, &box) && box_is(box, 100, 30, 960, 1051));
    CHECK(tiling_geometry(TILE_RIGHT, area, &box) && box_is(box, 1060, 30, 961, 1051));
    CHECK(tiling_geometry(TILE_TOP, area, &box) && box_is(box, 100, 30, 1921, 525));
    CHECK(tiling_geometry(TILE_BOTTOM, area, &box) && box_is(box, 100, 555, 1921, 526));
    CHECK(tiling_geometry(TILE_TOP | TILE_LEFT, area, &box) && box_is(box, 100, 30, 960, 525));
    CHECK(tiling_geometry(TILE_BOTTOM | TILE_RIGHT, area, &box) && box_is(box, 1060, 555, 961, 526));
    CHECK(!tiling_geometry(TILE_NONE, area, &box));
    CHECK(!tiling_geometry(TILE_LEFT, (struct tile_box){0, 0, 0, 100}, &box));
}

static void test_next_display(void) {
    // Three side by side, a fourth below the middle one, a fifth far away on another row.
    const struct tile_box boxes[] = {
        {0, 0, 1920, 1080}, {1920, 0, 2560, 1440}, {4480, 0, 1920, 1080}, {1920, 1440, 1920, 1080},
        {9000, 5000, 800, 600},
    };
    const size_t n = sizeof(boxes) / sizeof(boxes[0]);
    CHECK(tiling_next_display(boxes, n, 0, TILING_EAST) == 1);
    CHECK(tiling_next_display(boxes, n, 1, TILING_EAST) == 2);
    CHECK(tiling_next_display(boxes, n, 2, TILING_EAST) == 2); // no wrap-around
    CHECK(tiling_next_display(boxes, n, 1, TILING_WEST) == 0);
    CHECK(tiling_next_display(boxes, n, 0, TILING_WEST) == 0);
    CHECK(tiling_next_display(boxes, n, 1, TILING_SOUTH) == 3);
    CHECK(tiling_next_display(boxes, n, 3, TILING_NORTH) == 1);
    CHECK(tiling_next_display(boxes, n, 0, TILING_SOUTH) == 0);
    CHECK(tiling_next_display(boxes, n, 7, TILING_SOUTH) == 7);
}

static struct tiling_shortcut_result press(uint32_t requested, uint32_t current, bool maximized, bool west,
        bool east) {
    const struct tiling_shortcut_input input = {
        .requested = requested, .current = current, .maximized = maximized,
        .has_display = {[TILING_WEST] = west, [TILING_EAST] = east},
    };
    return tiling_shortcut(&input);
}

static void test_shortcut(void) {
    // Floating: a new tile, remembering the floating box.
    struct tiling_shortcut_result r = press(TILE_LEFT, TILE_NONE, false, false, false);
    CHECK(r.mode == TILE_LEFT && r.remember_restore && !r.move_horizontal);
    // Left half, then Meta+Up: the top-left quarter, keeping the box remembered earlier.
    r = press(TILE_TOP, TILE_LEFT, false, false, false);
    CHECK(r.mode == (TILE_TOP | TILE_LEFT) && !r.remember_restore);
    // Left half, then Meta+Right: the right half.
    r = press(TILE_RIGHT, TILE_LEFT, false, false, false);
    CHECK(r.mode == TILE_RIGHT);
    // Left half, Meta+Left again, a display to the west: move there, as the right half.
    r = press(TILE_LEFT, TILE_LEFT, false, true, false);
    CHECK(r.mode == TILE_RIGHT && r.move_horizontal == -1 && !r.move_vertical);
    // No display that way: nothing changes.
    r = press(TILE_LEFT, TILE_LEFT, false, false, true);
    CHECK(r.mode == TILE_LEFT && !r.move_horizontal);
    // Top-left quarter, Meta+Left with a display to the west: its top-right quarter.
    r = press(TILE_LEFT, TILE_TOP | TILE_LEFT, false, true, false);
    CHECK(r.mode == (TILE_TOP | TILE_RIGHT) && r.move_horizontal == -1);
    // Maximized, Meta+Left: the left half, without overwriting the remembered floating box.
    r = press(TILE_LEFT, TILE_NONE, true, false, false);
    CHECK(r.mode == TILE_LEFT && !r.remember_restore);
    // A quarter shortcut sets its corner as asked.
    r = press(TILE_BOTTOM | TILE_RIGHT, TILE_LEFT, false, false, false);
    CHECK(r.mode == (TILE_BOTTOM | TILE_RIGHT));
    // Nothing asked: nothing to do.
    r = press(TILE_NONE, TILE_LEFT, false, false, false);
    CHECK(r.mode == TILE_NONE && !r.remember_restore);
}

static void test_drag_zone(void) {
    struct tiling_config config;
    tiling_config_defaults(&config);
    // A 1920x1080 display with a 44 px panel at the bottom.
    struct tiling_drag_input in = {
        .display = {0, 0, 1920, 1080}, .area = {0, 0, 1920, 1036}, .maximizable = true,
    };
    in.x = 10; in.y = 500;
    struct tiling_drag_zone z = tiling_drag_zone(&config, &in);
    CHECK(z.mode == TILE_LEFT && !z.maximize && !z.inner_border);
    in.y = 100; // inside the top quarter of the side
    z = tiling_drag_zone(&config, &in);
    CHECK(z.mode == (TILE_TOP | TILE_LEFT));
    in.x = 1905; in.y = 1000;
    z = tiling_drag_zone(&config, &in);
    CHECK(z.mode == (TILE_BOTTOM | TILE_RIGHT));
    in.x = 900; in.y = 3;
    z = tiling_drag_zone(&config, &in);
    CHECK(z.mode == TILE_NONE && z.maximize);
    in.maximizable = false;
    z = tiling_drag_zone(&config, &in);
    CHECK(!z.maximize);
    in.maximizable = true;
    in.x = 900; in.y = 500;
    z = tiling_drag_zone(&config, &in);
    CHECK(z.mode == TILE_NONE && !z.maximize);
    // Another display to the left: the left edge waits before tiling.
    in.display_left = true; in.x = 2; in.y = 500;
    z = tiling_drag_zone(&config, &in);
    CHECK(z.mode == TILE_LEFT && z.inner_border);
    // Outside the display: nothing.
    in.x = -5;
    z = tiling_drag_zone(&config, &in);
    CHECK(z.mode == TILE_NONE && !z.maximize);
    // Tiling switched off in kwinrc: the sides do nothing, the top still maximizes.
    tiling_config_from_kwinrc("[Windows]\nElectricBorderTiling=false\nElectricBorderCornerRatio=0.1\n", &config);
    CHECK(!config.electric_border_tiling && config.electric_border_maximize);
    CHECK(config.electric_border_corner_ratio > 0.099 && config.electric_border_corner_ratio < 0.101);
    in.display_left = false; in.x = 2; in.y = 500;
    z = tiling_drag_zone(&config, &in);
    CHECK(z.mode == TILE_NONE);
    in.x = 900; in.y = 1;
    z = tiling_drag_zone(&config, &in);
    CHECK(z.maximize);
}

static void test_config(void) {
    struct tiling_config config;
    tiling_config_from_kwinrc(NULL, &config);
    CHECK(config.electric_border_tiling && config.electric_border_maximize);
    CHECK(config.electric_border_corner_ratio == 0.25);
    tiling_config_from_kwinrc("[Windows]\nElectricBorderMaximize=off\nElectricBorderCornerRatio=0.9\n"
        "ElectricBorderTiling=maybe\n", &config);
    CHECK(!config.electric_border_maximize);
    CHECK(config.electric_border_tiling);            // unreadable keeps the default
    CHECK(config.electric_border_corner_ratio == 0.25); // past one half keeps the default
}

int main(void) {
    test_combine();
    test_sanitize_and_names();
    test_geometry();
    test_next_display();
    test_shortcut();
    test_drag_zone();
    test_config();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
