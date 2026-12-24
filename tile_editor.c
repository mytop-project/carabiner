#include "tile_editor.h"

#include <cairo.h>
#include <drm_fourcc.h>
#include <math.h>
#include <pango/pangocairo.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/types/wlr_buffer.h>

// Sizes from Kirigami's units at the default font: smallSpacing 4, gridUnit 18, a Plasma button 30 high.
#define SPACING 4
#define BUTTON_HEIGHT 30
#define BUTTON_WIDTH 190
#define BUTTON_GAP 6
#define HANDLE 8                     // the width of a resize handle's grab band
#define TOOLBAR_HEIGHT 44
#define TOOLBAR_WIDTH 344
#define PRESET_WIDTH 120
#define PRESET_HEIGHT 80
#define DIALOG_PAD 12
#define PI 3.14159265358979323846

struct rect {
    double x, y, w, h;
};

static bool inside(struct rect r, double x, double y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static struct rect tile_rect(const struct custom_tiles *tiles, int tile, const struct tile_editor_view *view) {
    const struct custom_tile_box b = custom_tiles_box(tiles, tile, view->area);
    return (struct rect){b.x, b.y, b.width, b.height};
}

// The buttons a leaf shows, in TileDelegate.qml's order.
static int tile_buttons(const struct custom_tiles *tiles, int tile, enum tile_editor_action out[4]) {
    int n = 0;
    out[n++] = TILE_EDITOR_SPLIT_HORIZONTAL;
    out[n++] = TILE_EDITOR_SPLIT_VERTICAL;
    const int parent = tiles->tiles[tile].parent;
    if (tiles->tiles[tile].layout != CUSTOM_TILE_FLOATING
            && !(parent >= 0 && tiles->tiles[parent].layout == CUSTOM_TILE_FLOATING)) {
        out[n++] = TILE_EDITOR_ADD_FLOATING;
    }
    if (tile != 0) out[n++] = TILE_EDITOR_DELETE; // Tile::canBeRemoved: all but the root
    return n;
}

// The GridLayout in TileDelegate.qml: a column of labelled buttons, or a row of icons in a small tile.
static bool compact_tile(struct rect r, int count) {
    return r.w < 180 || r.h < count * (BUTTON_HEIGHT + BUTTON_GAP) + 18;
}

static struct rect button_rect(struct rect r, int index, int count) {
    if (compact_tile(r, count)) {
        const double total = count * BUTTON_HEIGHT + (count - 1) * BUTTON_GAP;
        return (struct rect){r.x + (r.w - total) / 2 + index * (BUTTON_HEIGHT + BUTTON_GAP),
            r.y + (r.h - BUTTON_HEIGHT) / 2, BUTTON_HEIGHT, BUTTON_HEIGHT};
    }
    const double total = count * BUTTON_HEIGHT + (count - 1) * BUTTON_GAP;
    return (struct rect){r.x + (r.w - BUTTON_WIDTH) / 2, r.y + (r.h - total) / 2 + index * (BUTTON_HEIGHT + BUTTON_GAP),
        BUTTON_WIDTH, BUTTON_HEIGHT};
}

static struct rect toolbar_rect(const struct tile_editor_view *view) {
    return (struct rect){view->width - TOOLBAR_WIDTH, 0, TOOLBAR_WIDTH, TOOLBAR_HEIGHT};
}

// Padding: [-] n [+]  Load Layout…
static struct rect toolbar_control(const struct tile_editor_view *view, enum tile_editor_action action) {
    const struct rect bar = toolbar_rect(view);
    const double y = bar.y + (TOOLBAR_HEIGHT - BUTTON_HEIGHT) / 2.0;
    switch (action) {
    case TILE_EDITOR_PADDING_LESS: return (struct rect){bar.x + 82, y, BUTTON_HEIGHT, BUTTON_HEIGHT};
    case TILE_EDITOR_PADDING_MORE: return (struct rect){bar.x + 156, y, BUTTON_HEIGHT, BUTTON_HEIGHT};
    case TILE_EDITOR_LOAD_LAYOUT: return (struct rect){bar.x + 198, y, 136, BUTTON_HEIGHT};
    default: return (struct rect){0};
    }
}

static struct rect dialog_rect(const struct tile_editor_view *view) {
    const double w = 3 * PRESET_WIDTH + 4 * DIALOG_PAD;
    const double h = PRESET_HEIGHT + BUTTON_HEIGHT + 3 * DIALOG_PAD;
    return (struct rect){(view->width - w) / 2, (view->height - h) / 2, w, h};
}

static struct rect dialog_control(const struct tile_editor_view *view, enum tile_editor_action action) {
    const struct rect d = dialog_rect(view);
    switch (action) {
    case TILE_EDITOR_PRESET_TWO_COLUMNS:
    case TILE_EDITOR_PRESET_THREE_COLUMNS:
    case TILE_EDITOR_PRESET_TWO_COLUMNS_SPLIT: {
        const int index = (int)(action - TILE_EDITOR_PRESET_TWO_COLUMNS);
        return (struct rect){d.x + DIALOG_PAD + index * (PRESET_WIDTH + DIALOG_PAD), d.y + DIALOG_PAD, PRESET_WIDTH,
            PRESET_HEIGHT};
    }
    case TILE_EDITOR_CLOSE_LAYOUTS:
        return (struct rect){d.x + d.w - DIALOG_PAD - 90, d.y + 2 * DIALOG_PAD + PRESET_HEIGHT, 90, BUTTON_HEIGHT};
    default:
        return (struct rect){0};
    }
}

bool tile_editor_hit_same(struct tile_editor_hit a, struct tile_editor_hit b) {
    return a.action == b.action && a.tile == b.tile && (a.action != TILE_EDITOR_EDGE || a.edge == b.edge);
}

// Tiles in drawing order: parents before children, so the last hit is the one on top (floating tiles).
static int all_tiles(const struct custom_tiles *tiles, int tile, int *out, int count) {
    if (count >= CUSTOM_TILES_MAX) return count;
    out[count++] = tile;
    for (int i = 0; i < tiles->tiles[tile].child_count; i++) count = all_tiles(tiles, tiles->tiles[tile].children[i], out, count);
    return count;
}

struct tile_editor_hit tile_editor_hit_test(const struct custom_tiles *tiles, const struct tile_editor_view *view,
        double x, double y) {
    struct tile_editor_hit hit = {.action = TILE_EDITOR_BACKGROUND, .tile = -1};
    if (!tiles || !view) return (struct tile_editor_hit){.action = TILE_EDITOR_NONE, .tile = -1};
    if (view->layouts_open) {
        // The dialog is modal: outside it, nothing (Main.qml's Dialog closes on a click outside).
        for (enum tile_editor_action a = TILE_EDITOR_PRESET_TWO_COLUMNS; a <= TILE_EDITOR_CLOSE_LAYOUTS; a++) {
            if (inside(dialog_control(view, a), x, y)) return (struct tile_editor_hit){.action = a, .tile = -1};
        }
        hit.action = inside(dialog_rect(view), x, y) ? TILE_EDITOR_PANEL : TILE_EDITOR_CLOSE_LAYOUTS;
        return hit;
    }
    if (inside(toolbar_rect(view), x, y)) {
        static const enum tile_editor_action controls[] = {
            TILE_EDITOR_PADDING_LESS, TILE_EDITOR_PADDING_MORE, TILE_EDITOR_LOAD_LAYOUT,
        };
        for (size_t i = 0; i < sizeof(controls) / sizeof(controls[0]); i++) {
            if (inside(toolbar_control(view, controls[i]), x, y)) {
                return (struct tile_editor_hit){.action = controls[i], .tile = -1};
            }
        }
        hit.action = TILE_EDITOR_PANEL;
        return hit;
    }
    int order[CUSTOM_TILES_MAX];
    const int count = all_tiles(tiles, 0, order, 0);
    // Buttons first, topmost tile first.
    for (int i = count - 1; i >= 0; i--) {
        const int tile = order[i];
        if (custom_tiles_is_layout(tiles, tile)) continue;
        if (tile == 0 && count > 1) continue;
        enum tile_editor_action buttons[4];
        const int n = tile_buttons(tiles, tile, buttons);
        const struct rect r = tile_rect(tiles, tile, view);
        for (int b = 0; b < n; b++) {
            if (inside(button_rect(r, b, n), x, y)) return (struct tile_editor_hit){.action = buttons[b], .tile = tile};
        }
    }
    // Resize handles: each tile's left and top edges where a neighbour is, and all four sides of a floating tile.
    for (int i = count - 1; i >= 0; i--) {
        const int tile = order[i];
        if (tile == 0) continue;
        const struct rect r = tile_rect(tiles, tile, view);
        const int parent = tiles->tiles[tile].parent;
        const bool floating = parent >= 0 && tiles->tiles[parent].layout == CUSTOM_TILE_FLOATING;
        const struct {
            enum custom_tile_edge edge;
            struct rect band;
        } handles[] = {
            {CUSTOM_TILE_LEFT, {r.x - HANDLE / 2.0, r.y, HANDLE, r.h}},
            {CUSTOM_TILE_TOP, {r.x, r.y - HANDLE / 2.0, r.w, HANDLE}},
            {CUSTOM_TILE_RIGHT, {r.x + r.w - HANDLE / 2.0, r.y, HANDLE, r.h}},
            {CUSTOM_TILE_BOTTOM, {r.x, r.y + r.h - HANDLE / 2.0, r.w, HANDLE}},
        };
        for (size_t h = 0; h < 4; h++) {
            const bool shown = floating || handles[h].edge == CUSTOM_TILE_LEFT || handles[h].edge == CUSTOM_TILE_TOP;
            if (shown && custom_tiles_resizable_at(tiles, tile, handles[h].edge) && inside(handles[h].band, x, y)) {
                return (struct tile_editor_hit){.action = TILE_EDITOR_EDGE, .tile = tile, .edge = handles[h].edge};
            }
        }
    }
    // The body of a floating tile moves it.
    for (int i = count - 1; i >= 0; i--) {
        const int tile = order[i];
        const int parent = tiles->tiles[tile].parent;
        if (parent >= 0 && tiles->tiles[parent].layout == CUSTOM_TILE_FLOATING
                && !custom_tiles_is_layout(tiles, tile) && inside(tile_rect(tiles, tile, view), x, y)) {
            return (struct tile_editor_hit){.action = TILE_EDITOR_MOVE, .tile = tile};
        }
    }
    return hit;
}

static void clear_layout(struct custom_tiles *tiles) {
    while (tiles->tiles[0].child_count > 0) custom_tiles_remove(tiles, tiles->tiles[0].children[0]);
    tiles->tiles[0].layout = CUSTOM_TILE_HORIZONTAL;
}

bool tile_editor_apply_preset(struct custom_tiles *tiles, enum tile_editor_action preset) {
    if (!tiles) return false;
    switch (preset) {
    case TILE_EDITOR_PRESET_TWO_COLUMNS:
        clear_layout(tiles);
        custom_tiles_split(tiles, 0, CUSTOM_TILE_HORIZONTAL);
        custom_tiles_set_rect(tiles, tiles->tiles[0].children[0], (struct custom_tile_rect){0, 0, 0.5, 1});
        return true;
    case TILE_EDITOR_PRESET_THREE_COLUMNS: {
        clear_layout(tiles);
        custom_tiles_split(tiles, 0, CUSTOM_TILE_HORIZONTAL);
        custom_tiles_split(tiles, tiles->tiles[0].children[0], CUSTOM_TILE_HORIZONTAL);
        if (tiles->tiles[0].child_count == 3) {
            custom_tiles_set_rect(tiles, tiles->tiles[0].children[1], (struct custom_tile_rect){0.25, 0, 0.5, 1});
        }
        return true;
    }
    case TILE_EDITOR_PRESET_TWO_COLUMNS_SPLIT:
        clear_layout(tiles);
        custom_tiles_split(tiles, 0, CUSTOM_TILE_HORIZONTAL);
        custom_tiles_set_rect(tiles, tiles->tiles[0].children[0], (struct custom_tile_rect){0, 0, 0.4, 1});
        custom_tiles_split(tiles, tiles->tiles[0].children[0], CUSTOM_TILE_VERTICAL);
        return true;
    default:
        return false;
    }
}

// Drawing.

struct editor_image {
    struct wlr_buffer buffer;
    cairo_surface_t *surface;
};

static void image_destroy(struct wlr_buffer *buffer) {
    struct editor_image *image = (struct editor_image *)buffer;
    cairo_surface_destroy(image->surface);
    free(image);
}

static bool image_access(struct wlr_buffer *buffer, uint32_t flags, void **data, uint32_t *format, size_t *stride) {
    struct editor_image *image = (struct editor_image *)buffer;
    if (flags & WLR_BUFFER_DATA_PTR_ACCESS_WRITE) return false;
    *data = cairo_image_surface_get_data(image->surface);
    *format = DRM_FORMAT_ARGB8888;
    *stride = cairo_image_surface_get_stride(image->surface);
    return true;
}

static void image_end_access(struct wlr_buffer *buffer) {
    (void)buffer;
}

static const struct wlr_buffer_impl image_impl = {
    .destroy = image_destroy,
    .begin_data_ptr_access = image_access,
    .end_data_ptr_access = image_end_access,
};

// Breeze light: background #eff0f1, view #fcfcfc, text #232629, highlight #3daee9, frame #bcbebf.
static void colour(cairo_t *cr, unsigned value, double alpha) {
    cairo_set_source_rgba(cr, ((value >> 16) & 0xff) / 255.0, ((value >> 8) & 0xff) / 255.0, (value & 0xff) / 255.0,
        alpha);
}

static void rounded(cairo_t *cr, struct rect r, double radius) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, r.x + r.w - radius, r.y + radius, radius, -PI / 2, 0);
    cairo_arc(cr, r.x + r.w - radius, r.y + r.h - radius, radius, 0, PI / 2);
    cairo_arc(cr, r.x + radius, r.y + r.h - radius, radius, PI / 2, PI);
    cairo_arc(cr, r.x + radius, r.y + radius, radius, PI, 3 * PI / 2);
    cairo_close_path(cr);
}

