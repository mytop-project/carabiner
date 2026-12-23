#include "window_switcher.h"

#include <cairo.h>
#include <drm_fourcc.h>
#include <math.h>
#include <pango/pangocairo.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_scene.h>

#include "kconfig_file.h"
#include "window_thumbnails.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

size_t switcher_step(size_t count, size_t anchor, bool backward) {
    if (!count) return 0;
    if (anchor >= count) return backward ? count - 1 : 0;
    return backward ? (anchor ? anchor - 1 : count - 1) : (anchor + 1) % count;
}

size_t switcher_first_row(size_t count, size_t selected, size_t rows) {
    if (!rows || rows >= count) return 0;
    size_t first = selected > rows / 2 ? selected - rows / 2 : 0;
    return first > count - rows ? count - rows : first;
}

struct switcher_image {
    struct wlr_buffer buffer;
    cairo_surface_t *surface;
};

static void image_destroy(struct wlr_buffer *buffer) {
    struct switcher_image *image = (struct switcher_image *)buffer;
    cairo_surface_destroy(image->surface);
    free(image);
}

static bool image_access(struct wlr_buffer *buffer, uint32_t flags,
        void **data, uint32_t *format, size_t *stride) {
    struct switcher_image *image = (struct switcher_image *)buffer;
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

static void text_aligned(cairo_t *cr, PangoLayout *layout, const char *value,
        int x, int y, int width, bool heading, PangoAlignment alignment) {
    /* Treat client-controlled titles as plain text and bound shaping work. */
    size_t length = strnlen(value, 512);
    char *utf8 = g_utf8_make_valid(value, length);
    GString *clean = g_string_new(NULL);
    for (const char *p = utf8; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_iscntrl(c) || (c >= 0x202a && c <= 0x202e)
                || (c >= 0x2066 && c <= 0x2069)) continue;
        g_string_append_unichar(clean, c);
    }
    PangoFontDescription *font = pango_font_description_from_string(heading ? "Sans Bold 14" : "Sans 11");
    pango_layout_set_font_description(layout, font);
    pango_font_description_free(font);
    pango_layout_set_text(layout, clean->str, -1);
    pango_layout_set_width(layout, width * PANGO_SCALE);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_single_paragraph_mode(layout, TRUE);
    pango_layout_set_alignment(layout, alignment);
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    g_string_free(clean, TRUE);
    g_free(utf8);
}

static void text(cairo_t *cr, PangoLayout *layout, const char *value,
        int x, int y, int width, bool heading) {
    text_aligned(cr, layout, value, x, y, width, heading, PANGO_ALIGN_LEFT);
}

bool switcher_edge_start(double x, double y, int height) {
    return x >= 0 && x < 12 && y >= height * .25 && y < height * .75;
}

bool switcher_edge_finish(double dx, double dy, uint32_t elapsed) {
    return dx >= 72 && dy >= -36 && dy <= 36 && elapsed <= 650;
}

size_t switcher_touch_row(double x, double y, int width, size_t rows) {
    if (!(x >= 8 && x < width - 8 && y >= 40 && y < 40 + 36 * rows)) return rows;
    return (size_t)(y - 40) / 36;
}

