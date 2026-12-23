// Pointer screen edges and hot corners as KWin has them: layout, timing and actions (tracker #1017, piece E).

#include <stdio.h>
#include <string.h>

#include "screen_edges.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static const struct screen_edge_zone *find_zone(const struct screen_edges *edges, enum screen_edge edge, int x,
        int y) {
    for (size_t i = 0; i < edges->zone_count; i++) {
        const struct screen_edge_zone *z = &edges->zones[i];
        if (z->edge == edge && x >= z->box.x && x < z->box.x + z->box.width && y >= z->box.y
                && y < z->box.y + z->box.height) {
            return z;
        }
    }
    return NULL;
}

static void test_config(void) {
    struct screen_edges_config c;
    screen_edges_config_from_kwinrc(NULL, &c);
    CHECK(c.delay_ms == 75 && c.reactivation_ms == 350 && c.pushback == 1);
    CHECK(c.all_screen_corners && !c.remain_active_on_fullscreen && c.corner_size == 8);
    CHECK(c.actions[SCREEN_EDGE_TOP_LEFT] == SCREEN_EDGE_ACTION_OVERVIEW);
    CHECK(c.actions[SCREEN_EDGE_TOP_RIGHT] == SCREEN_EDGE_ACTION_NONE);

    // What KDE's Screen Edges page writes: a KWin action wins over the overview default on the same corner.
    const char *kwinrc = "[ElectricBorders]\nTopLeft=ShowDesktop\nBottomRight=LockScreen\nTop=KRunner\n"
        "[Effect-overview]\nGridBorderActivate=1\n[Effect-windowview]\nBorderActivateAll=3,7\n"
        "[Windows]\nElectricBorderDelay=200\nElectricBorderCooldown=100\nElectricBorderPushbackPixels=0\n"
        "ElectricBorderAllScreenCorner=false\n[ScreenEdges]\nRemainActiveOnFullscreen=true\n";
    screen_edges_config_from_kwinrc(kwinrc, &c);
    CHECK(c.actions[SCREEN_EDGE_TOP_LEFT] == SCREEN_EDGE_ACTION_SHOW_DESKTOP);
    CHECK(c.actions[SCREEN_EDGE_BOTTOM_RIGHT] == SCREEN_EDGE_ACTION_LOCK_SCREEN);
    CHECK(c.actions[SCREEN_EDGE_TOP] == SCREEN_EDGE_ACTION_KRUNNER);
    CHECK(c.actions[SCREEN_EDGE_TOP_RIGHT] == SCREEN_EDGE_ACTION_OVERVIEW_GRID);
    CHECK(c.actions[SCREEN_EDGE_BOTTOM_RIGHT] == SCREEN_EDGE_ACTION_LOCK_SCREEN); // taken before windowview
    CHECK(c.actions[SCREEN_EDGE_TOP_LEFT] == SCREEN_EDGE_ACTION_SHOW_DESKTOP);
    CHECK(c.delay_ms == 200 && c.reactivation_ms == 250); // cooldown never shorter than delay + 50
    CHECK(c.pushback == 0 && !c.all_screen_corners && c.remain_active_on_fullscreen);

    // Overview switched off, or its corner set to "none" (9): the top-left corner does nothing.
    screen_edges_config_from_kwinrc("[Plugins]\noverviewEnabled=false\n", &c);
    CHECK(c.actions[SCREEN_EDGE_TOP_LEFT] == SCREEN_EDGE_ACTION_NONE);
    screen_edges_config_from_kwinrc("[Effect-overview]\nBorderActivate=9\n", &c);
    CHECK(c.actions[SCREEN_EDGE_TOP_LEFT] == SCREEN_EDGE_ACTION_NONE);
    CHECK(screen_edge_action_from_name("ApplicationLauncher") == SCREEN_EDGE_ACTION_APPLICATION_LAUNCHER);
    CHECK(screen_edge_action_from_name("None") == SCREEN_EDGE_ACTION_NONE);
}

static void test_layout(void) {
    struct screen_edges_config c;
    screen_edges_config_defaults(&c);
    for (int i = 0; i < SCREEN_EDGE_COUNT; i++) c.actions[i] = SCREEN_EDGE_ACTION_SHOW_DESKTOP;
    struct screen_edges edges;
    screen_edges_init(&edges, &c);
    // Two displays side by side: no edge between them.
    const struct screen_edge_box two[] = {{0, 0, 1920, 1080}, {1920, 0, 1920, 1080}};
    screen_edges_set_displays(&edges, two, 2);
    CHECK(find_zone(&edges, SCREEN_EDGE_LEFT, 0, 500) != NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_RIGHT, 1919, 500) == NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_LEFT, 1920, 500) == NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_RIGHT, 3839, 500) != NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_TOP, 2500, 0) != NULL);
    // Edges stop 40 px short of the corners; corners are 8 px squares at every display's corners.
    CHECK(find_zone(&edges, SCREEN_EDGE_LEFT, 0, 20) == NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_TOP_LEFT, 0, 0) != NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_TOP_RIGHT, 1919, 0) != NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_BOTTOM_RIGHT, 3839, 1079) != NULL);

    // Without all-screen corners, corners only where the desktop's outer edges meet.
    c.all_screen_corners = false;
    screen_edges_set_config(&edges, &c);
    screen_edges_set_displays(&edges, two, 2);
    CHECK(find_zone(&edges, SCREEN_EDGE_TOP_RIGHT, 1919, 0) == NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_TOP_LEFT, 0, 0) != NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_TOP_RIGHT, 3839, 0) != NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_LEFT, 0, 50) != NULL);

    // Edges without an action are left out, so they never hold the pointer back.
    screen_edges_config_defaults(&c);
    screen_edges_set_config(&edges, &c);
    screen_edges_set_displays(&edges, two, 2);
    CHECK(find_zone(&edges, SCREEN_EDGE_LEFT, 0, 500) == NULL);
    CHECK(find_zone(&edges, SCREEN_EDGE_TOP_LEFT, 0, 0) != NULL);
}

