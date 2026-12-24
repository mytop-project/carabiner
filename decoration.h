// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// Server-side window decorations drawn the way KWin draws them (tracker #1017, K21). KDE's decoration plug-ins
// (Breeze, Aurorae) are Qt, so they run in the rainbow-decoration helper process; this module starts it, keeps
// one decoration per window, shows what the helper drew in the window's scene tree, and turns pointer input on
// the frame into decoration events, moves, resizes and window requests, as KWin's DecorationEventFilter and
// Window::processDecoration* do. Nothing from a client reaches the helper but the title, the app id, the size
// and the state; nothing from the helper is used before it is checked.

#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>
#include <wayland-server-core.h>

struct wlr_scene_node;
struct wlr_scene_tree;
struct decoration;
struct decoration_manager;

enum { DECORATION_SECTION_TITLEBAR = 9 };  // rdp_section's titlebar, for double_click

enum decoration_request {
    DECORATION_REQUEST_CLOSE = 1,
    DECORATION_REQUEST_MINIMIZE,
    DECORATION_REQUEST_TOGGLE_MAXIMIZE,
    DECORATION_REQUEST_CONTEXT_HELP,
    DECORATION_REQUEST_TOGGLE_ON_ALL_DESKTOPS,
    DECORATION_REQUEST_TOGGLE_SHADE,
    DECORATION_REQUEST_TOGGLE_KEEP_ABOVE,
    DECORATION_REQUEST_TOGGLE_KEEP_BELOW,
    DECORATION_REQUEST_SHOW_WINDOW_MENU,
    DECORATION_REQUEST_TOGGLE_EXCLUDE_FROM_CAPTURE,
    DECORATION_REQUEST_SHOW_APPLICATION_MENU,
};

struct decoration_box {
    int x, y, width, height;
};

struct decoration_host {
    void *data;
    struct wl_event_loop *loop;
    const char *helper_path;  // NULL or not executable: no server-side decorations
    // Hands a started child process to the compositor's reaper.
    void (*track_child)(void *data, pid_t pid);
    // A decoration plug-in is (or is no longer) loaded: choose decoration modes again.
    void (*ready_changed)(void *data, bool ready);

    // Per window: these get the window_data given to decoration_create.
    // The borders changed: lay the window out again so its outer frame keeps its size.
    void (*extents_changed)(void *window_data);
    // A button or a titlebar action asked for something. x, y, width, height: the button, frame coordinates.
    void (*request)(void *window_data, enum decoration_request request, uint32_t buttons,
        int x, int y, int width, int height);
    // A press on the titlebar or an edge, dragged past the drag distance: start the move or the resize.
    // edges: WLR_EDGE_* (0 for a move).
    void (*begin_grab)(void *window_data, uint32_t edges);
    // The cursor shape for where the pointer is on the frame changed (an xcursor name).
    void (*cursor_changed)(void *window_data, const char *name);
    // A left double click the decoration didn't take, on section (an rdp_section). Unset: the helper's
    // TitlebarDoubleClickCommand.
    void (*double_click)(void *window_data, uint32_t section);
    // A press the decoration didn't take: run the titlebar mouse command for button (0 left, 1 middle, 2 right).
    // Return true when no move or resize may start from a drag after it (it started one, or opened a menu).
    // Unset: a right press on the titlebar asks for the window menu.
    bool (*press_command)(void *window_data, uint32_t button);

    // Button tooltips. tooltip_tree: where they go, above the windows; NULL for none. pointer_place: the
    // pointer in layout coordinates, the cursor's size and the box of the display it is on; false when unknown.
    struct wlr_scene_tree *tooltip_tree;
    bool (*pointer_place)(void *data, double *x, double *y, int *cursor_size, struct decoration_box *screen);
};

struct decoration_manager *decoration_manager_create(const struct decoration_host *host);
// For tests: talk to an already connected helper on fd (a SOCK_SEQPACKET socket, taken over).
struct decoration_manager *decoration_manager_create_for_fd(const struct decoration_host *host, int fd);
void decoration_manager_destroy(struct decoration_manager *manager);
// A plug-in is loaded and decorations can be drawn.
bool decoration_manager_ready(const struct decoration_manager *manager);

