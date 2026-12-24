// Where KWin 6.8.4 puts an overlay input panel (InputPanelV1Window::resetPosition, Mode::Overlay): a popup an
// input method shows next to the text cursor, such as a candidate list. It goes just below the cursor rectangle,
// kept inside the display's placement area sideways; if it does not fit vertically it flips above the cursor when
// that fits, and is finally clamped into the area. Pure arithmetic (tracker #1018).
#ifndef MYTOP_INPUT_PANEL_PLACE_H
#define MYTOP_INPUT_PANEL_PLACE_H

struct input_panel_place_box {
    int x, y, width, height;
};

// `cursor` is the text cursor rectangle in layout coordinates, `area` the placement area of the display under the
// cursor's bottom-left corner, and width/height the popup's size. Returns the popup's top-left corner.
void input_panel_place_overlay(struct input_panel_place_box cursor, struct input_panel_place_box area,
    int width, int height, int *x, int *y);

#endif
