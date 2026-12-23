// Window behaviour settings from kwinrc, as KWin reads them (tracker #1017, piece E, item K9): focus policy,
// raising, the modifier-and-button commands (Meta+drag), titlebar and maximize-button actions.
//
// Pure parsing and small decisions only; main.c applies them. Names and defaults are KWin v6.8.4's
// (kwin.kcfg; Options::mouseCommand, Options::mouseWheelCommand, Options::windowOperation in options.cpp).
#ifndef MYTOP_WINDOW_OPTIONS_H
#define MYTOP_WINDOW_OPTIONS_H

#include <stdbool.h>
#include <stdint.h>

// [Windows] FocusPolicy (Options::FocusPolicy).
enum window_focus_policy {
    WINDOW_FOCUS_CLICK,                 // ClickToFocus (default)
    WINDOW_FOCUS_FOLLOWS_MOUSE,         // FocusFollowsMouse: the pointer focuses, leaving a window keeps focus
    WINDOW_FOCUS_UNDER_MOUSE,           // FocusUnderMouse: the window under the pointer has focus
    WINDOW_FOCUS_STRICTLY_UNDER_MOUSE,  // FocusStrictlyUnderMouse: and nothing has focus over the desktop
};

// [MouseBindings] commands (Options::MouseCommand), in KWin's words in the comments.
enum window_mouse_command {
    WINDOW_MOUSE_NOTHING,                      // "Nothing", "Scroll"
    WINDOW_MOUSE_RAISE,                        // "Raise"
    WINDOW_MOUSE_LOWER,                        // "Lower"
    WINDOW_MOUSE_OPERATIONS_MENU,              // "Operations menu"
    WINDOW_MOUSE_TOGGLE_RAISE_AND_LOWER,       // "Toggle raise and lower"
    WINDOW_MOUSE_ACTIVATE_AND_RAISE,           // "Activate and raise"
    WINDOW_MOUSE_ACTIVATE_AND_LOWER,           // "Activate and lower"
    WINDOW_MOUSE_ACTIVATE,                     // "Activate"
    WINDOW_MOUSE_ACTIVATE_RAISE_ON_RELEASE_AND_PASS_CLICK, // "Activate, pass click and raise on release"
    WINDOW_MOUSE_ACTIVATE_RAISE_AND_PASS_CLICK, // "Activate, raise and pass click", "Activate, raise and scroll"
    WINDOW_MOUSE_ACTIVATE_AND_PASS_CLICK,      // "Activate and pass click", "Activate and scroll"
    WINDOW_MOUSE_ACTIVATE_RAISE_AND_MOVE,      // "Activate, raise and move"
    WINDOW_MOUSE_ACTIVATE_RAISE_AND_RESIZE,    // "Activate, raise and resize"
    WINDOW_MOUSE_MOVE,                         // "Move"
    WINDOW_MOUSE_RESIZE,                       // "Resize"
    WINDOW_MOUSE_MINIMIZE,                     // "Minimize"
    WINDOW_MOUSE_CLOSE,                        // "Close"
    WINDOW_MOUSE_OPACITY_MORE,                 // "Increase opacity"
    WINDOW_MOUSE_OPACITY_LESS,                 // "Decrease opacity"
};

// Wheel commands (Options::MouseWheelCommand).
enum window_wheel_command {
    WINDOW_WHEEL_NOTHING,          // "Nothing"
    WINDOW_WHEEL_RAISE_LOWER,      // "Raise/Lower"
    WINDOW_WHEEL_MAXIMIZE_RESTORE, // "Maximize/Restore"
    WINDOW_WHEEL_ABOVE_BELOW,      // "Above/Below"
    WINDOW_WHEEL_DESKTOP,          // "Previous/Next Desktop"
    WINDOW_WHEEL_OPACITY,          // "Change Opacity"
};

// Titlebar double click and maximize-button actions (Options::WindowOperation).
enum window_operation {
    WINDOW_OP_NONE,
    WINDOW_OP_MOVE,             // "Move"
    WINDOW_OP_RESIZE,           // "Resize"
    WINDOW_OP_MAXIMIZE,         // "Maximize"
    WINDOW_OP_MINIMIZE,         // "Minimize"
    WINDOW_OP_CLOSE,            // "Close"
    WINDOW_OP_ON_ALL_DESKTOPS,  // "OnAllDesktops"
    WINDOW_OP_MAXIMIZE_VERTICAL,   // "Maximize (vertical only)"
    WINDOW_OP_MAXIMIZE_HORIZONTAL, // "Maximize (horizontal only)"
    WINDOW_OP_LOWER,            // "Lower"
};

// Which key makes the CommandAll bindings (CommandAllKey: "Meta" or "Alt").
enum window_command_key { WINDOW_KEY_META, WINDOW_KEY_ALT };

#define WINDOW_BUTTON_COUNT 3 // left, middle, right, in that order

struct window_options {
    enum window_focus_policy focus_policy;
    bool next_focus_prefers_mouse;
    bool click_raise;
    bool auto_raise;
    int auto_raise_interval_ms;
    int delay_focus_interval_ms;
    enum window_command_key command_all_key;
    enum window_mouse_command command_all[WINDOW_BUTTON_COUNT];
    enum window_wheel_command command_all_wheel;
    enum window_mouse_command command_window[WINDOW_BUTTON_COUNT];
    enum window_mouse_command command_active_titlebar[WINDOW_BUTTON_COUNT];
    enum window_mouse_command command_inactive_titlebar[WINDOW_BUTTON_COUNT];
    enum window_wheel_command command_titlebar_wheel;
    enum window_operation titlebar_double_click;
    enum window_operation maximize_button[WINDOW_BUTTON_COUNT];
};

void window_options_defaults(struct window_options *options);
// Reads [Windows] and [MouseBindings] from the text of a kwinrc; anything missing or unknown keeps its
// default. NULL `text` gives the defaults.
void window_options_from_kwinrc(const char *text, struct window_options *options);

enum window_mouse_command window_mouse_command_from_name(const char *name);
enum window_wheel_command window_wheel_command_from_name(const char *name);
enum window_operation window_operation_from_name(const char *name);

// Window::mousePressCommandConsumesEvent: whether the press stops at the compositor instead of reaching the
// window. `active` is whether the window already has focus (the Activate commands only consume on others).
bool window_mouse_command_consumes(enum window_mouse_command command, bool active);

// Whether the pointer moving onto a window should give it focus under this policy.
bool window_focus_follows_pointer(enum window_focus_policy policy);

// The edges a Meta+right-drag resizes from, by where in the window the pointer is pressed, as
// Window::performMousePressCommand picks the gravity: thirds of the width and height, the side halves in the
// middle band. Values are wlroots' enum wlr_edges bits.
#define WINDOW_EDGE_TOP 1u
#define WINDOW_EDGE_BOTTOM 2u
#define WINDOW_EDGE_LEFT 4u
#define WINDOW_EDGE_RIGHT 8u
uint32_t window_resize_edges_at(double x, double y, double width, double height);

#endif
