#include "touch_swipe.h"

#include <math.h>
#include <string.h>

void touch_swipe_init(struct touch_swipe *swipe) {
    memset(swipe, 0, sizeof(*swipe));
}

static int find(const struct touch_swipe *swipe, const void *device, int32_t id) {
    for (int i = 0; i < swipe->count; i++) {
        if (swipe->points[i].device == device && swipe->points[i].id == id) return i;
    }
    return -1;
}

bool touch_swipe_down(struct touch_swipe *swipe, const void *device, int32_t id, double x, double y) {
    if (find(swipe, device, id) < 0 && swipe->count < TOUCH_SWIPE_MAX_POINTS) {
        swipe->points[swipe->count++] = (struct touch_swipe_point){device, id, x, y, x, y};
    }
    if (swipe->active) return true;
    if (swipe->count != TOUCH_SWIPE_FINGERS) return false;
    swipe->active = true;
    swipe->finished = false;
    // Measure from where every finger is when the swipe starts.
    for (int i = 0; i < swipe->count; i++) {
        swipe->points[i].start_x = swipe->points[i].x;
        swipe->points[i].start_y = swipe->points[i].y;
    }
    return true;
}

bool touch_swipe_motion(struct touch_swipe *swipe, const void *device, int32_t id, double x, double y) {
    const int i = find(swipe, device, id);
    if (i >= 0) {
        swipe->points[i].x = x;
        swipe->points[i].y = y;
    }
    return swipe->active;
}

static enum touch_swipe_direction decide(const struct touch_swipe *swipe) {
    if (swipe->count <= 0) return TOUCH_SWIPE_NONE;
    double dx = 0, dy = 0;
    for (int i = 0; i < swipe->count; i++) {
        dx += swipe->points[i].x - swipe->points[i].start_x;
        dy += swipe->points[i].y - swipe->points[i].start_y;
    }
    dx /= swipe->count;
    dy /= swipe->count;
    if (fabs(dx) >= fabs(dy)) {
        if (fabs(dx) < TOUCH_SWIPE_MINIMUM_DELTA) return TOUCH_SWIPE_NONE;
        return dx < 0 ? TOUCH_SWIPE_LEFT : TOUCH_SWIPE_RIGHT;
    }
    if (fabs(dy) < TOUCH_SWIPE_MINIMUM_DELTA) return TOUCH_SWIPE_NONE;
    return dy < 0 ? TOUCH_SWIPE_UP : TOUCH_SWIPE_DOWN;
}

bool touch_swipe_up(struct touch_swipe *swipe, const void *device, int32_t id, enum touch_swipe_direction *fired) {
    *fired = TOUCH_SWIPE_NONE;
    const bool belonged = swipe->active;
    if (swipe->active && !swipe->finished) {
        *fired = decide(swipe);
        swipe->finished = true;
    }
    const int i = find(swipe, device, id);
    if (i >= 0) {
        swipe->points[i] = swipe->points[--swipe->count];
    }
    if (swipe->count == 0) {
        swipe->active = false;
        swipe->finished = false;
    }
    return belonged;
}

void touch_swipe_cancel(struct touch_swipe *swipe) {
    touch_swipe_init(swipe);
}
