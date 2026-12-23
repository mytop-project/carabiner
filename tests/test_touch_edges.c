// Touchscreen edge swipes: KWin's bindings from kwinrc (nothing bound by default), the 44 pixel activation
// distance, one finger only, and touches near an unbound edge left to apps.

#include <stdio.h>
#include <string.h>

#include "touch_edges.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static const struct touch_edges_display panel = {0, 0, 1920, 1200};
static const int finger_device = 1;

int main(void) {
    struct touch_edges_config config;
    touch_edges_config_from_kwinrc(NULL, &config);
    CHECK(!touch_edges_any_bound(&config) && config.target == 8);
    touch_edges_config_from_kwinrc("[TouchEdges]\nTop=None\n", &config);
    CHECK(!touch_edges_any_bound(&config));

    // KDE's Screen Edges page, Touch Screen tab: launcher on the bottom, window switcher on the left,
    // Overview on the top, and a [TouchEdges] action winning over a reservation on the right.
    const char *kwinrc =
        "[TouchEdges]\nBottom=ApplicationLauncher\nRight=ShowDesktop\n"
        "[TabBox]\nTouchBorderActivate=6\n"
        "[Effect-overview]\nTouchBorderActivate=0,2\n"
        "[ScreenEdges]\nTouchTarget=10\n";
    touch_edges_config_from_kwinrc(kwinrc, &config);
    CHECK(config.target == 10);
    CHECK(config.edges[TOUCH_EDGE_BOTTOM].action == SCREEN_EDGE_ACTION_APPLICATION_LAUNCHER);
    CHECK(config.edges[TOUCH_EDGE_LEFT].window_switcher);
    CHECK(config.edges[TOUCH_EDGE_TOP].action == SCREEN_EDGE_ACTION_OVERVIEW);
    CHECK(config.edges[TOUCH_EDGE_RIGHT].action == SCREEN_EDGE_ACTION_SHOW_DESKTOP);
    CHECK(!config.edges[TOUCH_EDGE_RIGHT].window_switcher);

    struct touch_edges edges;
    touch_edges_init(&edges, &config);
    struct touch_edge_binding fired;

    // A swipe up from the bottom edge, 50 pixels: fires the launcher.
    CHECK(touch_edges_down(&edges, &finger_device, 1, 900, 1195, &panel));
    CHECK(touch_edges_motion(&edges, &finger_device, 1, 905, 1145));
    CHECK(touch_edges_up(&edges, &finger_device, 1, &fired));
    CHECK(fired.action == SCREEN_EDGE_ACTION_APPLICATION_LAUNCHER);

    // Too short: taken from the app, but nothing fires.
    CHECK(touch_edges_down(&edges, &finger_device, 2, 900, 1195, &panel));
    CHECK(touch_edges_motion(&edges, &finger_device, 2, 900, 1160));
    CHECK(touch_edges_up(&edges, &finger_device, 2, &fired));
    CHECK(fired.action == SCREEN_EDGE_ACTION_NONE && !fired.window_switcher);

    // From the left edge to the right: the window switcher.
    CHECK(touch_edges_down(&edges, &finger_device, 3, 2, 600, &panel));
    CHECK(touch_edges_motion(&edges, &finger_device, 3, 80, 610));
    CHECK(touch_edges_up(&edges, &finger_device, 3, &fired));
    CHECK(fired.window_switcher);

    // Corners and the middle of the screen are not edges.
    CHECK(!touch_edges_down(&edges, &finger_device, 4, 5, 5, &panel));
    CHECK(!touch_edges_up(&edges, &finger_device, 4, &fired));
    CHECK(!touch_edges_down(&edges, &finger_device, 5, 900, 600, &panel));
    CHECK(!touch_edges_up(&edges, &finger_device, 5, &fired));

    // A second finger already down: no edge swipe (KWin has no multi-touch on edges).
    CHECK(!touch_edges_down(&edges, &finger_device, 6, 900, 600, &panel));
    CHECK(!touch_edges_down(&edges, &finger_device, 7, 900, 1195, &panel));
    CHECK(!touch_edges_up(&edges, &finger_device, 7, &fired));
    CHECK(!touch_edges_up(&edges, &finger_device, 6, &fired));

    // While a swipe runs, other fingers are kept too; cancel drops everything.
    CHECK(touch_edges_down(&edges, &finger_device, 8, 900, 1195, &panel));
    CHECK(touch_edges_down(&edges, &finger_device, 9, 400, 400, &panel));
    touch_edges_cancel(&edges);
    CHECK(!touch_edges_motion(&edges, &finger_device, 8, 900, 1000));
    CHECK(!touch_edges_up(&edges, &finger_device, 8, &fired));

    // Only bound edges take touches: with nothing bound, an edge tap reaches the app.
    struct touch_edges_config empty;
    touch_edges_config_from_kwinrc(NULL, &empty);
    touch_edges_init(&edges, &empty);
    CHECK(!touch_edges_down(&edges, &finger_device, 10, 900, 1195, &panel));
    CHECK(!touch_edges_up(&edges, &finger_device, 10, &fired));
    return failures ? 1 : 0;
}
