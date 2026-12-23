#include "screen_edges.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "kconfig_file.h"

// Rounds down without libm, so anything linking this file needs no -lm.
static int floor_int(double value) {
    const int whole = (int)value;
    return value < whole ? whole - 1 : whole;
}

// KWin's DISTANCE_RESET (screenedge.cpp): moving this far (Manhattan) from where an edge was hit starts over.
#define DISTANCE_RESET 30

void screen_edges_config_defaults(struct screen_edges_config *config) {
    *config = (struct screen_edges_config){
        .delay_ms = 75,
        .reactivation_ms = 350,
        .pushback = 1,
        .all_screen_corners = true,
        .remain_active_on_fullscreen = false,
        .corner_size = 8,
        .corner_offset = 40,
    };
    // overviewconfig.kcfg: BorderActivate defaults to ElectricTopLeft.
    config->actions[SCREEN_EDGE_TOP_LEFT] = SCREEN_EDGE_ACTION_OVERVIEW;
}

enum screen_edge_action screen_edge_action_from_name(const char *name) {
    if (!name) return SCREEN_EDGE_ACTION_NONE;
    if (!strcasecmp(name, "showdesktop")) return SCREEN_EDGE_ACTION_SHOW_DESKTOP;
    if (!strcasecmp(name, "lockscreen")) return SCREEN_EDGE_ACTION_LOCK_SCREEN;
    if (!strcasecmp(name, "krunner")) return SCREEN_EDGE_ACTION_KRUNNER;
    if (!strcasecmp(name, "activitymanager")) return SCREEN_EDGE_ACTION_ACTIVITY_MANAGER;
    if (!strcasecmp(name, "applicationlauncher")) return SCREEN_EDGE_ACTION_APPLICATION_LAUNCHER;
    return SCREEN_EDGE_ACTION_NONE;
}

static bool read_bool(const char *text, const char *group, const char *key, bool fallback) {
    char value[32];
    if (!kconfig_text_value(text, group, key, value, sizeof(value))) return fallback;
    if (!strcasecmp(value, "true") || !strcasecmp(value, "on") || !strcasecmp(value, "yes") || !strcmp(value, "1")) {
        return true;
    }
    if (!strcasecmp(value, "false") || !strcasecmp(value, "off") || !strcasecmp(value, "no") || !strcmp(value, "0")) {
        return false;
    }
    return fallback;
}

static int read_int(const char *text, const char *group, const char *key, int fallback, int low, int high) {
    char value[32];
    if (!kconfig_text_value(text, group, key, value, sizeof(value))) return fallback;
    char *end = NULL;
    const long number = strtol(value, &end, 10);
    if (end == value || *end || number < low || number > high) return fallback;
    return (int)number;
}

// A KConfig IntList ("7" or "1,7"): the edges listed get `action` where nothing else claimed them yet.
// Returns false when the key is missing, so the caller can keep a default.
static bool reserve_list(const char *text, const char *group, const char *key, enum screen_edge_action action,
        enum screen_edge_action actions[SCREEN_EDGE_COUNT], const bool claimed[SCREEN_EDGE_COUNT]) {
    char value[128];
    if (!kconfig_text_value(text, group, key, value, sizeof(value))) return false;
    const char *p = value;
    while (*p) {
        char *end = NULL;
        const long edge = strtol(p, &end, 10);
        if (end == p) break;
        if (edge >= 0 && edge < SCREEN_EDGE_COUNT && !claimed[edge]) actions[edge] = action;
        p = end;
        while (*p == ',' || *p == ' ') p++;
    }
    return true;
}

