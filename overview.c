#include "overview.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_scene.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "kconfig_file.h"
#include "overview_layout.h"
#include "window_switcher.h"
#include "window_thumbnails.h"

#define MAX_THUMBS (3 * OVERVIEW_MAX_WINDOWS)
#define MAX_SLOTS (MAX_THUMBS + OVERVIEW_MAX_DESKTOPS * OVERVIEW_MAX_OUTPUTS)
#define SLOT_NONE SIZE_MAX

// Room under each window for its caption (WindowHeapDelegate's bottomMargin with a large icon).
enum { CAPTION_ROOM = 44, CAPTION_HEIGHT = 24, EDGE = 24, SEARCH_WIDTH = 400, SEARCH_HEIGHT = 34, GAP = 12 };

struct item {
    struct overview *overview;
    void *handle;
    struct wlr_surface *surface;
    struct wlr_box (*geometry)(void *handle);
    struct wlr_box box;
    unsigned desktop;
    uint32_t desktops; // 0: on every desktop
    size_t output;
    bool minimized, gone;
    char title[256], app_id[128];
};

enum slot_kind { SLOT_WINDOW, SLOT_DESKTOP };

struct slot {
    enum slot_kind kind;
    size_t item;
    unsigned desktop;
    struct wlr_box hit;
    bool selectable; // reachable with the keyboard
    struct window_thumbnail *thumb; // a window slot's picture, moved while it is dragged
};

struct background {
    struct overview *overview;
    bool gone;
};

struct overview {
    struct wl_event_loop *loop;
    struct wlr_scene_tree *layer, *root, *frame;
    struct overview_callbacks callbacks;
    enum overview_mode mode;
    struct item items[OVERVIEW_MAX_WINDOWS];
    size_t item_count;
    struct overview_output outputs[OVERVIEW_MAX_OUTPUTS];
    size_t output_count;
    struct overview_desktops desktops;
    bool ignore_minimized;
    char app[128], filter[128];
    struct window_thumbnail *thumbs[MAX_THUMBS];
    size_t thumb_count;
    struct slot slots[MAX_SLOTS];
    size_t slot_count, selected, pressed;
    uint32_t pressed_button;
    bool pressed_background;
    bool navigated; // the arrow keys moved the selection: Space then activates, as in KDE's heap
    // A window thumbnail pressed with the left button, and dragged once the pointer has moved far enough.
    bool dragging;
    double press_x, press_y;
    struct wlr_box drag_origin;
    struct background backgrounds[OVERVIEW_MAX_OUTPUTS];
    struct wl_event_source *idle;
};

/* ---- Pure helpers ---- */

static bool contains_folded(const char *text, const char *needle) {
    if (!text) return false;
    const size_t n = strlen(needle), length = strnlen(text, 1024);
    for (size_t i = 0; i + n <= length; i++) {
        size_t j = 0;
        while (j < n) {
            unsigned char a = (unsigned char)text[i + j], b = (unsigned char)needle[j];
            if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
            if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
            if (a != b) break;
            j++;
        }
        if (j == n) return true;
    }
    return false;
}

bool overview_drag_started(double press_x, double press_y, double x, double y) {
    const double dx = x - press_x, dy = y - press_y;
    return dx * dx + dy * dy > 8.0 * 8.0;
}

bool overview_text_matches(const char *title, const char *app_id, const char *filter) {
    if (!filter || !*filter) return true;
    return contains_folded(title, filter) || contains_folded(app_id, filter);
}

size_t overview_next(const struct wlr_box *boxes, size_t count, size_t from, int dx, int dy) {
    if (from >= count) return count ? 0 : count;
    const double fx = boxes[from].x + boxes[from].width / 2.0, fy = boxes[from].y + boxes[from].height / 2.0;
    size_t best = count;
    double best_cost = INFINITY;
    for (size_t i = 0; i < count; i++) {
        if (i == from) continue;
        const double cx = boxes[i].x + boxes[i].width / 2.0, cy = boxes[i].y + boxes[i].height / 2.0;
        const double along = dx ? (cx - fx) * dx : (cy - fy) * dy;
        const double across = dx ? fabs(cy - fy) : fabs(cx - fx);
        if (along <= 1) continue;
        const double cost = along + 2 * across;
        if (cost < best_cost) {
            best_cost = cost;
            best = i;
        }
    }
    return best;
}

void overview_grid_shape(unsigned count, unsigned rows, unsigned *columns, unsigned *rows_out) {
    if (!count) count = 1;
    if (!rows) rows = 1;
    if (rows > count) rows = count;
    *columns = (count + rows - 1) / rows;
    *rows_out = (count + *columns - 1) / *columns;
}