struct decoration_extents {
    int left, top, right, bottom;
};

struct decoration_state {
    int width, height;     // client area, logical pixels
    float scale;           // the display's scale
    bool active, fullscreen;
    // KWin's MaximizeHorizontal and MaximizeVertical: both for a full maximize, one for a one-way maximize.
    bool maximized_horizontal, maximized_vertical;
    bool closeable, maximizable, minimizable, movable, resizable, modal;
    bool keep_above, keep_below;
    uint32_t adjacent_edges;  // WLR_EDGE_* the window is tiled against
};

// A decoration for one window; its nodes go into window_tree, below the client surface.
struct decoration *decoration_create(struct decoration_manager *manager, struct wlr_scene_tree *window_tree,
    void *window_data);
void decoration_destroy(struct decoration *decoration);
// Whether this window gets a server-side decoration (it asked for one). Fullscreen hides it anyway.
void decoration_set_wanted(struct decoration *decoration, bool wanted);
bool decoration_wanted(const struct decoration *decoration);
void decoration_set_state(struct decoration *decoration, const struct decoration_state *state);
void decoration_set_title(struct decoration *decoration, const char *title);
void decoration_set_app_id(struct decoration *decoration, const char *app_id);
// The space the frame takes around the client area; zero when nothing is drawn.
struct decoration_extents decoration_extents(const struct decoration *decoration);
// Whether node is part of this decoration's frame (for hit tests; shadows take no input).
bool decoration_owns_node(const struct decoration *decoration, const struct wlr_scene_node *node);

// Pointer input on the frame. x, y: logical pixels from the frame's top-left corner.
void decoration_pointer_motion(struct decoration *decoration, double x, double y, uint32_t time_msec);
void decoration_pointer_leave(struct decoration *decoration);
// button: a linux input code (BTN_LEFT...). modifiers: WLR_MODIFIER_* of the keyboard.
void decoration_pointer_button(struct decoration *decoration, uint32_t button, bool pressed, uint32_t time_msec,
    uint32_t modifiers);
// delta: wlroots' axis value (15 per wheel step, positive down/right).
void decoration_pointer_axis(struct decoration *decoration, bool horizontal, double delta, uint32_t time_msec);
// Something else took the pointer mid-press (a menu opened): release every held button in the decoration.
void decoration_pointer_cancel(struct decoration *decoration);
// Touch on the frame, as KWin's DecorationEventFilter::touchDown/touchMotion/touchUp: the first finger is played
// as the left button (a hover move to it, a press, then moves; lifting releases and leaves). x, y: frame
// coordinates. Each returns true when the event belongs to the decoration (other fingers that land while one is
// down are swallowed) and false when the caller should handle it. Only one decoration may hold a finger at a
// time: the caller keeps which one. A move or resize that begin_grab starts from a touch must follow the finger.
bool decoration_touch_down(struct decoration *decoration, int32_t id, double x, double y, uint32_t time_msec,
    uint32_t modifiers);
bool decoration_touch_motion(struct decoration *decoration, int32_t id, double x, double y, uint32_t time_msec);
bool decoration_touch_up(struct decoration *decoration, int32_t id, uint32_t time_msec, uint32_t modifiers);
// The finger was cancelled (the compositor took the touch sequence): release without a click.
void decoration_touch_cancel(struct decoration *decoration);
bool decoration_touching(const struct decoration *decoration);
// Pens on the frame go through decoration_pointer_*, as KWin's tabletToolEvent does: proximity in and motion are
// pointer motion, the tip is the left button, proximity out is a leave.
// A move or resize the decoration started has ended (the button came up during the grab).
void decoration_grab_ended(struct decoration *decoration);
// The xcursor name for the pointer's place on the frame.
const char *decoration_cursor(const struct decoration *decoration);

// Pure helpers, exposed for tests.
// Where a width x height tooltip goes for the pointer at x, y, as Qt's QTipLabel::placeTip puts one.
void decoration_place_tooltip(double x, double y, int cursor_size, struct decoration_box screen, int width,
    int height, int *out_x, int *out_y);
uint32_t decoration_section_edges(uint32_t section);       // rdp_section -> WLR_EDGE_*
const char *decoration_section_cursor(uint32_t section);  // rdp_section -> xcursor name
