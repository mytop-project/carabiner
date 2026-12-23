// Pointer screen edges and hot corners as KWin has them (tracker #1017, piece E, item K13, pointer part):
// actions when the pointer is pushed against an outer edge or corner of the desktop.
//
// Pure logic: the edge layout, KWin's timing (delay, pushback, cooldown) and which action fires. main.c feeds
// it pointer positions and runs the action. Follows KWin v6.8.4 screenedge.cpp (ScreenEdges::recreateEdges,
// createVerticalEdge, createHorizontalEdge, Edge::triggersFor, Edge::check, Edge::canActivate,
// Edge::pushCursorBack, electricBorderAction, ScreenEdges::reconfigure). Touch edges are the tablet thread's
// (#1018) and are not here.
#ifndef MYTOP_SCREEN_EDGES_H
#define MYTOP_SCREEN_EDGES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// KWin's ElectricBorder order (kwin/src/effect/globals.h); the numbers are what effects store in BorderActivate.
enum screen_edge {
    SCREEN_EDGE_TOP,
    SCREEN_EDGE_TOP_RIGHT,
    SCREEN_EDGE_RIGHT,
    SCREEN_EDGE_BOTTOM_RIGHT,
    SCREEN_EDGE_BOTTOM,
    SCREEN_EDGE_BOTTOM_LEFT,
    SCREEN_EDGE_LEFT,
    SCREEN_EDGE_TOP_LEFT,
    SCREEN_EDGE_COUNT,
    SCREEN_EDGE_NONE,
};

// [ElectricBorders] actions (electricBorderAction), then effect reservations ([Effect-*] BorderActivate).
enum screen_edge_action {
    SCREEN_EDGE_ACTION_NONE,
    SCREEN_EDGE_ACTION_SHOW_DESKTOP,         // "ShowDesktop"
    SCREEN_EDGE_ACTION_LOCK_SCREEN,          // "LockScreen"
    SCREEN_EDGE_ACTION_KRUNNER,              // "KRunner"
    SCREEN_EDGE_ACTION_ACTIVITY_MANAGER,     // "ActivityManager"
    SCREEN_EDGE_ACTION_APPLICATION_LAUNCHER, // "ApplicationLauncher"
    SCREEN_EDGE_ACTION_OVERVIEW,             // [Effect-overview] BorderActivate (default: top-left)
    SCREEN_EDGE_ACTION_OVERVIEW_GRID,        // [Effect-overview] GridBorderActivate
    SCREEN_EDGE_ACTION_WINDOW_VIEW,          // [Effect-windowview] BorderActivate (Present Windows, this desktop)
    SCREEN_EDGE_ACTION_WINDOW_VIEW_ALL,      // [Effect-windowview] BorderActivateAll
    SCREEN_EDGE_ACTION_WINDOW_VIEW_CLASS,    // [Effect-windowview] BorderActivateClass
};

struct screen_edges_config {
    enum screen_edge_action actions[SCREEN_EDGE_COUNT];
    int delay_ms;          // [Windows] ElectricBorderDelay (75)
    int reactivation_ms;   // max(delay + 50, [Windows] ElectricBorderCooldown (350))
    int pushback;          // [Windows] ElectricBorderPushbackPixels (1); 0 fires at once
    bool all_screen_corners; // [Windows] ElectricBorderAllScreenCorner (true): corners at every display's corners
    bool remain_active_on_fullscreen; // [ScreenEdges] RemainActiveOnFullscreen (false)
    int corner_size;       // [ScreenEdges] TouchTarget (8): corners are this many pixels square
    int corner_offset;     // 40: edges stop this far from the corners
};

void screen_edges_config_defaults(struct screen_edges_config *config);
// Reads kwinrc. An action named in [ElectricBorders] wins over an effect reservation on the same edge, as an
// effect only takes an edge KWin's own action leaves free. Effects that kwinrc [Plugins] switches off
// (overviewEnabled=false, windowviewEnabled=false) reserve nothing. NULL `text` gives the defaults.
void screen_edges_config_from_kwinrc(const char *text, struct screen_edges_config *config);

enum screen_edge_action screen_edge_action_from_name(const char *name);

struct screen_edge_box {
    int x, y, width, height;
};

#define SCREEN_EDGES_MAX_ZONES 128

struct screen_edge_zone {
    enum screen_edge edge;
    struct screen_edge_box box;
    // KWin's Edge state: when this attempt started (m_lastReset), when it last fired (m_lastTrigger), where.
    bool has_reset, has_trigger;
    uint64_t last_reset_ms, last_trigger_ms;
    int triggered_x, triggered_y;
};

struct screen_edges {
    struct screen_edges_config config;
    struct screen_edge_zone zones[SCREEN_EDGES_MAX_ZONES];
    size_t zone_count;
};

void screen_edges_init(struct screen_edges *edges, const struct screen_edges_config *config);
// New settings; the layout is kept (call screen_edges_set_displays again if the corners changed).
void screen_edges_set_config(struct screen_edges *edges, const struct screen_edges_config *config);
// Lays out the edges for these displays, as ScreenEdges::recreateEdges: edges only where no other display
// continues, corners at the desktop's outer corners (or every display's, with all_screen_corners). Zones whose
// edge has no action are left out, so they never push the pointer back.
void screen_edges_set_displays(struct screen_edges *edges, const struct screen_edge_box *displays, size_t count);

struct screen_edges_input {
    double x, y;           // the pointer, in layout coordinates
    uint64_t now_ms;
    bool button_pressed;   // any pointer button is held
    bool moving_window;    // a window is being moved or resized with the pointer
    bool fullscreen;       // the focused window is fullscreen
};

struct screen_edges_result {
    enum screen_edge_action action; // SCREEN_EDGE_ACTION_NONE unless an edge fired
    enum screen_edge edge;
    bool push_back;                 // move the pointer to push_x, push_y (KWin's resistance)
    int push_x, push_y;
};

struct screen_edges_result screen_edges_motion(struct screen_edges *edges, const struct screen_edges_input *input);

const char *screen_edge_name(enum screen_edge edge);

#endif