bool overview_edit_text(char *text, size_t size, uint32_t codepoint) {
    size_t length = strnlen(text, size);
    if (!codepoint) {
        if (!length) return false;
        do {
            length--;
        } while (length && ((unsigned char)text[length] & 0xc0) == 0x80);
        text[length] = '\0';
        return true;
    }
    if (codepoint < 0x20 || codepoint == 0x7f || (codepoint >= 0x80 && codepoint < 0xa0) || codepoint > 0x10ffff
            || (codepoint >= 0xd800 && codepoint <= 0xdfff)) {
        return false;
    }
    char utf8[4];
    size_t n;
    if (codepoint < 0x80) {
        utf8[0] = (char)codepoint;
        n = 1;
    } else if (codepoint < 0x800) {
        utf8[0] = (char)(0xc0 | (codepoint >> 6));
        utf8[1] = (char)(0x80 | (codepoint & 0x3f));
        n = 2;
    } else if (codepoint < 0x10000) {
        utf8[0] = (char)(0xe0 | (codepoint >> 12));
        utf8[1] = (char)(0x80 | ((codepoint >> 6) & 0x3f));
        utf8[2] = (char)(0x80 | (codepoint & 0x3f));
        n = 3;
    } else {
        utf8[0] = (char)(0xf0 | (codepoint >> 18));
        utf8[1] = (char)(0x80 | ((codepoint >> 12) & 0x3f));
        utf8[2] = (char)(0x80 | ((codepoint >> 6) & 0x3f));
        utf8[3] = (char)(0x80 | (codepoint & 0x3f));
        n = 4;
    }
    if (length + n + 1 > size) return false;
    memcpy(text + length, utf8, n);
    text[length + n] = '\0';
    return true;
}

/* ---- Scene ---- */

static const float BACKDROP[4] = {0.075f, 0.082f, 0.090f, 1.0f};
static const float DESKTOP_BACKGROUND[4] = {0.16f, 0.176f, 0.192f, 1.0f};
static const float HIGHLIGHT_EDGE[4] = {0.239f, 0.682f, 0.914f, 1.0f};
static const float HIGHLIGHT_FILL[4] = {0.0598f, 0.1705f, 0.2285f, 0.25f}; // premultiplied
static const float WALLPAPER_DIM[4] = {0.0f, 0.0f, 0.0f, 0.55f};

static bool overview_open_now(const struct overview *overview) {
    return overview->mode != OVERVIEW_CLOSED;
}

static void clear_scene(struct overview *overview) {
    for (size_t i = 0; i < overview->thumb_count; i++) window_thumbnail_destroy(overview->thumbs[i]);
    overview->thumb_count = 0;
    overview->slot_count = 0;
    overview->pressed = SLOT_NONE;
    overview->pressed_background = false;
    overview->dragging = false;
    if (overview->root) wlr_scene_node_destroy(&overview->root->node);
    overview->root = overview->frame = NULL;
}

static struct wlr_box item_geometry(void *data) {
    struct item *item = data;
    return item->geometry ? item->geometry(item->handle) : (struct wlr_box){0};
}

static void build_later(struct overview *overview);

static void background_gone(void *data) {
    struct background *background = data;
    background->gone = true;
    build_later(background->overview);
}

static void item_gone(void *data) {
    struct item *item = data;
    item->gone = true;
    build_later(item->overview);
}

static struct window_thumbnail *add_thumbnail(struct overview *overview, struct wlr_scene_tree *parent,
        struct item *item, struct wlr_box box) {
    if (overview->thumb_count == MAX_THUMBS || item->gone || box.width < 1 || box.height < 1) return NULL;
    const struct window_thumbnail_source source = {
        .surface = item->surface, .geometry = item_geometry, .gone = item_gone, .data = item};
    struct window_thumbnail *thumb = window_thumbnail_create(parent, &source);
    if (!thumb) return NULL;
    overview->thumbs[overview->thumb_count++] = thumb;
    // The layout already chose the size, so a small window may grow to it (KDE's minimum length).
    window_thumbnail_place(thumb, box, true);
    return thumb;
}

static struct slot *add_slot(struct overview *overview, enum slot_kind kind, size_t item, unsigned desktop,
        struct wlr_box hit, bool selectable) {
    if (overview->slot_count == MAX_SLOTS) return NULL;
    struct slot *slot = &overview->slots[overview->slot_count++];
    *slot = (struct slot){.kind = kind, .item = item, .desktop = desktop, .hit = hit, .selectable = selectable};
    return slot;
}

