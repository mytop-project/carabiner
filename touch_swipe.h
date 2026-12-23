// Three-finger touchscreen swipes as KWin 6.8.4 has them (tracker #1018, section 3.5): left and right switch the
// virtual desktop (virtualdesktops.cpp registers them with registerTouchscreenSwipeShortcut). A swipe starts when a
// third finger lands; from then on every finger is the compositor's until all are lifted, and the apps that had the
// first two fingers get a touch cancel. It fires when the first finger lifts if the fingers travelled at least 200
// pixels on average along one axis (SwipeGesture::s_minimumDelta). Pure logic; main.c feeds touches in layout
// coordinates.
#ifndef MYTOP_TOUCH_SWIPE_H
#define MYTOP_TOUCH_SWIPE_H

#include <stdbool.h>
#include <stdint.h>

#define TOUCH_SWIPE_FINGERS 3
#define TOUCH_SWIPE_MINIMUM_DELTA 200.0
#define TOUCH_SWIPE_MAX_POINTS 10

enum touch_swipe_direction { TOUCH_SWIPE_NONE, TOUCH_SWIPE_LEFT, TOUCH_SWIPE_RIGHT, TOUCH_SWIPE_UP, TOUCH_SWIPE_DOWN };

struct touch_swipe_point {
    const void *device;
    int32_t id;
    double x, y, start_x, start_y;
};

struct touch_swipe {
    struct touch_swipe_point points[TOUCH_SWIPE_MAX_POINTS];
    int count;
    bool active;     // a swipe started and its fingers are still down
    bool finished;   // the swipe was decided at the first lift; the rest only wait to lift
};

void touch_swipe_init(struct touch_swipe *swipe);
// Every finger that lands. True when the compositor takes this touch: it is the third finger (the swipe starts;
// the caller cancels the apps' touches) or a swipe is already running.
bool touch_swipe_down(struct touch_swipe *swipe, const void *device, int32_t id, double x, double y);
// Every move. True when the touch belongs to a running swipe.
bool touch_swipe_motion(struct touch_swipe *swipe, const void *device, int32_t id, double x, double y);
// Every lift. True when the touch belonged to a swipe; `fired` is the direction when this lift decided it.
bool touch_swipe_up(struct touch_swipe *swipe, const void *device, int32_t id, enum touch_swipe_direction *fired);
void touch_swipe_cancel(struct touch_swipe *swipe);

#endif
