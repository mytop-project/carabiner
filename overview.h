#ifndef CARABINER_OVERVIEW_H
#define CARABINER_OVERVIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wlr/util/box.h>

// KWin's Overview, Present Windows (windowview) and Grid View effects for Lavender (tracker #1017 piece C),
// drawn by the compositor in its own scene layer from live window thumbnails (window_thumbnails.h). While it
// is open no pointer, button or key event reaches any client; the compositor passes them here instead.
// Desktops arrive as plain numbers, so the desktop manager can change how many there are without this file.

struct wl_event_loop;
struct wlr_scene_tree;
struct wlr_surface;
struct overview;

enum overview_mode {
    OVERVIEW_CLOSED,
    OVERVIEW_OVERVIEW,      // Meta+W: this desktop's windows under a desktop bar, type to search
    OVERVIEW_PRESENT,       // Ctrl+F9 / Meta+F9 ("Expose"): this desktop's windows
    OVERVIEW_PRESENT_ALL,   // Ctrl+F10 / Meta+F10 ("ExposeAll"): every desktop's windows
    OVERVIEW_PRESENT_CLASS, // Ctrl+F7 / Meta+F7 ("ExposeClass"): the focused application's windows
    OVERVIEW_GRID,          // Meta+G ("Grid View"): every desktop side by side
};

#define OVERVIEW_MAX_WINDOWS 256
#define OVERVIEW_MAX_OUTPUTS 8
#define OVERVIEW_MAX_DESKTOPS 25

struct overview_window {
    void *handle;                          // the compositor's window, handed back in the callbacks
    struct wlr_surface *surface;           // its root surface
    struct wlr_box (*geometry)(void *handle); // surface-local window geometry
    struct wlr_box box;                    // where it is, layout coordinates
    unsigned desktop;                      // the one desktop that stands for it
    uint32_t desktops;                     // every desktop it is on, a bit per position; 0 means all of them
    bool minimized;
    const char *title, *app_id;            // copied
};

struct overview_output {
    struct wlr_box box;                    // layout coordinates
    double scale;
    // The desktop's wallpaper surface on this output (the shell's background layer), shown dimmed behind
    // the overview, and where it is. Optional.
    struct wlr_surface *background;
    struct wlr_box background_box;
};

struct overview_desktops {
    unsigned count, current, rows;
};

struct overview_callbacks {
    void *data;
    // The person picked a window. The overview has already closed.
    void (*activate)(void *data, void *window);
    // Middle click on a window: ask it to close. The overview stays open; overview_forget follows when it goes.
    void (*close_window)(void *data, void *window);
    // A desktop was picked. With `stay_open` (Overview's desktop bar) the compositor reopens the overview on
    // the new desktop; otherwise the overview has already closed.
    void (*select_desktop)(void *data, unsigned desktop, bool stay_open);
    // A window was dragged onto another desktop (desktop bar or Grid View). The overview stays open.
    void (*move_to_desktop)(void *data, void *window, unsigned desktop);
    // The overview closed, for any reason.
    void (*closed)(void *data);
};

struct overview *overview_create(struct wl_event_loop *loop, struct wlr_scene_tree *layer,
    const struct overview_callbacks *callbacks);
void overview_destroy(struct overview *overview);

// Opens `mode`, or rebuilds it with new windows when already open. False when there is nothing to show it on.
bool overview_open(struct overview *overview, enum overview_mode mode, const struct overview_window *windows,
    size_t count, const struct overview_output *outputs, size_t output_count, struct overview_desktops desktops,
    const char *current_app);
void overview_close(struct overview *overview);
enum overview_mode overview_current_mode(const struct overview *overview);
// The window is going away (unmapped or destroyed): never hand it back again.
void overview_forget(struct overview *overview, void *window);

// Input while open, in layout coordinates.
void overview_pointer_motion(struct overview *overview, double x, double y);
void overview_pointer_button(struct overview *overview, double x, double y, uint32_t button, bool pressed);
void overview_tap(struct overview *overview, double x, double y);
// `keysym` is the xkb keysym, `codepoint` the character it types (0 for none).
void overview_key(struct overview *overview, uint32_t keysym, uint32_t codepoint);

// Pure helpers, exposed for the tests.
// True once a press has moved far enough to be a drag (KDE's DragHandler threshold).
bool overview_drag_started(double press_x, double press_y, double x, double y);
// Case-insensitive (ASCII) substring match of `filter` in the title or app id; an empty filter matches all.
bool overview_text_matches(const char *title, const char *app_id, const char *filter);
// The box KDE's WindowHeap would move to from `from` in direction (dx, dy); `count` when there is none.
size_t overview_next(const struct wlr_box *boxes, size_t count, size_t from, int dx, int dy);
// Grid View's shape for `count` desktops in `rows` rows.
void overview_grid_shape(unsigned count, unsigned rows, unsigned *columns, unsigned *rows_out);
// Appends the UTF-8 for `codepoint` to `text` (size bytes) if it fits; removes the last character for 0.
bool overview_edit_text(char *text, size_t size, uint32_t codepoint);

#endif
