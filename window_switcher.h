#ifndef CARABINER_WINDOW_SWITCHER_H
#define CARABINER_WINDOW_SWITCHER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wlr/util/box.h>

#define SWITCHER_MAX_WINDOWS 128
#define SWITCHER_MAX_ROWS 7
/* Windows Highlight Windows may hide at once. */
#define SWITCHER_MAX_HIDDEN 256

struct wlr_buffer;
struct wlr_scene_tree;
struct wlr_surface;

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

/* KDE's task switcher settings, kwinrc [TabBox] (or [TabBoxAlternative]); defaults from KWin 6.8's
 * tabboxconfig.h. Read each time the switcher opens, so the stock settings page applies at once. */
enum switcher_layout { SWITCHER_LAYOUT_GRID, SWITCHER_LAYOUT_LIST };
enum { SWITCHER_DESKTOPS_ALL = 0, SWITCHER_DESKTOPS_CURRENT = 1, SWITCHER_DESKTOPS_OTHERS = 2 };
enum { SWITCHER_APPS_ALL = 0, SWITCHER_APPS_ONE_EACH = 1, SWITCHER_APPS_CURRENT = 2 };
enum { SWITCHER_MINIMIZED_ANY = 0, SWITCHER_MINIMIZED_HIDE = 1, SWITCHER_MINIMIZED_ONLY = 2 };
enum { SWITCHER_ORDER_RECENT = 0, SWITCHER_ORDER_STACKING = 1 };

struct switcher_config {
    enum switcher_layout layout;
    bool show_popup, highlight;
    int desktop_mode, applications_mode, minimized_mode, switching_mode;
    bool minimized_last;
    int delay_ms;
};

void switcher_config_defaults(struct switcher_config *config);
/* Applies the keys present in `group` of kwinrc text; unknown values keep the default. */
void switcher_config_parse(struct switcher_config *config, const char *kwinrc_text, const char *group);
/* Reads `$XDG_CONFIG_HOME/kwinrc` (bounded); a missing file leaves the defaults. */
void switcher_config_load(struct switcher_config *config, const char *group);

/* One window the switcher may list, in recently used order (most recent first). */
struct switcher_candidate {
    const char *app_id;
    bool minimized;
    bool current_desktop;
    unsigned stacking; /* 0 is the topmost window */
};

/* Chooses and orders the windows KDE would list. `current_app` limits the list to that application's windows
 * (Walk Through Windows of Current Application); NULL or "" with that mode lists nothing. Writes indices into
 * `out` (room for `count`) and returns how many. */
size_t switcher_choose(const struct switcher_candidate *candidates, size_t count,
    const struct switcher_config *config, bool current_app_only, const char *current_app, size_t *out);

/* The Thumbnail Grid's geometry (KWin's thumbnail_grid main.qml), in logical pixels. */
struct switcher_grid {
    int unit, pad;                  /* grid unit and the dialog's inner padding */
    int columns, rows, visible_rows, first_row;
    int cell_width, cell_height, margin;
    int thumb_width, thumb_height, caption_height;
    int width, height;              /* the whole popup */
};
bool switcher_grid_layout(size_t count, size_t selected, int screen_width, int screen_height,
    struct switcher_grid *grid);
/* The thumbnail area of item `index`, relative to the popup's top left; false when scrolled out of view. */
bool switcher_grid_thumb(const struct switcher_grid *grid, size_t index, int *x, int *y);

/* One line of client-controlled text (a caption), sanitised and ellipsised, white on transparent; `field` draws
 * it in a rounded text field instead (the overview's search field). Logical size, rendered at `scale`. */
struct wlr_buffer *switcher_text_buffer(const char *text, int width, int height, double scale, bool centered,
    bool field, bool dim);

/* The grid popup in the scene: chrome drawn with cairo, live thumbnails in the cells. */
struct switcher_view_window {
    struct wlr_surface *surface;
    struct wlr_box (*geometry)(void *data); /* surface-local window geometry */
    void *data;
    const char *title, *app_id;
    bool minimized;
};
struct switcher_view;
struct switcher_view *switcher_view_create(struct wlr_scene_tree *parent);
/* Shows `count` windows centred on `screen` (layout coordinates). The window list must stay the same between
 * calls on one view; only `selected` may change. */
bool switcher_view_show(struct switcher_view *view, const struct switcher_view_window *windows, size_t count,
    size_t selected, int screen_x, int screen_y, int screen_width, int screen_height, double scale);
void switcher_view_destroy(struct switcher_view *view);

#endif