static struct screen_edges_result at(struct screen_edges *edges, double x, double y, uint64_t now) {
    const struct screen_edges_input input = {.x = x, .y = y, .now_ms = now};
    return screen_edges_motion(edges, &input);
}

static void test_timing(void) {
    struct screen_edges_config c;
    screen_edges_config_defaults(&c);
    c.actions[SCREEN_EDGE_TOP_LEFT] = SCREEN_EDGE_ACTION_SHOW_DESKTOP;
    struct screen_edges edges;
    screen_edges_init(&edges, &c);
    const struct screen_edge_box one = {0, 0, 1920, 1080};
    screen_edges_set_displays(&edges, &one, 1);

    // Near the corner but not on its pixel: nothing.
    struct screen_edges_result r = at(&edges, 3, 3, 1000);
    CHECK(r.action == SCREEN_EDGE_ACTION_NONE && !r.push_back);
    // First push: held back by a pixel, no action.
    r = at(&edges, 0, 0, 1000);
    CHECK(r.action == SCREEN_EDGE_ACTION_NONE && r.push_back && r.push_x == 1 && r.push_y == 1);
    // Pushed again before the delay: still held back.
    r = at(&edges, 0, 0, 1040);
    CHECK(r.action == SCREEN_EDGE_ACTION_NONE && r.push_back);
    // Still pushing after the 75 ms delay: fires.
    r = at(&edges, 0.4, 0.7, 1080);
    CHECK(r.action == SCREEN_EDGE_ACTION_SHOW_DESKTOP && r.edge == SCREEN_EDGE_TOP_LEFT && r.push_back);
    // Within the cooldown it does not fire again, and holding still keeps the cooldown going.
    r = at(&edges, 0, 0, 1200);
    CHECK(r.action == SCREEN_EDGE_ACTION_NONE);
    r = at(&edges, 0, 0, 1400);
    CHECK(r.action == SCREEN_EDGE_ACTION_NONE);
    // After moving away and resting past the cooldown, a new push starts over.
    r = at(&edges, 500, 500, 1500);
    CHECK(r.action == SCREEN_EDGE_ACTION_NONE && !r.push_back);
    r = at(&edges, 0, 0, 2000);
    CHECK(r.action == SCREEN_EDGE_ACTION_NONE && r.push_back);
    r = at(&edges, 0, 0, 2100);
    CHECK(r.action == SCREEN_EDGE_ACTION_SHOW_DESKTOP);

    // A held button, a window being moved or a fullscreen window block the edge.
    struct screen_edges_input input = {.x = 0, .y = 0, .now_ms = 5000, .button_pressed = true};
    r = screen_edges_motion(&edges, &input);
    CHECK(r.action == SCREEN_EDGE_ACTION_NONE && !r.push_back);
    input = (struct screen_edges_input){.x = 0, .y = 0, .now_ms = 5000, .moving_window = true};
    CHECK(!screen_edges_motion(&edges, &input).push_back);
    input = (struct screen_edges_input){.x = 0, .y = 0, .now_ms = 5000, .fullscreen = true};
    CHECK(!screen_edges_motion(&edges, &input).push_back);

    // No pushback configured: fires at once.
    c.pushback = 0;
    screen_edges_init(&edges, &c);
    screen_edges_set_displays(&edges, &one, 1);
    r = at(&edges, 0, 0, 9000);
    CHECK(r.action == SCREEN_EDGE_ACTION_SHOW_DESKTOP && !r.push_back);
}

static void test_bottom_right_pushback(void) {
    struct screen_edges_config c;
    screen_edges_config_defaults(&c);
    c.actions[SCREEN_EDGE_BOTTOM_RIGHT] = SCREEN_EDGE_ACTION_LOCK_SCREEN;
    c.actions[SCREEN_EDGE_RIGHT] = SCREEN_EDGE_ACTION_KRUNNER;
    struct screen_edges edges;
    screen_edges_init(&edges, &c);
    const struct screen_edge_box one = {100, 50, 800, 600};
    screen_edges_set_displays(&edges, &one, 1);
    struct screen_edges_result r = at(&edges, 899.9, 649.9, 100);
    CHECK(r.push_back && r.push_x == 898 && r.push_y == 648);
    r = at(&edges, 899, 300, 100);
    CHECK(r.push_back && r.push_x == 898 && r.push_y == 300);
    CHECK(!strcmp(screen_edge_name(SCREEN_EDGE_BOTTOM_RIGHT), "bottom-right"));
}

int main(void) {
    test_config();
    test_layout();
    test_timing();
    test_bottom_right_pushback();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