struct wlr_buffer *switcher_render(const struct switcher_entry *entries,
        size_t count, size_t selected, size_t first, size_t rows,
        int width, int height, double scale, bool touch) {
    if (!count || !rows || selected >= count || first >= count || width < 180
            || height < 95 || width > 560 || height > 400 || scale < 1 || scale > 3) return NULL;
    int pw = (int)(width * scale + 0.5), ph = (int)(height * scale + 0.5);
    struct switcher_image *image = calloc(1, sizeof(*image));
    if (!image) return NULL;
    image->surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    if (cairo_surface_status(image->surface) != CAIRO_STATUS_SUCCESS) {
        image_destroy(&image->buffer);
        return NULL;
    }
    cairo_t *cr = cairo_create(image->surface);
    cairo_scale(cr, scale, scale);
    PangoLayout *layout = pango_cairo_create_layout(cr);
    cairo_set_source_rgb(cr, 0.07, 0.08, 0.13);
    cairo_paint(cr);
    cairo_rectangle(cr, 1, 1, width - 2, height - 2);
    cairo_set_source_rgb(cr, 0.40, 0.43, 0.58);
    cairo_stroke(cr);
    cairo_set_source_rgb(cr, 0.96, 0.96, 0.99);
    text(cr, layout, "Switch windows", 16, 10, width - 32, true);

    for (size_t i = 0; i < rows && first + i < count; i++) {
        const struct switcher_entry *entry = &entries[first + i];
        const int y = 40 + 36 * (int)i;
        if (first + i == selected) {
            cairo_rectangle(cr, 8, y, width - 16, 33);
            cairo_set_source_rgb(cr, 0.30, 0.28, 0.57);
            cairo_fill(cr);
            cairo_rectangle(cr, 8, y, 4, 33);
            cairo_set_source_rgb(cr, 0.84, 0.80, 1);
            cairo_fill(cr);
        }
        const char *title = entry->title && *entry->title ? entry->title
            : entry->app_id && *entry->app_id ? entry->app_id : "Untitled window";
        cairo_set_source_rgb(cr, 0.96, 0.96, 0.99);
        const int label_space = entry->minimized ? 92 : 0;
        text(cr, layout, title, 19, y + 7, width - 38 - label_space, false);
        if (entry->minimized) {
            cairo_set_source_rgb(cr, 0.83, 0.82, 0.93);
            text(cr, layout, "Minimized", width - 98, y + 7, 79, false);
        }
    }
    cairo_set_source_rgb(cr, 0.83, 0.82, 0.93);
    text(cr, layout, touch ? "Tap a window   •   Swipe to scroll" : "Release Alt to switch   •   Esc to cancel", 16, height - 25, width - 32, false);
    g_object_unref(layout);
    cairo_destroy(cr);
    cairo_surface_flush(image->surface);
    wlr_buffer_init(&image->buffer, &image_impl, pw, ph);
    return &image->buffer;
}

/* ---- KDE task switcher settings (kwinrc [TabBox]) ---- */

void switcher_config_defaults(struct switcher_config *config) {
    *config = (struct switcher_config){
        .layout = SWITCHER_LAYOUT_GRID,
        .show_popup = true,
        .highlight = true,
        .desktop_mode = SWITCHER_DESKTOPS_CURRENT,
        .applications_mode = SWITCHER_APPS_ALL,
        .minimized_mode = SWITCHER_MINIMIZED_ANY,
        .switching_mode = SWITCHER_ORDER_RECENT,
        .minimized_last = false,
        .delay_ms = 90,
    };
}

static bool config_int(const char *text, const char *group, const char *key, int low, int high, int *out) {
    char value[32];
    if (!kconfig_text_value(text, group, key, value, sizeof(value))) return false;
    char *end;
    long number = strtol(value, &end, 10);
    if (end == value || *end || number < low || number > high) return false;
    *out = (int)number;
    return true;
}

static void config_bool(const char *text, const char *group, const char *key, bool *out) {
    char value[16];
    if (!kconfig_text_value(text, group, key, value, sizeof(value))) return;
    if (!strcasecmp(value, "true") || !strcmp(value, "1")) *out = true;
    else if (!strcasecmp(value, "false") || !strcmp(value, "0")) *out = false;
}

void switcher_config_parse(struct switcher_config *config, const char *kwinrc_text, const char *group) {
    if (!kwinrc_text || !group) return;
    char layout[128];
    if (kconfig_text_value(kwinrc_text, group, "LayoutName", layout, sizeof(layout))) {
        /* Switchers that are a list of titles; every other one (thumbnail_grid, the icon and cover switchers)
         * gets the grid, since KWin's QML switchers don't run here. */
        static const char *const lists[] = {"compact", "text", "informative", "org.kde.breeze.desktop"};
        config->layout = SWITCHER_LAYOUT_GRID;
        for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); i++) {
            if (!strcmp(layout, lists[i])) config->layout = SWITCHER_LAYOUT_LIST;
        }
    }
    config_bool(kwinrc_text, group, "ShowTabBox", &config->show_popup);
    config_bool(kwinrc_text, group, "HighlightWindows", &config->highlight);
    config_int(kwinrc_text, group, "DesktopMode", 0, 2, &config->desktop_mode);
    config_int(kwinrc_text, group, "ApplicationsMode", 0, 2, &config->applications_mode);
    config_int(kwinrc_text, group, "MinimizedMode", 0, 2, &config->minimized_mode);
    config_int(kwinrc_text, group, "SwitchingMode", 0, 1, &config->switching_mode);
    int order = config->minimized_last;
    if (config_int(kwinrc_text, group, "OrderMinimizedMode", 0, 1, &order)) config->minimized_last = order;
    config_int(kwinrc_text, group, "DelayTime", 0, 5000, &config->delay_ms);
}