// The icon of each tile button, drawn in a 16 pixel square: view-split-left-right, view-split-top-bottom,
// window-duplicate, edit-delete.
static void icon(cairo_t *cr, enum tile_editor_action action, double x, double y) {
    cairo_set_line_width(cr, 1);
    switch (action) {
    case TILE_EDITOR_SPLIT_HORIZONTAL:
        cairo_rectangle(cr, x + 1.5, y + 2.5, 13, 11);
        cairo_move_to(cr, x + 8, y + 2.5);
        cairo_line_to(cr, x + 8, y + 13.5);
        break;
    case TILE_EDITOR_SPLIT_VERTICAL:
        cairo_rectangle(cr, x + 1.5, y + 2.5, 13, 11);
        cairo_move_to(cr, x + 1.5, y + 8);
        cairo_line_to(cr, x + 14.5, y + 8);
        break;
    case TILE_EDITOR_ADD_FLOATING:
        cairo_rectangle(cr, x + 1.5, y + 1.5, 9, 8);
        cairo_rectangle(cr, x + 5.5, y + 6.5, 9, 8);
        break;
    case TILE_EDITOR_DELETE:
        cairo_move_to(cr, x + 2, y + 3.5);
        cairo_line_to(cr, x + 14, y + 3.5);
        cairo_rectangle(cr, x + 3.5, y + 3.5, 9, 11);
        cairo_move_to(cr, x + 6.5, y + 1.5);
        cairo_line_to(cr, x + 9.5, y + 1.5);
        break;
    default:
        return;
    }
    cairo_stroke(cr);
}