static void add_rect(struct wlr_scene_tree *parent, struct wlr_box box, const float color[4]) {
    if (box.width < 1 || box.height < 1) return;
    struct wlr_scene_rect *rect = wlr_scene_rect_create(parent, box.width, box.height, color);
    if (rect) wlr_scene_node_set_position(&rect->node, box.x, box.y);
}

static void add_outline(struct wlr_scene_tree *parent, struct wlr_box box, int width, const float color[4]) {
    add_rect(parent, (struct wlr_box){box.x - width, box.y - width, box.width + 2 * width, width}, color);
    add_rect(parent, (struct wlr_box){box.x - width, box.y + box.height, box.width + 2 * width, width}, color);
    add_rect(parent, (struct wlr_box){box.x - width, box.y, width, box.height}, color);
    add_rect(parent, (struct wlr_box){box.x + box.width, box.y, width, box.height}, color);
}

static bool text_pass_pointer(struct wlr_scene_buffer *buffer, double *x, double *y) {
    (void)buffer;
    (void)x;
    (void)y;
    return false;
}

static void add_text(struct wlr_scene_tree *parent, const char *text, struct wlr_box box, double scale,
        bool centered, bool field, bool dim) {
    struct wlr_buffer *pixels = switcher_text_buffer(text, box.width, box.height, scale, centered, field, dim);
    if (!pixels) return;
    struct wlr_scene_buffer *node = wlr_scene_buffer_create(parent, pixels);
    wlr_buffer_drop(pixels);
    if (!node) return;
    node->point_accepts_input = text_pass_pointer;
    wlr_scene_buffer_set_dest_size(node, box.width, box.height);
    wlr_scene_node_set_position(&node->node, box.x, box.y);
}

static bool item_on(const struct item *item, unsigned desktop) {
    return !item->desktops || (desktop < 32 && (item->desktops & (1u << desktop)));
}

static bool item_in_mode(const struct overview *overview, const struct item *item) {
    if (item->gone || (overview->ignore_minimized && item->minimized)) return false;
    switch (overview->mode) {
    case OVERVIEW_OVERVIEW:
    case OVERVIEW_PRESENT:
        if (!item_on(item, overview->desktops.current)) return false;
        break;
    case OVERVIEW_PRESENT_CLASS:
        if (!overview->app[0] || strcmp(item->app_id, overview->app)) return false;
        break;
    case OVERVIEW_PRESENT_ALL:
    case OVERVIEW_GRID:
    case OVERVIEW_CLOSED:
        break;
    }
    return overview->mode == OVERVIEW_GRID || overview_text_matches(item->title, item->app_id, overview->filter);
}

static struct wlr_box clip_box(struct wlr_box box, struct wlr_box bounds) {
    struct wlr_box out;
    return wlr_box_intersection(&out, &box, &bounds) ? out : (struct wlr_box){0};
}

// One desktop drawn small: its background and its windows on this output at their real places, the most
// recently used on top. `windows` adds each window as a clickable slot (Grid View).
static void add_desktop(struct overview *overview, size_t output, unsigned desktop, struct wlr_box cell,
        bool windows) {
    const struct overview_output *o = &overview->outputs[output];
    add_rect(overview->root, cell, DESKTOP_BACKGROUND);
    add_slot(overview, SLOT_DESKTOP, SLOT_NONE, desktop, cell, true);
    if (desktop == overview->desktops.current) add_outline(overview->root, cell, 2, HIGHLIGHT_EDGE);
    const double s = (double)cell.width / o->box.width;
    for (size_t k = overview->item_count; k-- > 0;) {
        struct item *item = &overview->items[k];
        if (item->gone || item->minimized || !item_on(item, desktop) || item->output != output) continue;
        const struct wlr_box box = clip_box((struct wlr_box){
            cell.x + (int)lround((item->box.x - o->box.x) * s), cell.y + (int)lround((item->box.y - o->box.y) * s),
            (int)lround(item->box.width * s), (int)lround(item->box.height * s)}, cell);
        struct window_thumbnail *thumb = add_thumbnail(overview, overview->root, item, box);
        if (thumb && windows) {
            struct slot *slot = add_slot(overview, SLOT_WINDOW, k, desktop, window_thumbnail_box(thumb), false);
            if (slot) slot->thumb = thumb;
        }
    }
}

