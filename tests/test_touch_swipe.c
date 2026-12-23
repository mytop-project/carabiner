// Three-finger touchscreen swipes: start on the third finger, KWin's 200 pixel minimum, decided at the first lift,
// every finger kept until all are up.

#include <stdio.h>

#include "touch_swipe.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static const int screen = 1;

static void three_down(struct touch_swipe *swipe) {
    CHECK(!touch_swipe_down(swipe, &screen, 1, 500, 500));
    CHECK(!touch_swipe_down(swipe, &screen, 2, 560, 510));
    CHECK(touch_swipe_down(swipe, &screen, 3, 620, 505));   // the third finger starts it
}

static void move_all(struct touch_swipe *swipe, double dx, double dy) {
    CHECK(touch_swipe_motion(swipe, &screen, 1, 500 + dx, 500 + dy));
    CHECK(touch_swipe_motion(swipe, &screen, 2, 560 + dx, 510 + dy));
    CHECK(touch_swipe_motion(swipe, &screen, 3, 620 + dx, 505 + dy));
}

int main(void) {
    struct touch_swipe swipe;
    enum touch_swipe_direction fired;

    // Left by 250: fires on the first lift, the others are still the compositor's.
    touch_swipe_init(&swipe);
    three_down(&swipe);
    move_all(&swipe, -250, 20);
    CHECK(touch_swipe_up(&swipe, &screen, 2, &fired) && fired == TOUCH_SWIPE_LEFT);
    CHECK(touch_swipe_motion(&swipe, &screen, 1, 100, 100));
    CHECK(touch_swipe_up(&swipe, &screen, 1, &fired) && fired == TOUCH_SWIPE_NONE);
    CHECK(touch_swipe_up(&swipe, &screen, 3, &fired) && fired == TOUCH_SWIPE_NONE);
    CHECK(!swipe.active && swipe.count == 0);

    // Right, too short: nothing.
    three_down(&swipe);
    move_all(&swipe, 150, 0);
    CHECK(touch_swipe_up(&swipe, &screen, 1, &fired) && fired == TOUCH_SWIPE_NONE);
    touch_swipe_up(&swipe, &screen, 2, &fired);
    touch_swipe_up(&swipe, &screen, 3, &fired);

    // Right by 300.
    three_down(&swipe);
    move_all(&swipe, 300, -10);
    CHECK(touch_swipe_up(&swipe, &screen, 3, &fired) && fired == TOUCH_SWIPE_RIGHT);
    touch_swipe_up(&swipe, &screen, 1, &fired);
    touch_swipe_up(&swipe, &screen, 2, &fired);

    // Movement before the third finger does not count.
    CHECK(!touch_swipe_down(&swipe, &screen, 1, 500, 500));
    CHECK(!touch_swipe_motion(&swipe, &screen, 1, 100, 500));
    CHECK(!touch_swipe_down(&swipe, &screen, 2, 560, 510));
    CHECK(touch_swipe_down(&swipe, &screen, 3, 620, 505));
    CHECK(touch_swipe_up(&swipe, &screen, 3, &fired) && fired == TOUCH_SWIPE_NONE);
    touch_swipe_up(&swipe, &screen, 1, &fired);
    touch_swipe_up(&swipe, &screen, 2, &fired);

    // One or two fingers are the apps': never taken.
    CHECK(!touch_swipe_down(&swipe, &screen, 1, 500, 500));
    CHECK(!touch_swipe_motion(&swipe, &screen, 1, 100, 500));
    CHECK(!touch_swipe_up(&swipe, &screen, 1, &fired));
    CHECK(!touch_swipe_down(&swipe, &screen, 4, 500, 500));
    CHECK(!touch_swipe_down(&swipe, &screen, 5, 600, 500));
    CHECK(!touch_swipe_up(&swipe, &screen, 4, &fired));
    CHECK(!touch_swipe_up(&swipe, &screen, 5, &fired));

    // Cancel forgets everything.
    three_down(&swipe);
    touch_swipe_cancel(&swipe);
    CHECK(!swipe.active && swipe.count == 0);
    CHECK(!touch_swipe_up(&swipe, &screen, 1, &fired));
    return failures ? 1 : 0;
}
