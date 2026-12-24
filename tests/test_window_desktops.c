// Which desktops a window is on, as KWin keeps Window::desktops() (tracker #1017, piece E, E7).

#include <stdio.h>
#include <stdlib.h>

#include "window_desktops.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

#define B(n) ((window_desktop_set)1u << (n))

int main(void) {
    // An empty list is every desktop.
    CHECK(window_desktops_on_all(WINDOW_DESKTOPS_ALL));
    CHECK(window_desktops_contains(WINDOW_DESKTOPS_ALL, 0) && window_desktops_contains(WINDOW_DESKTOPS_ALL, 24));
    CHECK(!window_desktops_lists(WINDOW_DESKTOPS_ALL, 3));
    const window_desktop_set two = window_desktops_only(2);
    CHECK(two == B(2) && window_desktops_contains(two, 2) && !window_desktops_contains(two, 1));
    CHECK(window_desktops_only(40) == 0 || window_desktops_contains(window_desktops_only(40), 40));

    // addWindowToDesktop and removeWindowFromDesktop.
    CHECK(window_desktops_add(two, 4) == (B(2) | B(4)));
    CHECK(window_desktops_add(WINDOW_DESKTOPS_ALL, 4) == B(4)); // KWin: the empty list gets one desktop
    CHECK(window_desktops_remove(B(2) | B(4), 4) == B(2));
    CHECK(window_desktops_remove(B(2), 2) == WINDOW_DESKTOPS_ALL); // last one out: every desktop
    CHECK(window_desktops_remove(WINDOW_DESKTOPS_ALL, 2) == WINDOW_DESKTOPS_ALL); // not listed: unchanged
    CHECK(window_desktops_toggle(B(1), 3) == (B(1) | B(3)));
    CHECK(window_desktops_toggle(B(1) | B(3), 3) == B(1));

    // setOnAllDesktops.
    CHECK(window_desktops_set_on_all(B(1) | B(3), true, 0) == WINDOW_DESKTOPS_ALL);
    CHECK(window_desktops_set_on_all(WINDOW_DESKTOPS_ALL, false, 5) == B(5));
    CHECK(window_desktops_set_on_all(B(1), false, 5) == B(1)); // already off: unchanged

    // The desktop to switch to on activation.
    CHECK(window_desktops_last(B(1) | B(6), 0) == 6);
    CHECK(window_desktops_last(WINDOW_DESKTOPS_ALL, 3) == 3);

    // A desktop inserted at 2: desktops 2 and up move up.
    CHECK(window_desktops_inserted(B(0) | B(2) | B(5), 2) == (B(0) | B(3) | B(6)));
    CHECK(window_desktops_inserted(B(1), 2) == B(1));
    CHECK(window_desktops_inserted(WINDOW_DESKTOPS_ALL, 0) == WINDOW_DESKTOPS_ALL);

    // Desktop 2 removed, desktop 2 (the old 3) takes its windows.
    CHECK(window_desktops_removed(B(2), 2, 2) == B(2));            // only there: goes to the fallback
    CHECK(window_desktops_removed(B(1) | B(2), 2, 2) == B(1));     // on several: leaves it
    CHECK(window_desktops_removed(B(3) | B(4), 2, 2) == (B(2) | B(3))); // after it: moves down
    CHECK(window_desktops_removed(B(0), 2, 2) == B(0));
    CHECK(window_desktops_removed(WINDOW_DESKTOPS_ALL, 2, 2) == WINDOW_DESKTOPS_ALL);
    CHECK(window_desktops_removed(B(4), 4, 3) == B(3));            // the last desktop removed

    // Clamping to the desktops that exist never turns a window into an all-desktops one.
    CHECK(window_desktops_clamp(B(1) | B(7), 4, 0) == B(1));
    CHECK(window_desktops_clamp(B(7), 4, 2) == B(2));
    CHECK(window_desktops_clamp(WINDOW_DESKTOPS_ALL, 4, 0) == WINDOW_DESKTOPS_ALL);

    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return EXIT_FAILURE;
    }
    puts("window desktops: ok");
    return EXIT_SUCCESS;
}
