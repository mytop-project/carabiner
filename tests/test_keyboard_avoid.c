// Windows under the on-screen keyboard, as KWin's Window::setVirtualKeyboardGeometry moves them.

#include <stdio.h>

#include "keyboard_avoid.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static bool same(struct keyboard_avoid_box a, int x, int y, int width, int height) {
    return a.x == x && a.y == y && a.width == width && a.height == height;
}

int main(void) {
    // A 1920x1200 display with a 48 pixel panel at the bottom; a keyboard 400 high on top of the panel.
    const struct keyboard_avoid_box area = {0, 0, 1920, 1152};
    const struct keyboard_avoid_box keyboard = {0, 752, 1920, 400};
    struct keyboard_avoid_box out;

    // Maximized: the whole width, only as tall as the room above the keyboard.
    CHECK(keyboard_avoid_geometry(area, keyboard, area, true, &out) && same(out, 0, 0, 1920, 752));

    // A short floating window low on the screen moves up to sit on the keyboard, keeping its size.
    CHECK(keyboard_avoid_geometry((struct keyboard_avoid_box){300, 700, 800, 300}, keyboard, area, false, &out)
        && same(out, 300, 452, 800, 300));

    // A tall floating window is cut to the room above the keyboard and starts at the top of the work area.
    CHECK(keyboard_avoid_geometry((struct keyboard_avoid_box){300, 100, 800, 1000}, keyboard, area, false, &out)
        && same(out, 300, 0, 800, 752));

    // A window the keyboard does not touch stays put.
    CHECK(!keyboard_avoid_geometry((struct keyboard_avoid_box){300, 100, 800, 400}, keyboard, area, false, &out));
    // Touching only at an edge is not covering.
    CHECK(!keyboard_avoid_geometry((struct keyboard_avoid_box){300, 352, 800, 400}, keyboard, area, false, &out));

    // A keyboard on a second display to the right only reaches windows there.
    const struct keyboard_avoid_box right_area = {1920, 0, 1280, 800};
    const struct keyboard_avoid_box right_keyboard = {1920, 500, 1280, 300};
    CHECK(keyboard_avoid_geometry(right_area, right_keyboard, right_area, true, &out) && same(out, 1920, 0, 1280, 500));
    CHECK(!keyboard_avoid_geometry((struct keyboard_avoid_box){100, 600, 400, 400}, right_keyboard, right_area,
        false, &out));

    // A keyboard taller than the work area leaves the window alone instead of making it empty.
    CHECK(!keyboard_avoid_geometry(area, (struct keyboard_avoid_box){0, 0, 1920, 1152}, area, true, &out));

    // Going back: the saved box, or the work area when maximized horizontally.
    const struct keyboard_avoid_box saved = {300, 700, 800, 300};
    CHECK(same(keyboard_avoid_restore(saved, area, false), 300, 700, 800, 300));
    CHECK(same(keyboard_avoid_restore(saved, area, true), 0, 0, 1920, 1152));
    return failures ? 1 : 0;
}