void screen_edges_config_from_kwinrc(const char *text, struct screen_edges_config *config) {
    screen_edges_config_defaults(config);
    if (!text) return;
    config->delay_ms = read_int(text, "Windows", "ElectricBorderDelay", 75, 0, 10000);
    const int cooldown = read_int(text, "Windows", "ElectricBorderCooldown", 350, 0, 10000);
    config->reactivation_ms = cooldown > config->delay_ms + 50 ? cooldown : config->delay_ms + 50;
    config->pushback = read_int(text, "Windows", "ElectricBorderPushbackPixels", 1, 0, 100);
    config->all_screen_corners = read_bool(text, "Windows", "ElectricBorderAllScreenCorner", true);
    config->remain_active_on_fullscreen = read_bool(text, "ScreenEdges", "RemainActiveOnFullscreen", false);
    config->corner_size = read_int(text, "ScreenEdges", "TouchTarget", 8, 1, 200);

    // KWin's own actions first (ScreenEdges::reconfigure), then what effects reserve on the edges left free.
    static const char *const names[SCREEN_EDGE_COUNT] = {
        "Top", "TopRight", "Right", "BottomRight", "Bottom", "BottomLeft", "Left", "TopLeft",
    };
    bool claimed[SCREEN_EDGE_COUNT] = {0};
    char value[64];
    for (int i = 0; i < SCREEN_EDGE_COUNT; i++) {
        config->actions[i] = SCREEN_EDGE_ACTION_NONE;
        if (kconfig_text_value(text, "ElectricBorders", names[i], value, sizeof(value))) {
            config->actions[i] = screen_edge_action_from_name(value);
            claimed[i] = config->actions[i] != SCREEN_EDGE_ACTION_NONE;
        }
    }
    if (read_bool(text, "Plugins", "overviewEnabled", true)) {
        // No BorderActivate key means the effect's default: the top-left corner.
        if (!reserve_list(text, "Effect-overview", "BorderActivate", SCREEN_EDGE_ACTION_OVERVIEW, config->actions,
                claimed) && !claimed[SCREEN_EDGE_TOP_LEFT]) {
            config->actions[SCREEN_EDGE_TOP_LEFT] = SCREEN_EDGE_ACTION_OVERVIEW;
        }
        for (int i = 0; i < SCREEN_EDGE_COUNT; i++) claimed[i] = config->actions[i] != SCREEN_EDGE_ACTION_NONE;
        reserve_list(text, "Effect-overview", "GridBorderActivate", SCREEN_EDGE_ACTION_OVERVIEW_GRID, config->actions,
            claimed);
    }
    if (read_bool(text, "Plugins", "windowviewEnabled", true)) {
        static const struct {
            const char *key;
            enum screen_edge_action action;
        } window_view[] = {
            {"BorderActivate", SCREEN_EDGE_ACTION_WINDOW_VIEW},
            {"BorderActivateAll", SCREEN_EDGE_ACTION_WINDOW_VIEW_ALL},
            {"BorderActivateClass", SCREEN_EDGE_ACTION_WINDOW_VIEW_CLASS},
        };
        for (size_t k = 0; k < sizeof(window_view) / sizeof(window_view[0]); k++) {
            for (int i = 0; i < SCREEN_EDGE_COUNT; i++) claimed[i] = config->actions[i] != SCREEN_EDGE_ACTION_NONE;
            reserve_list(text, "Effect-windowview", window_view[k].key, window_view[k].action, config->actions,
                claimed);
        }
    }
}

void screen_edges_init(struct screen_edges *edges, const struct screen_edges_config *config) {
    memset(edges, 0, sizeof(*edges));
    edges->config = *config;
}

void screen_edges_set_config(struct screen_edges *edges, const struct screen_edges_config *config) {
    edges->config = *config;
}