void switcher_config_load(struct switcher_config *config, const char *group) {
    char path[4096];
    if (!kconfig_config_path("kwinrc", path, sizeof(path))) return;
    FILE *file = fopen(path, "r");
    if (!file) return;
    enum { LIMIT = 256 * 1024 };
    char *text = malloc(LIMIT + 1);
    if (text) {
        size_t length = fread(text, 1, LIMIT, file);
        text[length] = '\0';
        if (length < LIMIT || feof(file)) switcher_config_parse(config, text, group);
        free(text);
    }
    fclose(file);
}

size_t switcher_choose(const struct switcher_candidate *candidates, size_t count,
        const struct switcher_config *config, bool current_app_only, const char *current_app, size_t *out) {
    const bool same_app = current_app_only || config->applications_mode == SWITCHER_APPS_CURRENT;
    size_t chosen = 0;
    for (size_t i = 0; i < count; i++) {
        const struct switcher_candidate *c = &candidates[i];
        if (config->desktop_mode == SWITCHER_DESKTOPS_CURRENT && !c->current_desktop) continue;
        if (config->desktop_mode == SWITCHER_DESKTOPS_OTHERS && c->current_desktop) continue;
        if (config->minimized_mode == SWITCHER_MINIMIZED_HIDE && c->minimized) continue;
        if (config->minimized_mode == SWITCHER_MINIMIZED_ONLY && !c->minimized) continue;
        if (same_app && (!current_app || !*current_app || !c->app_id || strcmp(c->app_id, current_app))) continue;
        if (!same_app && config->applications_mode == SWITCHER_APPS_ONE_EACH && c->app_id && *c->app_id) {
            bool seen = false;
            for (size_t j = 0; j < chosen && !seen; j++) {
                const char *other = candidates[out[j]].app_id;
                seen = other && !strcmp(other, c->app_id);
            }
            if (seen) continue;
        }
        out[chosen++] = i;
    }
    /* Stable insertion sorts: the lists are short. */
    if (config->switching_mode == SWITCHER_ORDER_STACKING) {
        for (size_t i = 1; i < chosen; i++) {
            size_t value = out[i], j = i;
            while (j && candidates[out[j - 1]].stacking > candidates[value].stacking) {
                out[j] = out[j - 1];
                j--;
            }
            out[j] = value;
        }
    }
    if (config->minimized_last) {
        for (size_t i = 1; i < chosen; i++) {
            size_t value = out[i], j = i;
            while (j && candidates[out[j - 1]].minimized && !candidates[value].minimized) {
                out[j] = out[j - 1];
                j--;
            }
            out[j] = value;
        }
    }
    return chosen;
}

/* ---- Thumbnail Grid geometry (KWin src/tabbox/switchers/thumbnail_grid/contents/ui/main.qml) ---- */

/* main.qml's columnCountRecursion, as a loop: fewer empty cells in the last row, without going taller than
 * wide or past the height limit. */
static size_t grid_columns(size_t count, size_t max_columns, int max_height, int cell_height) {
    size_t c = count < max_columns ? count : max_columns;
    if (c < 1) c = 1;
    if (count % c == 0) return c;
    size_t previous = c, best = c, previous_diff = c - count % c;
    for (;;) {
        c = previous - 1;
        if (c == 0 || previous * previous <= count + previous_diff
                || (long long)max_height < (long long)((count + c - 1) / c) * cell_height) {
            return best;
        }
        const size_t residue = count % c;
        if (residue == 0) return c;
        const size_t diff = c - residue;
        if (diff < previous_diff) best = c;
        previous_diff = diff;
        previous = c;
    }
}