static const char *button_label(enum tile_editor_action action) {
    switch (action) {
    case TILE_EDITOR_SPLIT_HORIZONTAL: return "Split Left/Right";
    case TILE_EDITOR_SPLIT_VERTICAL: return "Split Top/Bottom";
    case TILE_EDITOR_ADD_FLOATING: return "Add Floating Tile";
    case TILE_EDITOR_DELETE: return "Delete";
    case TILE_EDITOR_PADDING_LESS: return "−";
    case TILE_EDITOR_PADDING_MORE: return "+";
    case TILE_EDITOR_LOAD_LAYOUT: return "Load Layout…";
    case TILE_EDITOR_CLOSE_LAYOUTS: return "Close";
    default: return "";
    }
}

static void text(cairo_t *cr, PangoLayout *layout, const char *label, struct rect r, bool centred) {
    pango_layout_set_text(layout, label, -1);
    int w = 0, h = 0;
    pango_layout_get_pixel_size(layout, &w, &h);
    cairo_move_to(cr, centred ? r.x + (r.w - w) / 2 : r.x, r.y + (r.h - h) / 2);
    pango_cairo_show_layout(cr, layout);
}

static void button(cairo_t *cr, PangoLayout *layout, struct rect r, enum tile_editor_action action, bool hovered,
        bool with_icon, bool with_label) {
    rounded(cr, (struct rect){r.x + 0.5, r.y + 0.5, r.w - 1, r.h - 1}, 3);
    colour(cr, 0xfcfcfc, 1);
    cairo_fill_preserve(cr);
    colour(cr, hovered ? 0x3daee9 : 0xbcbebf, 1);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    colour(cr, 0x232629, 1);
    if (with_icon && !with_label) {
        icon(cr, action, r.x + (r.w - 16) / 2, r.y + (r.h - 16) / 2);
    } else if (with_icon) {
        icon(cr, action, r.x + 10, r.y + (r.h - 16) / 2);
        text(cr, layout, button_label(action), (struct rect){r.x + 34, r.y, r.w - 40, r.h}, false);
    } else {
        text(cr, layout, button_label(action), r, true);
    }
}