static int build_desktop_bar(struct overview *overview, size_t output) {
    const struct overview_output *o = &overview->outputs[output];
    const unsigned n = overview->desktops.count;
    int bar = (int)lround(o->box.height * 0.14);
    bar = bar < 60 ? 60 : bar > 200 ? 200 : bar;
    int cell_h = bar - 8, cell_w = (int)lround((double)cell_h * o->box.width / o->box.height);
    const int room = o->box.width - 2 * EDGE - (int)(n - 1) * GAP;
    if ((int)n * cell_w > room && n) {
        cell_w = room / (int)n;
        cell_h = (int)lround((double)cell_w * o->box.height / o->box.width);
    }
    if (cell_w < 8 || cell_h < 8) return o->box.y + EDGE;
    const int total = (int)n * cell_w + (int)(n - 1) * GAP;
    const int x0 = o->box.x + (o->box.width - total) / 2, y = o->box.y + 16;
    for (unsigned d = 0; d < n; d++) {
        add_desktop(overview, output, d, (struct wlr_box){x0 + (int)d * (cell_w + GAP), y, cell_w, cell_h}, false);
    }
    return y + cell_h + 16;
}

static void build_heap(struct overview *overview, size_t output, int top) {
    const struct overview_output *o = &overview->outputs[output];
    size_t ids[OVERVIEW_MAX_WINDOWS], n = 0;
    struct overview_rect natural[OVERVIEW_MAX_WINDOWS], placed[OVERVIEW_MAX_WINDOWS];
    for (size_t k = 0; k < overview->item_count; k++) {
        struct item *item = &overview->items[k];
        if (item->output != output || !item_in_mode(overview, item)) continue;
        ids[n] = k;
        natural[n] = (struct overview_rect){item->box.x, item->box.y, item->box.width, item->box.height};
        n++;
    }
    const struct overview_rect area = {o->box.x + EDGE, top, o->box.width - 2 * EDGE,
        o->box.y + o->box.height - EDGE - top};
    if (!n) {
        if (overview->filter[0] && area.height > CAPTION_HEIGHT) {
            add_text(overview->root, "No matches", (struct wlr_box){(int)area.x, (int)(area.y + area.height / 2),
                (int)area.width, CAPTION_HEIGHT}, o->scale, true, false, true);
        }
        return;
    }
    if (!overview_layout(area, natural, n, CAPTION_ROOM, placed)) return;
    for (size_t i = 0; i < n; i++) {
        struct item *item = &overview->items[ids[i]];
        const struct wlr_box box = {(int)lround(placed[i].x), (int)lround(placed[i].y),
            (int)lround(placed[i].width), (int)lround(placed[i].height)};
        struct window_thumbnail *thumb = add_thumbnail(overview, overview->root, item, box);
        if (!thumb) continue;
        const struct wlr_box drawn = window_thumbnail_box(thumb);
        int caption_w = drawn.width < 120 ? 120 : drawn.width > 480 ? 480 : drawn.width;
        const struct wlr_box caption = {drawn.x + (drawn.width - caption_w) / 2, drawn.y + drawn.height + 6,
            caption_w, CAPTION_HEIGHT};
        add_text(overview->root, item->title[0] ? item->title : item->app_id[0] ? item->app_id : "Untitled window",
            caption, o->scale, true, false, false);
        const int left = caption.x < drawn.x ? caption.x : drawn.x;
        const int right = caption.x + caption.width > drawn.x + drawn.width
            ? caption.x + caption.width : drawn.x + drawn.width;
        struct slot *slot = add_slot(overview, SLOT_WINDOW, ids[i], item->desktop,
            (struct wlr_box){left, drawn.y, right - left, caption.y + caption.height - drawn.y}, true);
        if (slot) slot->thumb = thumb;
    }
}

static void build_grid(struct overview *overview, size_t output) {
    const struct overview_output *o = &overview->outputs[output];
    unsigned columns, rows;
    overview_grid_shape(overview->desktops.count, overview->desktops.rows, &columns, &rows);
    const int avail_w = o->box.width - 2 * EDGE - (int)(columns - 1) * GAP * 2;
    const int avail_h = o->box.height - 2 * EDGE - (int)(rows - 1) * GAP * 2;
    if (avail_w < (int)columns * 8 || avail_h < (int)rows * 8) return;
    int cell_w = avail_w / (int)columns, cell_h = (int)lround((double)cell_w * o->box.height / o->box.width);
    if (cell_h * (int)rows > avail_h) {
        cell_h = avail_h / (int)rows;
        cell_w = (int)lround((double)cell_h * o->box.width / o->box.height);
    }
    const int total_w = (int)columns * cell_w + (int)(columns - 1) * GAP * 2;
    const int total_h = (int)rows * cell_h + (int)(rows - 1) * GAP * 2;
    const int x0 = o->box.x + (o->box.width - total_w) / 2, y0 = o->box.y + (o->box.height - total_h) / 2;
    for (unsigned d = 0; d < overview->desktops.count; d++) {
        const unsigned row = d / columns, column = d % columns;
        add_desktop(overview, output, d, (struct wlr_box){x0 + (int)column * (cell_w + 2 * GAP),
            y0 + (int)row * (cell_h + 2 * GAP), cell_w, cell_h}, true);
    }
}

