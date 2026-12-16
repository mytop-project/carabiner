#ifndef CARABINER_WINDOW_SWITCHER_H
#define CARABINER_WINDOW_SWITCHER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SWITCHER_MAX_WINDOWS 128
#define SWITCHER_MAX_ROWS 7

struct wlr_buffer;

struct switcher_entry {
    const char *title;
    const char *app_id;
    bool minimized;
};

/* count is nonzero; an anchor at/after count starts without a selection. */
size_t switcher_step(size_t count, size_t anchor, bool backward);
size_t switcher_first_row(size_t count, size_t selected, size_t rows);
bool switcher_edge_start(double x, double y, int height);
bool switcher_edge_finish(double dx, double dy, uint32_t elapsed);
size_t switcher_touch_row(double x, double y, int width, size_t rows);
struct wlr_buffer *switcher_render(const struct switcher_entry *entries,
    size_t count, size_t selected, size_t first, size_t rows,
    int width, int height, double scale, bool touch);

#endif