bool switcher_grid_layout(size_t count, size_t selected, int screen_width, int screen_height,
        struct switcher_grid *grid) {
    if (!count || count > SWITCHER_MAX_WINDOWS || selected >= count
            || screen_width < 200 || screen_height < 150 || screen_width > 16384 || screen_height > 16384) {
        return false;
    }
    struct switcher_grid g = {.pad = 12, .margin = 6};
    const int max_width = screen_width * 9 / 10 - 2 * g.pad;
    const int max_height = screen_height * 7 / 10 - 2 * g.pad;
    /* Kirigami's grid unit is 18 px at the default font; smaller screens get a smaller unit so one cell fits. */
    g.unit = (max_width - 2 * g.margin) / 16;
    if (g.unit > 18) g.unit = 18;
    if (g.unit < 6) return false;
    g.thumb_width = 16 * g.unit;
    g.thumb_height = (int)lround((double)g.thumb_width * screen_height / screen_width);
    g.caption_height = 2 * g.unit;
    g.cell_width = 2 * g.margin + g.thumb_width;
    g.cell_height = 2 * g.margin + g.thumb_height + g.caption_height;
    if (g.cell_height > max_height) return false;
    g.columns = (int)grid_columns(count, (size_t)(max_width / g.cell_width), max_height, g.cell_height);
    g.rows = (int)((count + g.columns - 1) / g.columns);
    g.visible_rows = max_height / g.cell_height;
    if (g.visible_rows > g.rows) g.visible_rows = g.rows;
    if (g.visible_rows < 1) g.visible_rows = 1;
    const int row = (int)(selected / g.columns);
    g.first_row = row < g.visible_rows ? 0 : row - g.visible_rows + 1;
    g.width = 2 * g.pad + g.columns * g.cell_width;
    g.height = 2 * g.pad + g.visible_rows * g.cell_height;
    *grid = g;
    return true;
}

bool switcher_grid_thumb(const struct switcher_grid *grid, size_t index, int *x, int *y) {
    if (!grid->columns) return false;
    const int row = (int)(index / grid->columns), column = (int)(index % grid->columns);
    if (row < grid->first_row || row >= grid->first_row + grid->visible_rows) return false;
    *x = grid->pad + column * grid->cell_width + grid->margin;
    *y = grid->pad + (row - grid->first_row) * grid->cell_height + grid->margin;
    return true;
}

/* ---- The grid popup ---- */

static struct switcher_image *image_new(int width, int height) {
    struct switcher_image *image = calloc(1, sizeof(*image));
    if (!image) return NULL;
    image->surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(image->surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(image->surface);
        free(image);
        return NULL;
    }
    return image;
}

static void rounded(cairo_t *cr, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

static struct wlr_buffer *grid_render(const struct switcher_grid *grid, const struct switcher_view_window *windows,
        size_t count, size_t selected, double scale) {
    const int pw = (int)lround(grid->width * scale), ph = (int)lround(grid->height * scale);
    struct switcher_image *image = image_new(pw, ph);
    if (!image) return NULL;
    cairo_t *cr = cairo_create(image->surface);
    cairo_scale(cr, scale, scale);
    /* Breeze Dark's dialog background and highlight colour, premultiplied by cairo itself. */
    rounded(cr, 0.5, 0.5, grid->width - 1, grid->height - 1, 6);
    cairo_set_source_rgba(cr, 0.125, 0.137, 0.149, 0.96);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, 0.40, 0.42, 0.45, 0.6);
    cairo_set_line_width(cr, 1);
    cairo_stroke(cr);
    PangoLayout *layout = pango_cairo_create_layout(cr);
    for (size_t i = 0; i < count; i++) {
        int x, y;
        if (!switcher_grid_thumb(grid, i, &x, &y)) continue;
        if (i == selected) {
            rounded(cr, x - grid->margin + 1.5, y - grid->margin + 1.5,
                grid->cell_width - 3, grid->cell_height - 3, 4);
            cairo_set_source_rgba(cr, 0.239, 0.682, 0.914, 0.22);
            cairo_fill_preserve(cr);
            cairo_set_source_rgba(cr, 0.239, 0.682, 0.914, 0.9);
            cairo_stroke(cr);
        }
        const struct switcher_view_window *w = &windows[i];
        const char *title = w->title && *w->title ? w->title : w->app_id && *w->app_id ? w->app_id : "Untitled window";
        cairo_set_source_rgb(cr, 0.988, 0.988, 0.988);
        text_aligned(cr, layout, title, x, y + grid->thumb_height + (grid->caption_height - 18) / 2,
            grid->thumb_width, false, PANGO_ALIGN_CENTER);
    }
    g_object_unref(layout);
    cairo_destroy(cr);
    cairo_surface_flush(image->surface);
    wlr_buffer_init(&image->buffer, &image_impl, pw, ph);
    return &image->buffer;
}

struct switcher_view {
    struct wlr_scene_tree *tree;
    struct wlr_scene_buffer *chrome;
    struct window_thumbnail *thumbs[SWITCHER_MAX_WINDOWS];
    size_t count;
};