static void update_frame(struct overview *overview) {
    if (!overview->frame) return;
    struct wlr_scene_node *child, *next;
    wl_list_for_each_safe(child, next, &overview->frame->children, link) wlr_scene_node_destroy(child);
    if (overview->selected >= overview->slot_count) return;
    struct wlr_box box = overview->slots[overview->selected].hit;
    box.x -= 6;
    box.y -= 6;
    box.width += 12;
    box.height += 12;
    add_rect(overview->frame, box, HIGHLIGHT_FILL);
    add_outline(overview->frame, box, 2, HIGHLIGHT_EDGE);
}

static size_t slot_for_item(const struct overview *overview, size_t item) {
    for (size_t i = 0; i < overview->slot_count; i++) {
        if (overview->slots[i].kind == SLOT_WINDOW && overview->slots[i].item == item) return i;
    }
    return SLOT_NONE;
}

static size_t slot_for_desktop(const struct overview *overview, unsigned desktop) {
    for (size_t i = 0; i < overview->slot_count; i++) {
        if (overview->slots[i].kind == SLOT_DESKTOP && overview->slots[i].desktop == desktop) return i;
    }
    return SLOT_NONE;
}

static void build(struct overview *overview) {
    // Keep the selection on the same window or desktop across rebuilds.
    size_t keep_item = SLOT_NONE;
    unsigned keep_desktop = UINT32_MAX;
    if (overview->selected < overview->slot_count) {
        const struct slot *slot = &overview->slots[overview->selected];
        if (slot->kind == SLOT_WINDOW) keep_item = slot->item;
        else keep_desktop = slot->desktop;
    }
    clear_scene(overview);
    overview->selected = SLOT_NONE;
    overview->root = wlr_scene_tree_create(overview->layer);
    if (!overview->root) return;
    for (size_t i = 0; i < overview->output_count; i++) {
        const struct overview_output *o = &overview->outputs[i];
        add_rect(overview->root, o->box, BACKDROP);
        // The wallpaper, dimmed, from the shell's own buffers (blurred once piece F offers its blur here).
        struct background *background = &overview->backgrounds[i];
        if (o->background && !background->gone && overview->thumb_count < MAX_THUMBS) {
            const struct window_thumbnail_source source = {
                .surface = o->background, .gone = background_gone, .data = background};
            struct window_thumbnail *thumb = window_thumbnail_create(overview->root, &source);
            if (thumb) {
                overview->thumbs[overview->thumb_count++] = thumb;
                window_thumbnail_place(thumb, o->background_box, true);
            }
        }
        add_rect(overview->root, o->box, WALLPAPER_DIM);
    }
    // The selection frame sits under the thumbnails, so only its edge shows around them.
    overview->frame = wlr_scene_tree_create(overview->root);
    for (size_t i = 0; i < overview->output_count; i++) {
        const struct overview_output *o = &overview->outputs[i];
        if (overview->mode == OVERVIEW_GRID) {
            build_grid(overview, i);
            continue;
        }
        int top = o->box.y + 16;
        if (overview->mode == OVERVIEW_OVERVIEW) top = build_desktop_bar(overview, i);
        const int search_w = o->box.width - 2 * EDGE < SEARCH_WIDTH ? o->box.width - 2 * EDGE : SEARCH_WIDTH;
        add_text(overview->root, overview->filter[0] ? overview->filter : "Type to search",
            (struct wlr_box){o->box.x + (o->box.width - search_w) / 2, top, search_w, SEARCH_HEIGHT},
            o->scale, false, true, !overview->filter[0]);
        build_heap(overview, i, top + SEARCH_HEIGHT + 16);
    }
    if (keep_item != SLOT_NONE) overview->selected = slot_for_item(overview, keep_item);
    else if (keep_desktop != UINT32_MAX) overview->selected = slot_for_desktop(overview, keep_desktop);
    if (overview->mode == OVERVIEW_GRID && overview->selected == SLOT_NONE) {
        overview->selected = slot_for_desktop(overview, overview->desktops.current);
    }
    update_frame(overview);
}

static void build_idle(void *data) {
    struct overview *overview = data;
    overview->idle = NULL;
    if (overview_open_now(overview)) build(overview);
}

static void build_later(struct overview *overview) {
    if (!overview_open_now(overview) || overview->idle) return;
    overview->idle = wl_event_loop_add_idle(overview->loop, build_idle, overview);
}

/* ---- Life cycle ---- */

