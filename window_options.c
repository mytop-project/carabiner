#include "window_options.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "kconfig_file.h"

void window_options_defaults(struct window_options *options) {
    // kwin.kcfg, groups [Windows] and [MouseBindings].
    *options = (struct window_options){
        .focus_policy = WINDOW_FOCUS_CLICK,
        .next_focus_prefers_mouse = false,
        .click_raise = true,
        .auto_raise = false,
        .auto_raise_interval_ms = 750,
        .delay_focus_interval_ms = 300,
        .command_all_key = WINDOW_KEY_META,
        .command_all = {WINDOW_MOUSE_ACTIVATE_RAISE_AND_MOVE, WINDOW_MOUSE_TOGGLE_RAISE_AND_LOWER,
            WINDOW_MOUSE_ACTIVATE_RAISE_AND_RESIZE},
        .command_all_wheel = WINDOW_WHEEL_NOTHING,
        .command_window = {WINDOW_MOUSE_ACTIVATE_RAISE_ON_RELEASE_AND_PASS_CLICK,
            WINDOW_MOUSE_ACTIVATE_AND_PASS_CLICK, WINDOW_MOUSE_ACTIVATE_AND_PASS_CLICK},
        .command_active_titlebar = {WINDOW_MOUSE_RAISE, WINDOW_MOUSE_NOTHING, WINDOW_MOUSE_OPERATIONS_MENU},
        .command_inactive_titlebar = {WINDOW_MOUSE_ACTIVATE_AND_RAISE, WINDOW_MOUSE_NOTHING,
            WINDOW_MOUSE_OPERATIONS_MENU},
        .command_titlebar_wheel = WINDOW_WHEEL_NOTHING,
        .titlebar_double_click = WINDOW_OP_MAXIMIZE,
        .maximize_button = {WINDOW_OP_MAXIMIZE, WINDOW_OP_MAXIMIZE_VERTICAL, WINDOW_OP_MAXIMIZE_HORIZONTAL},
    };
}

struct name_value {
    const char *name;
    int value;
};

static const struct name_value mouse_commands[] = {
    {"raise", WINDOW_MOUSE_RAISE},
    {"lower", WINDOW_MOUSE_LOWER},
    {"operations menu", WINDOW_MOUSE_OPERATIONS_MENU},
    {"toggle raise and lower", WINDOW_MOUSE_TOGGLE_RAISE_AND_LOWER},
    {"activate and raise", WINDOW_MOUSE_ACTIVATE_AND_RAISE},
    {"activate and lower", WINDOW_MOUSE_ACTIVATE_AND_LOWER},
    {"activate", WINDOW_MOUSE_ACTIVATE},
    {"activate, pass click and raise on release", WINDOW_MOUSE_ACTIVATE_RAISE_ON_RELEASE_AND_PASS_CLICK},
    {"activate, raise and pass click", WINDOW_MOUSE_ACTIVATE_RAISE_AND_PASS_CLICK},
    {"activate and pass click", WINDOW_MOUSE_ACTIVATE_AND_PASS_CLICK},
    {"scroll", WINDOW_MOUSE_NOTHING},
    {"activate and scroll", WINDOW_MOUSE_ACTIVATE_AND_PASS_CLICK},
    {"activate, raise and scroll", WINDOW_MOUSE_ACTIVATE_RAISE_AND_PASS_CLICK},
    {"activate, raise and move", WINDOW_MOUSE_ACTIVATE_RAISE_AND_MOVE},
    {"activate, raise and resize", WINDOW_MOUSE_ACTIVATE_RAISE_AND_RESIZE},
    {"move", WINDOW_MOUSE_MOVE},
    {"resize", WINDOW_MOUSE_RESIZE},
    {"minimize", WINDOW_MOUSE_MINIMIZE},
    {"close", WINDOW_MOUSE_CLOSE},
    {"increase opacity", WINDOW_MOUSE_OPACITY_MORE},
    {"decrease opacity", WINDOW_MOUSE_OPACITY_LESS},
    {"nothing", WINDOW_MOUSE_NOTHING},
};

static const struct name_value wheel_commands[] = {
    {"raise/lower", WINDOW_WHEEL_RAISE_LOWER},
    {"maximize/restore", WINDOW_WHEEL_MAXIMIZE_RESTORE},
    {"above/below", WINDOW_WHEEL_ABOVE_BELOW},
    {"previous/next desktop", WINDOW_WHEEL_DESKTOP},
    {"change opacity", WINDOW_WHEEL_OPACITY},
    {"nothing", WINDOW_WHEEL_NOTHING},
};