// The pictures on the Load Layout dialog's buttons (layouts.svg): two columns, three columns, and two columns
// with the left one split.
static void preset_picture(cairo_t *cr, enum tile_editor_action preset, struct rect r) {
    const struct rect p = {r.x + 14.5, r.y + 14.5, r.w - 29, r.h - 29};
    cairo_rectangle(cr, p.x, p.y, p.w, p.h);
    if (preset == TILE_EDITOR_PRESET_TWO_COLUMNS) {
        cairo_move_to(cr, p.x + p.w / 2, p.y);
        cairo_line_to(cr, p.x + p.w / 2, p.y + p.h);
    } else if (preset == TILE_EDITOR_PRESET_THREE_COLUMNS) {
        cairo_move_to(cr, p.x + p.w / 4, p.y);
        cairo_line_to(cr, p.x + p.w / 4, p.y + p.h);
        cairo_move_to(cr, p.x + 3 * p.w / 4, p.y);
        cairo_line_to(cr, p.x + 3 * p.w / 4, p.y + p.h);
    } else {
        cairo_move_to(cr, p.x + 0.4 * p.w, p.y);
        cairo_line_to(cr, p.x + 0.4 * p.w, p.y + p.h);
        cairo_move_to(cr, p.x, p.y + p.h / 2);
        cairo_line_to(cr, p.x + 0.4 * p.w, p.y + p.h / 2);
    }
    cairo_stroke(cr);
}