struct overview *overview_create(struct wl_event_loop *loop, struct wlr_scene_tree *layer,
        const struct overview_callbacks *callbacks) {
    if (!loop || !layer || !callbacks) return NULL;
    struct overview *overview = calloc(1, sizeof(*overview));
    if (!overview) return NULL;
    overview->loop = loop;
    overview->layer = layer;
    overview->callbacks = *callbacks;
    overview->selected = overview->pressed = SLOT_NONE;
    return overview;
}

void overview_destroy(struct overview *overview) {
    if (!overview) return;
    if (overview->idle) wl_event_source_remove(overview->idle);
    clear_scene(overview);
    free(overview);
}

static void copy_text(char *out, size_t size, const char *text) {
    snprintf(out, size, "%s", text ? text : "");
}

static size_t output_for(const struct overview *overview, struct wlr_box box) {
    size_t best = 0;
    long long best_area = -1;
    for (size_t i = 0; i < overview->output_count; i++) {
        struct wlr_box overlap;
        const long long area = wlr_box_intersection(&overlap, &box, &overview->outputs[i].box)
            ? (long long)overlap.width * overlap.height : 0;
        if (area > best_area) {
            best_area = area;
            best = i;
        }
    }
    return best;
}

bool overview_open(struct overview *overview, enum overview_mode mode, const struct overview_window *windows,
        size_t count, const struct overview_output *outputs, size_t output_count, struct overview_desktops desktops,
        const char *current_app) {
    if (!overview || mode == OVERVIEW_CLOSED || !output_count) return false;
    // New windows, new item indices: drop the old scene and selection before the arrays change.
    clear_scene(overview);
    overview->selected = SLOT_NONE;
    overview->navigated = false;
    if (overview->mode != mode) overview->filter[0] = '\0';
    overview->mode = mode;
    overview->output_count = 0;
    for (size_t i = 0; i < output_count && overview->output_count < OVERVIEW_MAX_OUTPUTS; i++) {
        if (outputs[i].box.width < 64 || outputs[i].box.height < 64) continue;
        overview->outputs[overview->output_count++] = outputs[i];
    }
    if (!overview->output_count) {
        overview_close(overview);
        return false;
    }
    for (size_t i = 0; i < OVERVIEW_MAX_OUTPUTS; i++) {
        overview->backgrounds[i] = (struct background){.overview = overview};
    }
    overview->desktops = desktops;
    if (overview->desktops.count < 1) overview->desktops.count = 1;
    if (overview->desktops.count > OVERVIEW_MAX_DESKTOPS) overview->desktops.count = OVERVIEW_MAX_DESKTOPS;
    copy_text(overview->app, sizeof(overview->app), current_app);
    overview->item_count = 0;
    for (size_t i = 0; i < count && overview->item_count < OVERVIEW_MAX_WINDOWS; i++) {
        if (!windows[i].surface || windows[i].box.width < 1 || windows[i].box.height < 1) continue;
        struct item *item = &overview->items[overview->item_count++];
        *item = (struct item){.overview = overview, .handle = windows[i].handle, .surface = windows[i].surface,
            .geometry = windows[i].geometry, .box = windows[i].box, .desktop = windows[i].desktop,
            .desktops = windows[i].desktops, .minimized = windows[i].minimized};
        copy_text(item->title, sizeof(item->title), windows[i].title);
        copy_text(item->app_id, sizeof(item->app_id), windows[i].app_id);
        item->output = output_for(overview, item->box);
    }
    // [Effect-overview] / [Effect-windowview] IgnoreMinimized, default false in both.
    overview->ignore_minimized = false;
    char path[4096], value[16];
    if (kconfig_config_path("kwinrc", path, sizeof(path))
            && kconfig_file_value(path, mode == OVERVIEW_OVERVIEW || mode == OVERVIEW_GRID
                ? "Effect-overview" : "Effect-windowview", "IgnoreMinimized", value, sizeof(value))) {
        overview->ignore_minimized = !strcasecmp(value, "true") || !strcmp(value, "1");
    }
    build(overview);
    return true;
}

void overview_close(struct overview *overview) {
    if (!overview || !overview_open_now(overview)) return;
    overview->mode = OVERVIEW_CLOSED;
    overview->filter[0] = '\0';
    overview->selected = SLOT_NONE;
    if (overview->idle) {
        wl_event_source_remove(overview->idle);
        overview->idle = NULL;
    }
    clear_scene(overview);
    overview->item_count = 0;
    if (overview->callbacks.closed) overview->callbacks.closed(overview->callbacks.data);
}

