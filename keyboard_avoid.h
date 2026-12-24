// Where KWin 6.8.4 puts a window that the on-screen keyboard covers (Window::setVirtualKeyboardGeometry, called
// from InputMethod::updateInputPanelState for the window that has the text field; tracker #1018). When a bottom
// keyboard appears the window's geometry is saved; if the keyboard overlaps that saved box, the window is made no
// taller than the space above the keyboard and moved up to sit on it, never above the work area. A horizontally
// maximized window starts from the whole work area. When the keyboard goes away the saved box comes back (the work
// area for a horizontally maximized window). Fullscreen and desktop windows are never moved, and neither is any
// window when kwinrc asks for the keyboard to overlay windows. Pure arithmetic; main.c applies the result.
#ifndef MYTOP_KEYBOARD_AVOID_H
#define MYTOP_KEYBOARD_AVOID_H

#include <stdbool.h>

struct keyboard_avoid_box {
    int x, y, width, height;
};

// True when `out` is a new geometry to apply. `restore` is the box saved when the keyboard appeared, `keyboard`
// the keyboard's frame, `area` the work area of the window's display (KWin's MaximizeArea).
bool keyboard_avoid_geometry(struct keyboard_avoid_box restore, struct keyboard_avoid_box keyboard,
    struct keyboard_avoid_box area, bool maximized_horizontally, struct keyboard_avoid_box *out);

// The geometry to go back to when the keyboard goes away.
struct keyboard_avoid_box keyboard_avoid_restore(struct keyboard_avoid_box restore, struct keyboard_avoid_box area,
    bool maximized_horizontally);

#endif