struct switcher_view *switcher_view_create(struct wlr_scene_tree *parent) {
    struct switcher_view *view = calloc(1, sizeof(*view));
    if (!view) return NULL;
    view->tree = wlr_scene_tree_create(parent);
    if (!view->tree) {
        free(view);
        return NULL;
    }
    return view;
}

static bool chrome_pass_pointer(struct wlr_scene_buffer *buffer, double *x, double *y) {
    (void)buffer;
    (void)x;
    (void)y;
    return false;
}

bool switcher_view_show(struct switcher_view *view, const struct switcher_view_window *windows, size_t count,
        size_t selected, int screen_x, int screen_y, int screen_width, int screen_height, double scale) {
    struct switcher_grid grid;
    if (!view || !switcher_grid_layout(count, selected, screen_width, screen_height, &grid)
            || (view->count && view->count != count)) {
        return false;
    }
    if (scale < 1) scale = 1;
    if (scale > 3) scale = 3;
    struct wlr_buffer *pixels = grid_render(&grid, windows, count, selected, scale);
    if (!pixels) return false;
    if (!view->chrome) {
        view->chrome = wlr_scene_buffer_create(view->tree, pixels);
        if (view->chrome) view->chrome->point_accepts_input = chrome_pass_pointer;
    } else {
        wlr_scene_buffer_set_buffer(view->chrome, pixels);
    }
    wlr_buffer_drop(pixels);
    if (!view->chrome) return false;
    wlr_scene_buffer_set_dest_size(view->chrome, grid.width, grid.height);
    if (!view->count) {
        view->count = count;
        for (size_t i = 0; i < count; i++) {
            const struct window_thumbnail_source source = {
                .surface = windows[i].surface, .geometry = windows[i].geometry, .data = windows[i].data};
            view->thumbs[i] = window_thumbnail_create(view->tree, &source);
        }
    }
    for (size_t i = 0; i < count; i++) {
        int x, y;
        const bool shown = switcher_grid_thumb(&grid, i, &x, &y);
        window_thumbnail_set_enabled(view->thumbs[i], shown);
        if (shown) {
            window_thumbnail_place(view->thumbs[i],
                (struct wlr_box){x, y, grid.thumb_width, grid.thumb_height}, false);
        }
    }
    wlr_scene_node_set_position(&view->tree->node,
        screen_x + (screen_width - grid.width) / 2, screen_y + (screen_height - grid.height) / 2);
    return true;
}

void switcher_view_destroy(struct switcher_view *view) {
    if (!view) return;
    for (size_t i = 0; i < view->count; i++) window_thumbnail_destroy(view->thumbs[i]);
    wlr_scene_node_destroy(&view->tree->node);
    free(view);
}

struct wlr_buffer *switcher_text_buffer(const char *value, int width, int height, double scale, bool centered,
        bool field, bool dim) {
    if (!value || width < 8 || height < 8 || width > 4096 || height > 512) return NULL;
    if (scale < 1) scale = 1;
    if (scale > 3) scale = 3;
    const int pw = (int)lround(width * scale), ph = (int)lround(height * scale);
    struct switcher_image *image = image_new(pw, ph);
    if (!image) return NULL;
    cairo_t *cr = cairo_create(image->surface);
    cairo_scale(cr, scale, scale);
    if (field) {
        rounded(cr, 0.5, 0.5, width - 1, height - 1, 4);
        cairo_set_source_rgba(cr, 0.125, 0.137, 0.149, 0.92);
        cairo_fill_preserve(cr);
        cairo_set_source_rgba(cr, 0.239, 0.682, 0.914, 0.8);
        cairo_set_line_width(cr, 1);
        cairo_stroke(cr);
    }
    PangoLayout *layout = pango_cairo_create_layout(cr);
    const double shade = dim ? 0.65 : 0.988;
    cairo_set_source_rgb(cr, shade, shade, shade);
    const int inset = field ? 10 : 0;
    text_aligned(cr, layout, value, inset, (height - 18) / 2, width - 2 * inset, false,
        centered ? PANGO_ALIGN_CENTER : PANGO_ALIGN_LEFT);
    g_object_unref(layout);
    cairo_destroy(cr);
    cairo_surface_flush(image->surface);
    wlr_buffer_init(&image->buffer, &image_impl, pw, ph);
    return &image->buffer;
}
