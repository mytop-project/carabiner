#include "window_switcher.h"

#include <cairo.h>
#include <drm_fourcc.h>
#include <pango/pangocairo.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/types/wlr_buffer.h>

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

static void text(cairo_t *cr, PangoLayout *layout, const char *value,
        int x, int y, int width, bool heading) {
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
    cairo_move_to(cr, x, y);
    pango_cairo_show_layout(cr, layout);
    g_string_free(clean, TRUE);
    g_free(utf8);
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