static bool same_box(struct screen_edge_box a, struct screen_edge_box b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

// isLeftScreen, isRightScreen, isTopScreen, isBottomScreen (screenedge.cpp).
static bool outer_side(const struct screen_edge_box *displays, size_t count, size_t index, struct screen_edge_box full,
        enum screen_edge side) {
    if (count == 1) return true;
    const struct screen_edge_box s = displays[index];
    if ((side == SCREEN_EDGE_LEFT && s.x == full.x) || (side == SCREEN_EDGE_TOP && s.y == full.y)
            || (side == SCREEN_EDGE_RIGHT && s.x + s.width == full.x + full.width)
            || (side == SCREEN_EDGE_BOTTOM && s.y + s.height == full.y + full.height)) {
        return true;
    }
    for (size_t i = 0; i < count; i++) {
        const struct screen_edge_box o = displays[i];
        if (i == index || same_box(o, s)) continue;
        const bool rows = s.y < o.y + o.height && s.y + s.height > o.y;
        const bool columns = s.x < o.x + o.width && s.x + s.width > o.x;
        if (side == SCREEN_EDGE_LEFT && rows && s.x == o.x + o.width) return false;
        if (side == SCREEN_EDGE_RIGHT && rows && s.x + s.width == o.x) return false;
        if (side == SCREEN_EDGE_TOP && columns && s.y == o.y + o.height) return false;
        if (side == SCREEN_EDGE_BOTTOM && columns && s.y + s.height == o.y) return false;
    }
    return true;
}

static void add_zone(struct screen_edges *edges, enum screen_edge edge, int x, int y, int width, int height) {
    if (edges->zone_count == SCREEN_EDGES_MAX_ZONES || width <= 0 || height <= 0) return;
    if (edges->config.actions[edge] == SCREEN_EDGE_ACTION_NONE) return;
    edges->zones[edges->zone_count++] = (struct screen_edge_zone){
        .edge = edge, .box = {x, y, width, height},
    };
}

static void add_vertical(struct screen_edges *edges, enum screen_edge border, struct screen_edge_box s, bool top,
        bool bottom) {
    const struct screen_edges_config *c = &edges->config;
    int y = s.y, height = s.height;
    const int x = border == SCREEN_EDGE_LEFT ? s.x : s.x + s.width - c->corner_size;
    if (!c->all_screen_corners && top) {
        height -= c->corner_offset;
        y += c->corner_offset;
        add_zone(edges, border == SCREEN_EDGE_LEFT ? SCREEN_EDGE_TOP_LEFT : SCREEN_EDGE_TOP_RIGHT, x, s.y,
            c->corner_size, c->corner_size);
    }
    if (!c->all_screen_corners && bottom) {
        height -= c->corner_offset;
        add_zone(edges, border == SCREEN_EDGE_LEFT ? SCREEN_EDGE_BOTTOM_LEFT : SCREEN_EDGE_BOTTOM_RIGHT, x,
            s.y + s.height - c->corner_size, c->corner_size, c->corner_size);
    }
    if (height <= c->corner_offset) return;
    if (c->all_screen_corners) {
        height -= 2 * c->corner_offset;
        y += c->corner_offset;
    }
    add_zone(edges, border, x, y, c->corner_size, height);
}

static void add_horizontal(struct screen_edges *edges, enum screen_edge border, struct screen_edge_box s, bool left,
        bool right) {
    const struct screen_edges_config *c = &edges->config;
    int x = s.x, width = s.width;
    if (!c->all_screen_corners && left) {
        x += c->corner_offset;
        width -= c->corner_offset;
    }
    if (!c->all_screen_corners && right) width -= c->corner_offset;
    if (width <= c->corner_offset) return;
    if (c->all_screen_corners) {
        width -= 2 * c->corner_offset;
        x += c->corner_offset;
    }
    const int y = border == SCREEN_EDGE_TOP ? s.y : s.y + s.height - c->corner_size;
    add_zone(edges, border, x, y, width, c->corner_size);
}

void screen_edges_set_displays(struct screen_edges *edges, const struct screen_edge_box *displays, size_t count) {
    edges->zone_count = 0;
    if (count == 0) return;
    struct screen_edge_box full = displays[0];
    for (size_t i = 1; i < count; i++) {
        const struct screen_edge_box d = displays[i];
        const int right = full.x + full.width > d.x + d.width ? full.x + full.width : d.x + d.width;
        const int bottom = full.y + full.height > d.y + d.height ? full.y + full.height : d.y + d.height;
        full.x = d.x < full.x ? d.x : full.x;
        full.y = d.y < full.y ? d.y : full.y;
        full.width = right - full.x;
        full.height = bottom - full.y;
    }
    const struct screen_edges_config *c = &edges->config;
    for (size_t i = 0; i < count; i++) {
        const struct screen_edge_box s = displays[i];
        if (s.width <= 0 || s.height <= 0) continue;
        const bool left = outer_side(displays, count, i, full, SCREEN_EDGE_LEFT);
        const bool right = outer_side(displays, count, i, full, SCREEN_EDGE_RIGHT);
        const bool top = outer_side(displays, count, i, full, SCREEN_EDGE_TOP);
        const bool bottom = outer_side(displays, count, i, full, SCREEN_EDGE_BOTTOM);
        if (left) add_vertical(edges, SCREEN_EDGE_LEFT, s, top, bottom);
        if (right) add_vertical(edges, SCREEN_EDGE_RIGHT, s, top, bottom);
        if (top) add_horizontal(edges, SCREEN_EDGE_TOP, s, left, right);
        if (bottom) add_horizontal(edges, SCREEN_EDGE_BOTTOM, s, left, right);
        if (c->all_screen_corners) {
            const int n = c->corner_size;
            add_zone(edges, SCREEN_EDGE_TOP_LEFT, s.x, s.y, n, n);
            add_zone(edges, SCREEN_EDGE_TOP_RIGHT, s.x + s.width - n, s.y, n, n);
            add_zone(edges, SCREEN_EDGE_BOTTOM_LEFT, s.x, s.y + s.height - n, n, n);
            add_zone(edges, SCREEN_EDGE_BOTTOM_RIGHT, s.x + s.width - n, s.y + s.height - n, n, n);
        }
    }
}

static bool is_left(enum screen_edge e) {
    return e == SCREEN_EDGE_LEFT || e == SCREEN_EDGE_TOP_LEFT || e == SCREEN_EDGE_BOTTOM_LEFT;
}
static bool is_right(enum screen_edge e) {
    return e == SCREEN_EDGE_RIGHT || e == SCREEN_EDGE_TOP_RIGHT || e == SCREEN_EDGE_BOTTOM_RIGHT;
}
static bool is_top(enum screen_edge e) {
    return e == SCREEN_EDGE_TOP || e == SCREEN_EDGE_TOP_LEFT || e == SCREEN_EDGE_TOP_RIGHT;
}
static bool is_bottom(enum screen_edge e) {
    return e == SCREEN_EDGE_BOTTOM || e == SCREEN_EDGE_BOTTOM_LEFT || e == SCREEN_EDGE_BOTTOM_RIGHT;
}

// Edge::triggersFor: inside the zone and on its outermost pixel row or column.
static bool triggers_for(const struct screen_edge_zone *zone, int x, int y) {
    const struct screen_edge_box b = zone->box;
    if (x < b.x || x >= b.x + b.width || y < b.y || y >= b.y + b.height) return false;
    if (is_left(zone->edge) && x != b.x) return false;
    if (is_right(zone->edge) && x != b.x + b.width - 1) return false;
    if (is_top(zone->edge) && y != b.y) return false;
    if (is_bottom(zone->edge) && y != b.y + b.height - 1) return false;
    return true;
}

static int manhattan(int ax, int ay, int bx, int by) {
    return abs(ax - bx) + abs(ay - by);
}

// Edge::canActivate.
static bool can_activate(struct screen_edges *edges, struct screen_edge_zone *zone, int x, int y, uint64_t now) {
    const struct screen_edges_config *c = &edges->config;
    if (!zone->has_reset || now - zone->last_reset_ms > (uint64_t)c->reactivation_ms) {
        zone->has_reset = true;
        zone->last_reset_ms = now;
        return false;
    }
    if (zone->has_trigger && now - zone->last_trigger_ms < (uint64_t)(c->reactivation_ms - c->delay_ms)) return false;
    if (now - zone->last_reset_ms < (uint64_t)c->delay_ms) return false;
    if (manhattan(x, y, zone->triggered_x, zone->triggered_y) > DISTANCE_RESET) return false;
    return true;
}

struct screen_edges_result screen_edges_motion(struct screen_edges *edges, const struct screen_edges_input *input) {
    struct screen_edges_result result = {.action = SCREEN_EDGE_ACTION_NONE, .edge = SCREEN_EDGE_NONE};
    const struct screen_edges_config *c = &edges->config;
    const int x = floor_int(input->x), y = floor_int(input->y);
    // Edge::activatesForPointer and isBlocked: nothing while a button is held or a window is being moved, and
    // nothing over a fullscreen window unless asked for.
    const bool blocked = input->button_pressed || input->moving_window
        || (input->fullscreen && !c->remain_active_on_fullscreen);
    for (size_t i = 0; i < edges->zone_count; i++) {
        struct screen_edge_zone *zone = &edges->zones[i];
        if (blocked || !triggers_for(zone, x, y)) {
            if (manhattan(x, y, zone->triggered_x, zone->triggered_y) > DISTANCE_RESET) zone->has_reset = false;
            continue;
        }
        const uint64_t now = input->now_ms;
        if (zone->has_trigger && now - zone->last_trigger_ms < (uint64_t)(c->reactivation_ms - c->delay_ms)) {
            // Still cooling down: the pointer has to rest for the whole time before the edge fires again.
            zone->last_trigger_ms = now;
            continue;
        }
        if (c->pushback <= 0 || can_activate(edges, zone, x, y, now)) {
            zone->has_trigger = true;
            zone->last_trigger_ms = now;
            zone->has_reset = false;
            zone->triggered_x = x;
            zone->triggered_y = y;
            result.action = c->actions[zone->edge];
            result.edge = zone->edge;
            // Edge::handle pushes the pointer back after an action too.
        } else {
            zone->triggered_x = x;
            zone->triggered_y = y;
        }
        if (c->pushback > 0) {
            result.push_back = true;
            result.push_x = x + (is_left(zone->edge) ? c->pushback : is_right(zone->edge) ? -c->pushback : 0);
            result.push_y = y + (is_top(zone->edge) ? c->pushback : is_bottom(zone->edge) ? -c->pushback : 0);
        }
        return result;
    }
    return result;
}

const char *screen_edge_name(enum screen_edge edge) {
    static const char *const names[SCREEN_EDGE_COUNT] = {
        "top", "top-right", "right", "bottom-right", "bottom", "bottom-left", "left", "top-left",
    };
    return edge < SCREEN_EDGE_COUNT ? names[edge] : "none";
}
