// Touchscreen edge swipes as KWin 6.8.4 has them (tracker #1018, section 3.5; the touch part of #1017 K13).
//
// Pure logic: the bindings KDE's Screen Edges page writes (Touch Screen tab) and KWin's recognizer
// (screenedgegestures.cpp): one finger that goes down inside an edge strip and travels at least 44 pixels
// inward fires that edge's action when it lifts. Every edge defaults to no action, as in KWin, and an edge with
// no action takes no touches, so taps along the screen's border still reach apps. main.c feeds it touches in
// layout coordinates and runs the action.
#ifndef MYTOP_TOUCH_EDGES_H
#define MYTOP_TOUCH_EDGES_H

#include <stdbool.h>
#include <stdint.h>

#include "screen_edges.h"

enum touch_edge { TOUCH_EDGE_TOP, TOUCH_EDGE_RIGHT, TOUCH_EDGE_BOTTOM, TOUCH_EDGE_LEFT, TOUCH_EDGE_COUNT };

#define TOUCH_EDGE_ACTIVATION_DISTANCE 44.0   // ScreenEdgeGestureRecognizer::s_activationDistance

struct touch_edge_binding {
    enum screen_edge_action action;   // [TouchEdges] or an effect's TouchBorderActivate
    bool window_switcher;             // [TabBox] TouchBorderActivate or TouchBorderAlternativeActivate
};

struct touch_edges_config {
    struct touch_edge_binding edges[TOUCH_EDGE_COUNT];
    int target;          // strip thickness: [ScreenEdges] TouchTarget (8)
    int corner_offset;   // edges stop this far from the corners (40)
};

// Reads kwinrc: [TouchEdges] Top/Right/Bottom/Left (action names, default None), [TabBox] TouchBorderActivate and
// TouchBorderAlternativeActivate, [Effect-overview] TouchBorderActivate and GridTouchBorderActivate,
// [Effect-windowview] TouchBorderActivate, TouchBorderActivateAll and TouchBorderActivateClass (lists of KWin's
// ElectricBorder numbers: 0 top, 2 right, 4 bottom, 6 left). [TouchEdges] wins over a reservation on the same edge.
// NULL text gives KWin's defaults: nothing bound.
void touch_edges_config_from_kwinrc(const char *text, struct touch_edges_config *config);
bool touch_edges_any_bound(const struct touch_edges_config *config);

struct touch_edges_display {
    int x, y, width, height;
};

struct touch_edges {
    struct touch_edges_config config;
    int contacts;            // fingers down anywhere, as the recognizer counts them
    bool tracking;
    const void *device;
    int32_t id;
    enum touch_edge edge;
    double start_x, start_y, distance;
};

void touch_edges_init(struct touch_edges *edges, const struct touch_edges_config *config);
// A finger went down at (x, y) on `display`. True when the edge recognizer takes this touch (the caller must then
// not send it to an app). Only one finger at a time; a second finger is never taken.
bool touch_edges_down(struct touch_edges *edges, const void *device, int32_t id, double x, double y,
    const struct touch_edges_display *display);
// True when the touch belongs to the recognizer.
bool touch_edges_motion(struct touch_edges *edges, const void *device, int32_t id, double x, double y);
// True when the touch belonged to the recognizer; `fired` is set when the swipe was long enough.
bool touch_edges_up(struct touch_edges *edges, const void *device, int32_t id, struct touch_edge_binding *fired);
void touch_edges_cancel(struct touch_edges *edges);

#endif
