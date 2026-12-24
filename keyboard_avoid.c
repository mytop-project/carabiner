#include "keyboard_avoid.h"

static bool box_empty(struct keyboard_avoid_box box) {
    return box.width <= 0 || box.height <= 0;
}

// QRectF::intersects: both boxes non-empty and overlapping by more than an edge.
static bool boxes_intersect(struct keyboard_avoid_box a, struct keyboard_avoid_box b) {
    if (box_empty(a) || box_empty(b)) return false;
    return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

static struct keyboard_avoid_box boxes_intersection(struct keyboard_avoid_box a, struct keyboard_avoid_box b) {
    const int left = a.x > b.x ? a.x : b.x;
    const int top = a.y > b.y ? a.y : b.y;
    const int right = a.x + a.width < b.x + b.width ? a.x + a.width : b.x + b.width;
    const int bottom = a.y + a.height < b.y + b.height ? a.y + a.height : b.y + b.height;
    if (right <= left || bottom <= top) return (struct keyboard_avoid_box){0};
    return (struct keyboard_avoid_box){left, top, right - left, bottom - top};
}

bool keyboard_avoid_geometry(struct keyboard_avoid_box restore, struct keyboard_avoid_box keyboard,
        struct keyboard_avoid_box area, bool maximized_horizontally, struct keyboard_avoid_box *out) {
    if (box_empty(keyboard) || box_empty(area) || !boxes_intersect(keyboard, restore)) {
        return false;
    }
    struct keyboard_avoid_box geometry = maximized_horizontally ? area : restore;
    const int room = keyboard.y - area.y;
    if (geometry.height > room) geometry.height = room;
    int top = keyboard.y - geometry.height;
    if (top < area.y) top = area.y;
    geometry.y = top;
    geometry = boxes_intersection(geometry, area);
    if (box_empty(geometry)) {
        return false;   // no room above the keyboard: leave the window as it is
    }
    *out = geometry;
    return true;
}

struct keyboard_avoid_box keyboard_avoid_restore(struct keyboard_avoid_box restore, struct keyboard_avoid_box area,
        bool maximized_horizontally) {
    return maximized_horizontally ? area : restore;
}
