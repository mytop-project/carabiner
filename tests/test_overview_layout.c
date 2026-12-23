#include <assert.h>
#include <math.h>
#include <stdbool.h>

#include "overview_layout.h"

static bool near(double a, double b) {
    return fabs(a - b) < 0.01;
}

static bool inside(struct overview_rect r, struct overview_rect area) {
    return r.x >= area.x - 0.01 && r.y >= area.y - 0.01 && r.x + r.width <= area.x + area.width + 0.01
        && r.y + r.height <= area.y + area.height + 0.01;
}

static bool overlap(struct overview_rect a, struct overview_rect b) {
    return a.x < b.x + b.width - 0.01 && b.x < a.x + a.width - 0.01
        && a.y < b.y + b.height - 0.01 && b.y < a.y + a.height - 0.01;
}

static void check_heap(struct overview_rect area, const struct overview_rect *w, size_t n, double bottom) {
    struct overview_rect out[OVERVIEW_LAYOUT_MAX];
    assert(overview_layout(area, w, n, bottom, out));
    for (size_t i = 0; i < n; i++) {
        assert(inside(out[i], area));
        /* Aspect ratio kept. (Windows under 15% of the area are shown bigger, as in KDE.) */
        assert(near(out[i].width / out[i].height, w[i].width / w[i].height));
        /* The caption room below each window stays free of other windows. */
        struct overview_rect cell = out[i];
        cell.height += bottom;
        for (size_t j = 0; j < i; j++) {
            struct overview_rect other = out[j];
            other.height += bottom;
            assert(!overlap(cell, other));
        }
    }
}

int main(void) {
    const struct overview_rect screen = {0, 0, 1920, 1080};
    struct overview_rect out[OVERVIEW_LAYOUT_MAX];

    /* One window is shown at its real size, centred (margins 7% of the short side, scale capped at 1). */
    const struct overview_rect one = {100, 100, 800, 600};
    assert(overview_layout(screen, &one, 1, 0, out));
    assert(near(out[0].x, 560) && near(out[0].y, 240) && near(out[0].width, 800) && near(out[0].height, 600));

    /* Four maximized windows on a full HD screen: two rows of two. */
    const struct overview_rect four[] = {
        {0, 0, 1920, 1080}, {0, 0, 1920, 1080}, {0, 0, 1920, 1080}, {0, 0, 1920, 1080}};
    assert(overview_layout(screen, four, 4, 0, out));
    int rows = 0;
    for (size_t i = 0; i < 4; i++) {
        if (near(out[i].y, out[0].y)) rows++;
    }
    assert(rows == 2);
    check_heap(screen, four, 4, 44);

    /* Left to right follows where the windows are now. */
    const struct overview_rect pair[] = {{1200, 100, 600, 400}, {50, 100, 600, 400}};
    assert(overview_layout(screen, pair, 2, 0, out));
    assert(out[1].x < out[0].x);

    /* A mixed desktop, in an area below a desktop bar. */
    const struct overview_rect area = {16, 220, 1888, 844};
    const struct overview_rect mixed[] = {
        {0, 0, 1920, 1080}, {300, 200, 640, 480}, {900, 50, 400, 900}, {10, 700, 1200, 300},
        {500, 500, 300, 200}, {1600, 0, 320, 1080}, {0, 0, 1024, 768}, {700, 300, 900, 650},
        {20, 20, 160, 90}, {1000, 600, 800, 450}};
    check_heap(area, mixed, 10, 44);

    /* Many windows still fit. */
    struct overview_rect many[60];
    for (size_t i = 0; i < 60; i++) {
        many[i] = (struct overview_rect){(double)(i * 31 % 1500), (double)(i * 17 % 800),
            (double)(200 + i * 13 % 900), (double)(150 + i * 7 % 600)};
    }
    check_heap(screen, many, 60, 44);

    /* Refused input. */
    assert(!overview_layout(screen, &one, 0, 0, out));
    const struct overview_rect empty = {0, 0, 0, 0};
    assert(!overview_layout(empty, &one, 1, 0, out));
    return 0;
}