enum overview_mode overview_current_mode(const struct overview *overview) {
    return overview ? overview->mode : OVERVIEW_CLOSED;
}

void overview_forget(struct overview *overview, void *window) {
    if (!overview || !overview_open_now(overview)) return;
    for (size_t i = 0; i < overview->item_count; i++) {
        if (overview->items[i].handle == window && !overview->items[i].gone) {
            overview->items[i].gone = true;
            build_later(overview);
        }
    }
}

/* ---- Input ---- */

static size_t slot_at(const struct overview *overview, double x, double y) {
    for (size_t i = overview->slot_count; i-- > 0;) {
        const struct wlr_box *hit = &overview->slots[i].hit;
        if (x >= hit->x && y >= hit->y && x < hit->x + hit->width && y < hit->y + hit->height) return i;
    }
    return SLOT_NONE;
}

// Acts on a slot. Every path that calls back does so last: the callback may close or rebuild the overview.
static void choose(struct overview *overview, size_t index) {
    if (index >= overview->slot_count) return;
    const struct slot slot = overview->slots[index];
    struct overview_callbacks callbacks = overview->callbacks;
    if (slot.kind == SLOT_WINDOW) {
        struct item *item = &overview->items[slot.item];
        if (item->gone) return;
        void *handle = item->handle;
        overview_close(overview);
        if (callbacks.activate) callbacks.activate(callbacks.data, handle);
        return;
    }
    if (overview->mode == OVERVIEW_OVERVIEW) {
        if (callbacks.select_desktop) callbacks.select_desktop(callbacks.data, slot.desktop, true);
        return;
    }
    overview_close(overview);
    if (callbacks.select_desktop) callbacks.select_desktop(callbacks.data, slot.desktop, false);
}

static size_t desktop_slot_at(const struct overview *overview, double x, double y) {
    for (size_t i = overview->slot_count; i-- > 0;) {
        const struct wlr_box *hit = &overview->slots[i].hit;
        if (overview->slots[i].kind == SLOT_DESKTOP && x >= hit->x && y >= hit->y
                && x < hit->x + hit->width && y < hit->y + hit->height) {
            return i;
        }
    }
    return SLOT_NONE;
}

// Dragging a window (WindowHeapDelegate's DragHandler): its thumbnail follows the pointer and the desktop under
// it is highlighted as the drop target.
static bool drag_motion(struct overview *overview, double x, double y) {
    if (overview->pressed >= overview->slot_count || overview->pressed_button != 0x110) return false;
    struct slot *slot = &overview->slots[overview->pressed];
    if (slot->kind != SLOT_WINDOW || !slot->thumb) return false;
    if (!overview->dragging) {
        if (!overview_drag_started(overview->press_x, overview->press_y, x, y)) return false;
        overview->dragging = true;
        overview->drag_origin = window_thumbnail_box(slot->thumb);
        window_thumbnail_raise(slot->thumb);
    }
    struct wlr_box box = overview->drag_origin;
    box.x += (int)lround(x - overview->press_x);
    box.y += (int)lround(y - overview->press_y);
    window_thumbnail_place(slot->thumb, box, true);
    overview->selected = desktop_slot_at(overview, x, y);
    update_frame(overview);
    return true;
}

void overview_pointer_motion(struct overview *overview, double x, double y) {
    if (!overview || !overview_open_now(overview)) return;
    if (drag_motion(overview, x, y)) return;
    const size_t hit = slot_at(overview, x, y);
    if (hit == overview->selected) return;
    // Hovering empty space keeps a keyboard selection, as KDE's heap does.
    if (hit == SLOT_NONE && overview->selected != SLOT_NONE && overview->slots[overview->selected].selectable) return;
    overview->selected = hit;
    update_frame(overview);
}

