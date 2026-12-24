#include "input_panel_place.h"

// QRectF's right() and bottom() are left + width and top + height.
void input_panel_place_overlay(struct input_panel_place_box cursor, struct input_panel_place_box area,
        int width, int height, int *x, int *y) {
    int left = cursor.x;
    int top = cursor.y + cursor.height;
    const int area_right = area.x + area.width, area_bottom = area.y + area.height;
    if (left < area.x) left = area.x;
    if (left + width > area_right) left = area_right - width;
    if (top < area.y || top + height > area_bottom) {
        const int flipped = cursor.y - height;
        // If it still doesn't fit, KWin keeps the unflipped position.
        if (flipped >= area.y && flipped + height <= area_bottom) top = flipped;
    }
    if (top < area.y) top = area.y;
    if (top + height > area_bottom) top = area_bottom - height;
    *x = left;
    *y = top;
}