struct wlr_buffer *tile_editor_render(const struct custom_tiles *tiles, const struct tile_editor_view *view,
        double scale) {
    if (!tiles || !view || view->width <= 0 || view->height <= 0 || scale < 1 || scale > 4) return NULL;
    const int pw = (int)(view->width * scale + 0.5), ph = (int)(view->height * scale + 0.5);
    struct editor_image *image = calloc(1, sizeof(*image));
    if (!image) return NULL;
    image->surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    if (cairo_surface_status(image->surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(image->surface);
        free(image);
        return NULL;
    }
    cairo_t *cr = cairo_create(image->surface);
    cairo_scale(cr, scale, scale);
    // Main.qml: the theme's background colour at 40% over the desktop.
    colour(cr, 0xeff0f1, 0.4);
    cairo_paint(cr);

    PangoLayout *layout = pango_cairo_create_layout(cr);
    PangoFontDescription *font = pango_font_description_from_string("Noto Sans 10");
    pango_layout_set_font_description(layout, font);
    pango_font_description_free(font);
    pango_layout_set_single_paragraph_mode(layout, TRUE);

    int order[CUSTOM_TILES_MAX];
    const int count = all_tiles(tiles, 0, order, 0);
    for (int i = 0; i < count; i++) {
        const int tile = order[i];
        if (custom_tiles_is_layout(tiles, tile) || (tile == 0 && count > 1)) continue;
        const struct rect r = tile_rect(tiles, tile, view);
        const int parent = tiles->tiles[tile].parent;
        const bool floating = parent >= 0 && tiles->tiles[parent].layout == CUSTOM_TILE_FLOATING;
        // TileDelegate.qml: a rounded frame in the text colour (and a second, inner one in the background colour),
        // filled when the tile floats.
        const struct rect frame = {r.x + SPACING + 0.5, r.y + SPACING + 0.5, r.w - 2 * SPACING - 1,
            r.h - 2 * SPACING - 1};
        if (frame.w <= 2 || frame.h <= 2) continue;
        rounded(cr, frame, 4);
        if (floating) {
            colour(cr, 0xeff0f1, 0.6);
            cairo_fill_preserve(cr);
        }
        colour(cr, 0x232629, floating ? 0.6 : 0.3);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
        rounded(cr, (struct rect){frame.x + 1, frame.y + 1, frame.w - 2, frame.h - 2}, 4);
        colour(cr, 0xeff0f1, floating ? 0.6 : 0.3);
        cairo_stroke(cr);

        enum tile_editor_action buttons[4];
        const int n = tile_buttons(tiles, tile, buttons);
        const bool compact = compact_tile(r, n);
        for (int b = 0; b < n; b++) {
            const struct tile_editor_hit me = {.action = buttons[b], .tile = tile};
            button(cr, layout, button_rect(r, b, n), buttons[b], tile_editor_hit_same(view->hover, me), true, !compact);
        }
    }
    // A hovered resize handle shows where the edge is.
    if (view->hover.action == TILE_EDITOR_EDGE && custom_tiles_valid(tiles, view->hover.tile)) {
        const struct rect r = tile_rect(tiles, view->hover.tile, view);
        colour(cr, 0x3daee9, 1);
        switch (view->hover.edge) {
        case CUSTOM_TILE_LEFT: cairo_rectangle(cr, r.x - 2, r.y, 4, r.h); break;
        case CUSTOM_TILE_TOP: cairo_rectangle(cr, r.x, r.y - 2, r.w, 4); break;
        case CUSTOM_TILE_RIGHT: cairo_rectangle(cr, r.x + r.w - 2, r.y, 4, r.h); break;
        case CUSTOM_TILE_BOTTOM: cairo_rectangle(cr, r.x, r.y + r.h - 2, r.w, 4); break;
        }
        cairo_fill(cr);
    }

    // The toolbar in the top-right corner.
    const struct rect bar = toolbar_rect(view);
    rounded(cr, (struct rect){bar.x + 0.5, bar.y - 6, bar.w - 1, bar.h + 5.5}, 6);
    colour(cr, 0xeff0f1, 1);
    cairo_fill_preserve(cr);
    colour(cr, 0xbcbebf, 1);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    colour(cr, 0x232629, 1);
    text(cr, layout, "Padding:", (struct rect){bar.x + 12, bar.y, 68, bar.h}, false);
    char value[16];
    snprintf(value, sizeof(value), "%d", (int)lround(tiles->padding));
    colour(cr, 0x232629, 1);
    text(cr, layout, value, (struct rect){bar.x + 112, bar.y, 44, bar.h}, true);
    static const enum tile_editor_action bar_buttons[] = {
        TILE_EDITOR_PADDING_LESS, TILE_EDITOR_PADDING_MORE, TILE_EDITOR_LOAD_LAYOUT,
    };
    for (size_t i = 0; i < sizeof(bar_buttons) / sizeof(bar_buttons[0]); i++) {
        const struct tile_editor_hit me = {.action = bar_buttons[i], .tile = -1};
        button(cr, layout, toolbar_control(view, bar_buttons[i]), bar_buttons[i], tile_editor_hit_same(view->hover, me),
            false, true);
    }

    if (view->layouts_open) {
        const struct rect d = dialog_rect(view);
        rounded(cr, (struct rect){d.x + 0.5, d.y + 0.5, d.w - 1, d.h - 1}, 6);
        colour(cr, 0xeff0f1, 1);
        cairo_fill_preserve(cr);
        colour(cr, 0xbcbebf, 1);
        cairo_stroke(cr);
        for (enum tile_editor_action a = TILE_EDITOR_PRESET_TWO_COLUMNS; a <= TILE_EDITOR_PRESET_TWO_COLUMNS_SPLIT; a++) {
            const struct rect r = dialog_control(view, a);
            const bool hovered = view->hover.action == a;
            rounded(cr, (struct rect){r.x + 0.5, r.y + 0.5, r.w - 1, r.h - 1}, 3);
            colour(cr, 0xfcfcfc, 1);
            cairo_fill_preserve(cr);
            colour(cr, hovered ? 0x3daee9 : 0xbcbebf, 1);
            cairo_stroke(cr);
            colour(cr, 0x232629, 1);
            preset_picture(cr, a, r);
        }
        const struct tile_editor_hit close = {.action = TILE_EDITOR_CLOSE_LAYOUTS, .tile = -1};
        button(cr, layout, dialog_control(view, TILE_EDITOR_CLOSE_LAYOUTS), TILE_EDITOR_CLOSE_LAYOUTS,
            tile_editor_hit_same(view->hover, close), false, true);
    }

    g_object_unref(layout);
    cairo_destroy(cr);
    cairo_surface_flush(image->surface);
    wlr_buffer_init(&image->buffer, &image_impl, pw, ph);
    return &image->buffer;
}