// Options::windowOperation compares these case-sensitively.
static const struct name_value window_operations[] = {
    {"Move", WINDOW_OP_MOVE},
    {"Resize", WINDOW_OP_RESIZE},
    {"Maximize", WINDOW_OP_MAXIMIZE},
    {"Minimize", WINDOW_OP_MINIMIZE},
    {"Close", WINDOW_OP_CLOSE},
    {"OnAllDesktops", WINDOW_OP_ON_ALL_DESKTOPS},
    {"Maximize (vertical only)", WINDOW_OP_MAXIMIZE_VERTICAL},
    {"Maximize (horizontal only)", WINDOW_OP_MAXIMIZE_HORIZONTAL},
    {"Lower", WINDOW_OP_LOWER},
};

static int lookup(const struct name_value *table, size_t count, const char *name, bool ignore_case, int fallback,
        bool *found) {
    for (size_t i = 0; name && i < count; i++) {
        if (ignore_case ? !strcasecmp(table[i].name, name) : !strcmp(table[i].name, name)) {
            if (found) *found = true;
            return table[i].value;
        }
    }
    if (found) *found = false;
    return fallback;
}

#define COUNT(table) (sizeof(table) / sizeof((table)[0]))

enum window_mouse_command window_mouse_command_from_name(const char *name) {
    return lookup(mouse_commands, COUNT(mouse_commands), name, true, WINDOW_MOUSE_NOTHING, NULL);
}

enum window_wheel_command window_wheel_command_from_name(const char *name) {
    return lookup(wheel_commands, COUNT(wheel_commands), name, true, WINDOW_WHEEL_NOTHING, NULL);
}

enum window_operation window_operation_from_name(const char *name) {
    return lookup(window_operations, COUNT(window_operations), name, false, WINDOW_OP_NONE, NULL);
}

static void read_mouse(const char *text, const char *key, enum window_mouse_command *out) {
    char value[96];
    bool found = false;
    if (!kconfig_text_value(text, "MouseBindings", key, value, sizeof(value))) return;
    const int command = lookup(mouse_commands, COUNT(mouse_commands), value, true, 0, &found);
    if (found) *out = command;
}

static void read_wheel(const char *text, const char *key, enum window_wheel_command *out) {
    char value[96];
    bool found = false;
    if (!kconfig_text_value(text, "MouseBindings", key, value, sizeof(value))) return;
    const int command = lookup(wheel_commands, COUNT(wheel_commands), value, true, 0, &found);
    if (found) *out = command;
}

static void read_operation(const char *text, const char *key, enum window_operation *out) {
    char value[96];
    bool found = false;
    if (!kconfig_text_value(text, "Windows", key, value, sizeof(value))) return;
    const int operation = lookup(window_operations, COUNT(window_operations), value, false, 0, &found);
    if (found) *out = operation;
}

static void read_bool(const char *text, const char *key, bool *out) {
    char value[32];
    if (!kconfig_text_value(text, "Windows", key, value, sizeof(value))) return;
    if (!strcasecmp(value, "true") || !strcasecmp(value, "on") || !strcasecmp(value, "yes") || !strcmp(value, "1")) {
        *out = true;
    } else if (!strcasecmp(value, "false") || !strcasecmp(value, "off") || !strcasecmp(value, "no")
            || !strcmp(value, "0")) {
        *out = false;
    }
}

static void read_interval(const char *text, const char *key, int *out) {
    char value[32];
    if (!kconfig_text_value(text, "Windows", key, value, sizeof(value))) return;
    char *end = NULL;
    const long number = strtol(value, &end, 10);
    if (end != value && !*end && number >= 0 && number <= 60000) *out = (int)number;
}

