#include "touch_edges.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "kconfig_file.h"

static const char *const edge_keys[TOUCH_EDGE_COUNT] = {"Top", "Right", "Bottom", "Left"};

// KWin's ElectricBorder number for each side edge.
static int electric_border(enum touch_edge edge) {
    switch (edge) {
    case TOUCH_EDGE_TOP: return 0;
    case TOUCH_EDGE_RIGHT: return 2;
    case TOUCH_EDGE_BOTTOM: return 4;
    default: return 6;
    }
}

// Whether the IntList value of `group` / `key` names `edge`.
static bool list_has(const char *text, const char *group, const char *key, enum touch_edge edge) {
    char value[128];
    if (!kconfig_text_value(text, group, key, value, sizeof(value))) return false;
    const int wanted = electric_border(edge);
    for (char *token = strtok(value, ","); token; token = strtok(NULL, ",")) {
        char *end = NULL;
        const long number = strtol(token, &end, 10);
        if (end != token && number == wanted) return true;
    }
    return false;
}

void touch_edges_config_from_kwinrc(const char *text, struct touch_edges_config *config) {
    memset(config, 0, sizeof(*config));
    config->target = 8;
    config->corner_offset = 40;
    if (!text) return;
    char value[64];
    if (kconfig_text_value(text, "ScreenEdges", "TouchTarget", value, sizeof(value))) {
        const int target = atoi(value);
        if (target >= 1 && target <= 64) config->target = target;
    }
    for (int edge = 0; edge < TOUCH_EDGE_COUNT; edge++) {
        struct touch_edge_binding *binding = &config->edges[edge];
        if (kconfig_text_value(text, "TouchEdges", edge_keys[edge], value, sizeof(value))) {
            binding->action = screen_edge_action_from_name(value);
        }
        if (binding->action != SCREEN_EDGE_ACTION_NONE) continue;
        if (list_has(text, "TabBox", "TouchBorderActivate", edge)
                || list_has(text, "TabBox", "TouchBorderAlternativeActivate", edge)) {
            binding->window_switcher = true;
        } else if (list_has(text, "Effect-overview", "TouchBorderActivate", edge)) {
            binding->action = SCREEN_EDGE_ACTION_OVERVIEW;
        } else if (list_has(text, "Effect-overview", "GridTouchBorderActivate", edge)) {
            binding->action = SCREEN_EDGE_ACTION_OVERVIEW_GRID;
        } else if (list_has(text, "Effect-windowview", "TouchBorderActivate", edge)) {
            binding->action = SCREEN_EDGE_ACTION_WINDOW_VIEW;
        } else if (list_has(text, "Effect-windowview", "TouchBorderActivateAll", edge)) {
            binding->action = SCREEN_EDGE_ACTION_WINDOW_VIEW_ALL;
        } else if (list_has(text, "Effect-windowview", "TouchBorderActivateClass", edge)) {
            binding->action = SCREEN_EDGE_ACTION_WINDOW_VIEW_CLASS;
        }
    }
}

static bool bound(const struct touch_edge_binding *binding) {
    return binding->window_switcher || binding->action != SCREEN_EDGE_ACTION_NONE;
}

bool touch_edges_any_bound(const struct touch_edges_config *config) {
    for (int edge = 0; edge < TOUCH_EDGE_COUNT; edge++) {
        if (bound(&config->edges[edge])) return true;
    }
    return false;
}

void touch_edges_init(struct touch_edges *edges, const struct touch_edges_config *config) {
    memset(edges, 0, sizeof(*edges));
    edges->config = *config;
}

// The bound edge whose strip holds (x, y), or TOUCH_EDGE_COUNT.
static enum touch_edge edge_at(const struct touch_edges *edges, double x, double y,
        const struct touch_edges_display *display) {
    const double left = display->x, top = display->y;
    const double right = left + display->width, bottom = top + display->height;
    const double target = edges->config.target, offset = edges->config.corner_offset;
    const bool in_width = x >= left + offset && x < right - offset;
    const bool in_height = y >= top + offset && y < bottom - offset;
    if (in_width && y >= top && y < top + target && bound(&edges->config.edges[TOUCH_EDGE_TOP])) {
        return TOUCH_EDGE_TOP;
    }
    if (in_width && y < bottom && y >= bottom - target && bound(&edges->config.edges[TOUCH_EDGE_BOTTOM])) {
        return TOUCH_EDGE_BOTTOM;
    }
    if (in_height && x >= left && x < left + target && bound(&edges->config.edges[TOUCH_EDGE_LEFT])) {
        return TOUCH_EDGE_LEFT;
    }
    if (in_height && x < right && x >= right - target && bound(&edges->config.edges[TOUCH_EDGE_RIGHT])) {
        return TOUCH_EDGE_RIGHT;
    }
    return TOUCH_EDGE_COUNT;
}

bool touch_edges_down(struct touch_edges *edges, const void *device, int32_t id, double x, double y,
        const struct touch_edges_display *display) {
    edges->contacts++;
    if (edges->tracking) return true;          // KWin keeps every finger while one swipe runs
    if (edges->contacts != 1 || !display) return false;   // no multi-touch on screen edges
    const enum touch_edge edge = edge_at(edges, x, y, display);
    if (edge == TOUCH_EDGE_COUNT) return false;
    edges->tracking = true;
    edges->device = device;
    edges->id = id;
    edges->edge = edge;
    edges->start_x = x;
    edges->start_y = y;
    edges->distance = 0;
    return true;
}

static bool owns(const struct touch_edges *edges, const void *device, int32_t id) {
    return edges->tracking && edges->device == device && edges->id == id;
}

bool touch_edges_motion(struct touch_edges *edges, const void *device, int32_t id, double x, double y) {
    if (!edges->tracking) return false;
    if (!owns(edges, device, id)) return true;
    const double dx = x - edges->start_x, dy = y - edges->start_y;
    switch (edges->edge) {
    case TOUCH_EDGE_TOP: edges->distance = dy; break;      // swipe down from the top
    case TOUCH_EDGE_BOTTOM: edges->distance = -dy; break;  // up from the bottom
    case TOUCH_EDGE_LEFT: edges->distance = dx; break;     // right from the left
    default: edges->distance = -dx; break;                 // left from the right
    }
    return true;
}

bool touch_edges_up(struct touch_edges *edges, const void *device, int32_t id, struct touch_edge_binding *fired) {
    if (edges->contacts > 0) edges->contacts--;
    memset(fired, 0, sizeof(*fired));
    if (!edges->tracking) return false;
    if (!owns(edges, device, id)) return true;
    if (edges->distance >= TOUCH_EDGE_ACTIVATION_DISTANCE) *fired = edges->config.edges[edges->edge];
    edges->tracking = false;
    return true;
}

void touch_edges_cancel(struct touch_edges *edges) {
    edges->contacts = 0;
    edges->tracking = false;
}
