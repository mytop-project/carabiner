#include <assert.h>
#include <stdbool.h>

#include "window_thumbnails.h"

static bool box_is(struct wlr_box box, int x, int y, int width, int height) {
    return box.x == x && box.y == y && box.width == width && box.height == height;
}

int main(void) {
    int w, h;
    /* A full HD window in the Thumbnail Grid's 288x162 cell. */
    assert(thumbnail_fit(1920, 1080, 288, 162, false, &w, &h) && w == 288 && h == 162);
    /* Portrait windows are limited by height. */
    assert(thumbnail_fit(600, 1200, 288, 162, false, &w, &h) && w == 81 && h == 162);
    /* Never upscaled unless asked, as in KDE's overview (maxScale 1.0). */
    assert(thumbnail_fit(100, 50, 288, 162, false, &w, &h) && w == 100 && h == 50);
    assert(thumbnail_fit(100, 50, 288, 162, true, &w, &h) && w == 288 && h == 144);
    /* Tiny results stay at least one pixel; empty input is refused. */
    assert(thumbnail_fit(10000, 1, 100, 100, false, &w, &h) && w == 100 && h == 1);
    assert(!thumbnail_fit(0, 10, 100, 100, false, &w, &h));
    assert(!thumbnail_fit(10, 10, 0, 100, false, &w, &h));
    /* Absurd client sizes are clamped before the maths. */
    assert(thumbnail_fit(2000000000, 2000000000, 100, 100, false, &w, &h) && w == 100 && h == 100);

    struct wlr_box visible, dest;
    /* A client-side shadow around the geometry is cropped away. */
    const struct wlr_box geometry = {0, 0, 100, 100};
    assert(thumbnail_piece((struct wlr_box){-10, -10, 120, 120}, geometry, 0.5, &visible, &dest));
    assert(box_is(visible, 0, 0, 100, 100) && box_is(dest, 0, 0, 50, 50));
    /* A subsurface lands at its scaled offset. */
    assert(thumbnail_piece((struct wlr_box){20, 30, 40, 10}, geometry, 0.5, &visible, &dest));
    assert(box_is(visible, 20, 30, 40, 10) && box_is(dest, 10, 15, 20, 5));
    /* Geometry offset inside the surface (xdg window geometry with margins). */
    assert(thumbnail_piece((struct wlr_box){0, 0, 140, 140}, (struct wlr_box){20, 20, 100, 100}, 2,
        &visible, &dest));
    assert(box_is(visible, 20, 20, 100, 100) && box_is(dest, 0, 0, 200, 200));
    /* A subsurface hanging off the edge is cut at the geometry. */
    assert(thumbnail_piece((struct wlr_box){90, 0, 30, 10}, geometry, 1, &visible, &dest));
    assert(box_is(visible, 90, 0, 10, 10) && box_is(dest, 90, 0, 10, 10));
    /* Outside the geometry, or no scale: nothing to draw. */
    assert(!thumbnail_piece((struct wlr_box){200, 200, 10, 10}, geometry, 1, &visible, &dest));
    assert(!thumbnail_piece((struct wlr_box){0, 0, 10, 10}, geometry, 0, &visible, &dest));
    /* Neighbouring pieces share their edge after rounding. */
    struct wlr_box left, right;
    assert(thumbnail_piece((struct wlr_box){0, 0, 33, 10}, geometry, 0.37, &visible, &left));
    assert(thumbnail_piece((struct wlr_box){33, 0, 33, 10}, geometry, 0.37, &visible, &right));
    assert(left.x + left.width == right.x);

    /* No surface: nothing is created. */
    const struct window_thumbnail_source none = {0};
    assert(!window_thumbnail_create(NULL, &none));
    assert(!window_thumbnail_live(NULL));
    window_thumbnail_destroy(NULL);
    return 0;
}
