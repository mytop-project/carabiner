// The window menu (Alt+F3, an app's "show window menu" request, a titlebar right click), as KWin's
// UserActionsMenu has it (tracker #1017, piece E, item K9; UserActionsMenu::init in useractions.cpp).
//
// Drawn by the compositor itself, like the trusted prompt, so no program can draw over it or imitate it; main.c
// gives it keys and clicks from the physical seat only and runs the command chosen. This module holds the
// entries, where they go, what a click or key does, and draws each panel.
#ifndef MYTOP_WINDOW_MENU_H
#define MYTOP_WINDOW_MENU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum window_menu_command {
    WINDOW_MENU_NONE,
    WINDOW_MENU_MOVE_TO_DESKTOP,     // argument: desktop index; "Move to <name>": that desktop only
    WINDOW_MENU_TOGGLE_DESKTOP,      // argument: desktop index; the desktop's own entry adds or removes it
    WINDOW_MENU_ALL_DESKTOPS,
    WINDOW_MENU_ADD_TO_NEW_DESKTOP,
    WINDOW_MENU_MOVE_TO_SCREEN,      // argument: screen index
    WINDOW_MENU_MAXIMIZE,
    WINDOW_MENU_MINIMIZE,
    WINDOW_MENU_KEEP_ABOVE,
    WINDOW_MENU_MOVE,
    WINDOW_MENU_RESIZE,
    WINDOW_MENU_KEEP_BELOW,
    WINDOW_MENU_FULLSCREEN,
    WINDOW_MENU_NO_BORDER,
    WINDOW_MENU_EXCLUDE_FROM_CAPTURE,
    WINDOW_MENU_WINDOW_RULES,        // Configure Special Window Settings…
    WINDOW_MENU_APPLICATION_RULES,   // Configure Special Application Settings…
    WINDOW_MENU_CLOSE,
};

#define WINDOW_MENU_MAX_ENTRIES 64 // 25 desktops take 55 entries in the desktop submenu
#define WINDOW_MENU_MAX_DESKTOPS 25
#define WINDOW_MENU_MAX_SCREENS 8
#define WINDOW_MENU_LABEL_MAX 96

enum window_menu_panel_id {
    WINDOW_MENU_MAIN,
    WINDOW_MENU_DESKTOPS,
    WINDOW_MENU_SCREENS,
    WINDOW_MENU_MORE,
    WINDOW_MENU_PANEL_COUNT,
};

struct window_menu_entry {
    char label[WINDOW_MENU_LABEL_MAX]; // shown as is: the '&' mnemonic markers are already taken out
    char mnemonic;                     // the letter after '&', lower case, or 0
    enum window_menu_command command;
    int argument;
    bool separator, checkable, checked, enabled;
    int submenu;                       // enum window_menu_panel_id, or -1
};

struct window_menu_panel {
    struct window_menu_entry entries[WINDOW_MENU_MAX_ENTRIES];
    size_t count;
    int x, y, width, height;           // layout coordinates; height 0 while the panel is closed
    int highlighted;                   // entry index or -1
};

// What the menu needs to know about the window and the desktop.
struct window_menu_window_state {
    int desktop_count;                  // fewer than two desktops leaves the desktop submenu out
    char desktop_names[WINDOW_MENU_MAX_DESKTOPS][64];
    uint32_t on_desktops;               // bit per desktop the window is listed on (window_desktops.h)
    bool on_all_desktops;
    bool can_add_desktop;               // fewer than the 25 desktops KWin allows
    int screen_count, current_screen;   // fewer than two screens leaves the screen submenu out
    char screen_names[WINDOW_MENU_MAX_SCREENS][32];
    bool maximizable, maximized, minimizable, closeable, movable, resizable;
    bool keep_above, keep_below, fullscreenable, fullscreen;
    bool no_border_supported, no_border, exclude_from_capture_supported, exclude_from_capture;
    bool rules_supported;
};

struct window_menu {
    struct window_menu_panel panels[WINDOW_MENU_PANEL_COUNT];
    int open_submenu;     // a panel id, or -1
    int focus_panel;      // the panel the keyboard is in
    int bounds_x, bounds_y, bounds_width, bounds_height; // the display the menu must stay on
};

#define WINDOW_MENU_WIDTH 280
#define WINDOW_MENU_ITEM_HEIGHT 30
#define WINDOW_MENU_SEPARATOR_HEIGHT 9
#define WINDOW_MENU_PADDING 4

void window_menu_build(struct window_menu *menu, const struct window_menu_window_state *state);
// Places the main panel with its top-left corner at the anchor, moved as needed to stay inside the bounds.
void window_menu_place(struct window_menu *menu, int anchor_x, int anchor_y, int bounds_x, int bounds_y,
    int bounds_width, int bounds_height);

struct window_menu_result {
    bool close;                        // the menu is done (a command was chosen, or it was dismissed)
    enum window_menu_command command;  // WINDOW_MENU_NONE when only dismissed
    int argument;
    bool redraw;                       // what is on screen changed
};

// Pointer motion: highlight the entry under the pointer and open its submenu. Outside the menu, nothing.
struct window_menu_result window_menu_pointer_motion(struct window_menu *menu, double x, double y);
// A press: choose the entry under the pointer; outside every open panel, dismiss.
struct window_menu_result window_menu_pointer_press(struct window_menu *menu, double x, double y);
// Whether a point is on an open panel.
bool window_menu_contains(const struct window_menu *menu, double x, double y);

enum window_menu_key {
    WINDOW_MENU_KEY_UP, WINDOW_MENU_KEY_DOWN, WINDOW_MENU_KEY_LEFT, WINDOW_MENU_KEY_RIGHT,
    WINDOW_MENU_KEY_ACTIVATE, WINDOW_MENU_KEY_ESCAPE, WINDOW_MENU_KEY_HOME, WINDOW_MENU_KEY_END,
};
struct window_menu_result window_menu_key(struct window_menu *menu, enum window_menu_key key);
// A letter typed: the entry with that mnemonic in the panel the keyboard is in.
struct window_menu_result window_menu_mnemonic(struct window_menu *menu, char letter);

struct wlr_buffer;
// Draws one open panel at `scale`. NULL for a closed panel or a bad scale.
struct wlr_buffer *window_menu_render(const struct window_menu *menu, enum window_menu_panel_id panel, double scale);

#endif