void window_options_from_kwinrc(const char *text, struct window_options *options) {
    window_options_defaults(options);
    if (!text) return;
    char value[64];
    // KConfig writes an enum entry by its choice name; older files may hold the number.
    if (kconfig_text_value(text, "Windows", "FocusPolicy", value, sizeof(value))) {
        static const struct name_value policies[] = {
            {"ClickToFocus", WINDOW_FOCUS_CLICK}, {"FocusFollowsMouse", WINDOW_FOCUS_FOLLOWS_MOUSE},
            {"FocusUnderMouse", WINDOW_FOCUS_UNDER_MOUSE}, {"FocusStrictlyUnderMouse", WINDOW_FOCUS_STRICTLY_UNDER_MOUSE},
            {"0", WINDOW_FOCUS_CLICK}, {"1", WINDOW_FOCUS_FOLLOWS_MOUSE}, {"2", WINDOW_FOCUS_UNDER_MOUSE},
            {"3", WINDOW_FOCUS_STRICTLY_UNDER_MOUSE},
        };
        options->focus_policy = lookup(policies, COUNT(policies), value, false, WINDOW_FOCUS_CLICK, NULL);
    }
    read_bool(text, "NextFocusPrefersMouse", &options->next_focus_prefers_mouse);
    read_bool(text, "ClickRaise", &options->click_raise);
    read_bool(text, "AutoRaise", &options->auto_raise);
    read_interval(text, "AutoRaiseInterval", &options->auto_raise_interval_ms);
    read_interval(text, "DelayFocusInterval", &options->delay_focus_interval_ms);
    read_operation(text, "TitlebarDoubleClickCommand", &options->titlebar_double_click);
    read_operation(text, "MaximizeButtonLeftClickCommand", &options->maximize_button[0]);
    read_operation(text, "MaximizeButtonMiddleClickCommand", &options->maximize_button[1]);
    read_operation(text, "MaximizeButtonRightClickCommand", &options->maximize_button[2]);

    // Options::loadConfig: anything but "Meta" means Alt.
    if (kconfig_text_value(text, "MouseBindings", "CommandAllKey", value, sizeof(value))) {
        options->command_all_key = !strcmp(value, "Meta") ? WINDOW_KEY_META : WINDOW_KEY_ALT;
    }
    static const char *const all[] = {"CommandAll1", "CommandAll2", "CommandAll3"};
    static const char *const window[] = {"CommandWindow1", "CommandWindow2", "CommandWindow3"};
    static const char *const active[] = {"CommandActiveTitlebar1", "CommandActiveTitlebar2", "CommandActiveTitlebar3"};
    static const char *const inactive[] = {"CommandInactiveTitlebar1", "CommandInactiveTitlebar2",
        "CommandInactiveTitlebar3"};
    for (int i = 0; i < WINDOW_BUTTON_COUNT; i++) {
        read_mouse(text, all[i], &options->command_all[i]);
        read_mouse(text, window[i], &options->command_window[i]);
        read_mouse(text, active[i], &options->command_active_titlebar[i]);
        read_mouse(text, inactive[i], &options->command_inactive_titlebar[i]);
    }
    read_wheel(text, "CommandAllWheel", &options->command_all_wheel);
    read_wheel(text, "CommandTitlebarWheel", &options->command_titlebar_wheel);
}

bool window_mouse_command_consumes(enum window_mouse_command command, bool active) {
    switch (command) {
    case WINDOW_MOUSE_RAISE:
    case WINDOW_MOUSE_LOWER:
    case WINDOW_MOUSE_OPERATIONS_MENU:
    case WINDOW_MOUSE_TOGGLE_RAISE_AND_LOWER:
    case WINDOW_MOUSE_MINIMIZE:
    case WINDOW_MOUSE_OPACITY_MORE:
    case WINDOW_MOUSE_OPACITY_LESS:
    case WINDOW_MOUSE_CLOSE:
    case WINDOW_MOUSE_RESIZE:
    case WINDOW_MOUSE_ACTIVATE_RAISE_AND_RESIZE:
    case WINDOW_MOUSE_MOVE:
    case WINDOW_MOUSE_ACTIVATE_RAISE_AND_MOVE:
        return true;
    case WINDOW_MOUSE_ACTIVATE_AND_LOWER:
    case WINDOW_MOUSE_ACTIVATE_AND_RAISE:
    case WINDOW_MOUSE_ACTIVATE:
        return !active;
    case WINDOW_MOUSE_ACTIVATE_RAISE_AND_PASS_CLICK:
    case WINDOW_MOUSE_ACTIVATE_RAISE_ON_RELEASE_AND_PASS_CLICK:
    case WINDOW_MOUSE_ACTIVATE_AND_PASS_CLICK:
    case WINDOW_MOUSE_NOTHING:
        return false;
    }
    return false;
}

bool window_focus_follows_pointer(enum window_focus_policy policy) {
    return policy != WINDOW_FOCUS_CLICK;
}

uint32_t window_resize_edges_at(double x, double y, double width, double height) {
    if (width <= 0 || height <= 0) return WINDOW_EDGE_BOTTOM | WINDOW_EDGE_RIGHT;
    // KWin takes the pointer offset in whole pixels and compares it with fractions of the real size.
    const int ix = (int)x, iy = (int)y;
    const bool left = ix < width / 3, right = ix >= 2 * width / 3;
    const bool top = iy < height / 3, bottom = iy >= 2 * height / 3;
    uint32_t edges = 0;
    if (top || bottom) {
        edges = top ? WINDOW_EDGE_TOP : WINDOW_EDGE_BOTTOM;
        if (left) edges |= WINDOW_EDGE_LEFT;
        else if (right) edges |= WINDOW_EDGE_RIGHT;
    } else {
        edges = ix < width / 2 ? WINDOW_EDGE_LEFT : WINDOW_EDGE_RIGHT;
    }
    return edges;
}
