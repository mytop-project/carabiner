// Overlay input panels by the text cursor, as KWin's InputPanelV1Window::resetPosition places them.

#include <stdio.h>

#include "input_panel_place.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

int main(void) {
    const struct input_panel_place_box area = {0, 0, 1920, 1152};
    int x, y;

    // Below the cursor.
    input_panel_place_overlay((struct input_panel_place_box){500, 300, 2, 20}, area, 300, 200, &x, &y);
    CHECK(x == 500 && y == 320);

    // Kept inside on the right.
    input_panel_place_overlay((struct input_panel_place_box){1800, 300, 2, 20}, area, 300, 200, &x, &y);
    CHECK(x == 1620 && y == 320);

    // Kept inside on the left.
    input_panel_place_overlay((struct input_panel_place_box){-50, 300, 2, 20}, area, 300, 200, &x, &y);
    CHECK(x == 0);

    // No room below: flips above the cursor.
    input_panel_place_overlay((struct input_panel_place_box){500, 1000, 2, 20}, area, 300, 200, &x, &y);
    CHECK(x == 500 && y == 800);

    // Fits neither way: clamped to the bottom of the area.
    input_panel_place_overlay((struct input_panel_place_box){500, 100, 2, 20}, (struct input_panel_place_box){0, 0,
        1920, 300}, 300, 250, &x, &y);
    CHECK(y == 50);

    // A display to the right with a panel on top.
    const struct input_panel_place_box right = {1920, 40, 1280, 760};
    input_panel_place_overlay((struct input_panel_place_box){2000, 30, 2, 20}, right, 300, 200, &x, &y);
    CHECK(x == 2000 && y == 50);
    return failures ? 1 : 0;
}