void overview_pointer_button(struct overview *overview, double x, double y, uint32_t button, bool pressed) {
    if (!overview || !overview_open_now(overview)) return;
    enum { LEFT = 0x110, MIDDLE = 0x112 };
    const size_t hit = slot_at(overview, x, y);
    if (pressed) {
        overview->pressed = hit;
        overview->pressed_button = button;
        overview->pressed_background = hit == SLOT_NONE;
        overview->press_x = x;
        overview->press_y = y;
        overview->dragging = false;
        return;
    }
    if (button != overview->pressed_button) return;
    const size_t was = overview->pressed;
    const bool background = overview->pressed_background;
    overview->pressed = SLOT_NONE;
    overview->pressed_background = false;
    if (overview->dragging && was < overview->slot_count) {
        // A drop on another desktop moves the window there; anywhere else it goes back to its place.
        overview->dragging = false;
        struct item *item = &overview->items[overview->slots[was].item];
        const size_t target = desktop_slot_at(overview, x, y);
        const unsigned desktop = target != SLOT_NONE ? overview->slots[target].desktop : item->desktop;
        // Dropping where it already is, or on a desktop it is already on alone, changes nothing.
        if (item->gone || target == SLOT_NONE || desktop >= 32
                || (item->desktops == (1u << desktop))) {
            build(overview);
            return;
        }
        void *handle = item->handle;
        item->desktop = desktop;
        item->desktops = 1u << desktop; // KWin's sendClientToDesktop: that desktop only
        struct overview_callbacks callbacks = overview->callbacks;
        build(overview);
        if (callbacks.move_to_desktop) callbacks.move_to_desktop(callbacks.data, handle, desktop);
        return;
    }
    overview->dragging = false;
    if (button == LEFT && background && hit == SLOT_NONE) {
        overview_close(overview);
        return;
    }
    if (hit == SLOT_NONE || hit != was) return;
    if (button == LEFT) {
        choose(overview, hit);
    } else if (button == MIDDLE && overview->slots[hit].kind == SLOT_WINDOW) {
        struct item *item = &overview->items[overview->slots[hit].item];
        if (!item->gone && overview->callbacks.close_window) {
            overview->callbacks.close_window(overview->callbacks.data, item->handle);
        }
    }
}

void overview_tap(struct overview *overview, double x, double y) {
    if (!overview || !overview_open_now(overview)) return;
    const size_t hit = slot_at(overview, x, y);
    if (hit == SLOT_NONE) overview_close(overview);
    else choose(overview, hit);
}

static void move_selection(struct overview *overview, int dx, int dy) {
    struct wlr_box boxes[MAX_SLOTS];
    size_t map[MAX_SLOTS], n = 0, from = SLOT_NONE;
    for (size_t i = 0; i < overview->slot_count; i++) {
        if (!overview->slots[i].selectable) continue;
        if (overview->mode != OVERVIEW_GRID && overview->slots[i].kind != SLOT_WINDOW) continue;
        if (i == overview->selected) from = n;
        boxes[n] = overview->slots[i].hit;
        map[n++] = i;
    }
    if (!n) return;
    size_t next;
    if (dx == -2) next = 0;           // Home
    else if (dx == 2) next = n - 1;   // End
    else if (from == SLOT_NONE) next = 0;
    else next = overview_next(boxes, n, from, dx, dy);
    if (next >= n) return;
    overview->selected = map[next];
    overview->navigated = true;
    update_frame(overview);
}

void overview_key(struct overview *overview, uint32_t keysym, uint32_t codepoint) {
    if (!overview || !overview_open_now(overview)) return;
    switch (keysym) {
    case XKB_KEY_Escape:
        overview_close(overview);
        return;
    case XKB_KEY_Left: move_selection(overview, -1, 0); return;
    case XKB_KEY_Right: move_selection(overview, 1, 0); return;
    case XKB_KEY_Up: move_selection(overview, 0, -1); return;
    case XKB_KEY_Down: move_selection(overview, 0, 1); return;
    case XKB_KEY_Home: move_selection(overview, -2, 0); return;
    case XKB_KEY_End: move_selection(overview, 2, 0); return;
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
    case XKB_KEY_space:
        if (keysym == XKB_KEY_space && overview->mode != OVERVIEW_GRID && !overview->navigated) break;
        if (overview->selected < overview->slot_count) {
            choose(overview, overview->selected);
            return;
        }
        // With nothing selected, Enter opens the only window shown (WindowHeap.qml).
        size_t only = SLOT_NONE;
        for (size_t i = 0; i < overview->slot_count; i++) {
            if (overview->slots[i].kind != SLOT_WINDOW || !overview->slots[i].selectable) continue;
            if (only != SLOT_NONE) return;
            only = i;
        }
        if (only != SLOT_NONE) choose(overview, only);
        return;
    case XKB_KEY_BackSpace:
        if (overview->mode != OVERVIEW_GRID && overview_edit_text(overview->filter, sizeof(overview->filter), 0)) {
            build(overview);
        }
        return;
    default:
        break;
    }
    if (overview->mode == OVERVIEW_GRID || !codepoint) return;
    if (!overview_edit_text(overview->filter, sizeof(overview->filter), codepoint)) return;
    overview->selected = SLOT_NONE;
    overview->navigated = false;
    build(overview);
    // Typing selects the first match, so Enter opens it.
    for (size_t i = 0; i < overview->slot_count; i++) {
        if (overview->slots[i].kind == SLOT_WINDOW && overview->slots[i].selectable) {
            overview->selected = i;
            break;
        }
    }
    update_frame(overview);
}
