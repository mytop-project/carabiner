// Window behaviour settings read from kwinrc as KWin reads them (tracker #1017, piece E, K9).

#include <stdio.h>
#include <string.h>

#include "window_options.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static void test_defaults(void) {
    struct window_options o;
    window_options_from_kwinrc(NULL, &o);
    CHECK(o.focus_policy == WINDOW_FOCUS_CLICK);
    CHECK(o.click_raise && !o.auto_raise && !o.next_focus_prefers_mouse);
    CHECK(o.auto_raise_interval_ms == 750 && o.delay_focus_interval_ms == 300);
    CHECK(o.command_all_key == WINDOW_KEY_META);
    CHECK(o.command_all[0] == WINDOW_MOUSE_ACTIVATE_RAISE_AND_MOVE);
    CHECK(o.command_all[1] == WINDOW_MOUSE_TOGGLE_RAISE_AND_LOWER);
    CHECK(o.command_all[2] == WINDOW_MOUSE_ACTIVATE_RAISE_AND_RESIZE);
    CHECK(o.command_window[0] == WINDOW_MOUSE_ACTIVATE_RAISE_ON_RELEASE_AND_PASS_CLICK);
    CHECK(o.command_active_titlebar[2] == WINDOW_MOUSE_OPERATIONS_MENU);
    CHECK(o.command_inactive_titlebar[0] == WINDOW_MOUSE_ACTIVATE_AND_RAISE);
    CHECK(o.titlebar_double_click == WINDOW_OP_MAXIMIZE);
    CHECK(o.maximize_button[1] == WINDOW_OP_MAXIMIZE_VERTICAL);
    CHECK(o.maximize_button[2] == WINDOW_OP_MAXIMIZE_HORIZONTAL);
}

static void test_kwinrc(void) {
    // What KDE's Window Behavior page writes.
    const char *kwinrc =
        "[MouseBindings]\nCommandAllKey=Alt\nCommandAll1=Move\nCommandAll3=Resize\nCommandAllWheel=Raise/Lower\n"
        "CommandActiveTitlebar2=Close\nCommandWindow1=Activate and pass click\nCommandAll2=bogus\n"
        "\n[Windows]\nFocusPolicy=FocusStrictlyUnderMouse\nClickRaise=false\nAutoRaise=true\nAutoRaiseInterval=200\n"
        "DelayFocusInterval=0\nTitlebarDoubleClickCommand=Minimize\nMaximizeButtonMiddleClickCommand=Close\n"
        "NextFocusPrefersMouse=true\n";
    struct window_options o;
    window_options_from_kwinrc(kwinrc, &o);
    CHECK(o.command_all_key == WINDOW_KEY_ALT);
    CHECK(o.command_all[0] == WINDOW_MOUSE_MOVE);
    CHECK(o.command_all[1] == WINDOW_MOUSE_TOGGLE_RAISE_AND_LOWER); // unknown name keeps the default
    CHECK(o.command_all[2] == WINDOW_MOUSE_RESIZE);
    CHECK(o.command_all_wheel == WINDOW_WHEEL_RAISE_LOWER);
    CHECK(o.command_active_titlebar[1] == WINDOW_MOUSE_CLOSE);
    CHECK(o.command_window[0] == WINDOW_MOUSE_ACTIVATE_AND_PASS_CLICK);
    CHECK(o.focus_policy == WINDOW_FOCUS_STRICTLY_UNDER_MOUSE);
    CHECK(!o.click_raise && o.auto_raise && o.next_focus_prefers_mouse);
    CHECK(o.auto_raise_interval_ms == 200 && o.delay_focus_interval_ms == 0);
    CHECK(o.titlebar_double_click == WINDOW_OP_MINIMIZE);
    CHECK(o.maximize_button[0] == WINDOW_OP_MAXIMIZE && o.maximize_button[1] == WINDOW_OP_CLOSE);

    // Older files store the focus policy as a number; nonsense intervals keep the default.
    window_options_from_kwinrc("[Windows]\nFocusPolicy=1\nAutoRaiseInterval=-5\nDelayFocusInterval=abc\n", &o);
    CHECK(o.focus_policy == WINDOW_FOCUS_FOLLOWS_MOUSE);
    CHECK(o.auto_raise_interval_ms == 750 && o.delay_focus_interval_ms == 300);
    // Anything but "Meta" is Alt, as Options::loadConfig reads it.
    window_options_from_kwinrc("[MouseBindings]\nCommandAllKey=Super\n", &o);
    CHECK(o.command_all_key == WINDOW_KEY_ALT);
}

static void test_names(void) {
    CHECK(window_mouse_command_from_name("Activate, Raise and Move") == WINDOW_MOUSE_ACTIVATE_RAISE_AND_MOVE);
    CHECK(window_mouse_command_from_name("Activate and scroll") == WINDOW_MOUSE_ACTIVATE_AND_PASS_CLICK);
    CHECK(window_mouse_command_from_name("Scroll") == WINDOW_MOUSE_NOTHING);
    CHECK(window_mouse_command_from_name(NULL) == WINDOW_MOUSE_NOTHING);
    CHECK(window_wheel_command_from_name("Maximize/Restore") == WINDOW_WHEEL_MAXIMIZE_RESTORE);
    CHECK(window_operation_from_name("OnAllDesktops") == WINDOW_OP_ON_ALL_DESKTOPS);
    CHECK(window_operation_from_name("maximize") == WINDOW_OP_NONE); // case matters, as in KWin
}

static void test_consumes(void) {
    CHECK(window_mouse_command_consumes(WINDOW_MOUSE_ACTIVATE_RAISE_AND_MOVE, true));
    CHECK(window_mouse_command_consumes(WINDOW_MOUSE_TOGGLE_RAISE_AND_LOWER, false));
    CHECK(window_mouse_command_consumes(WINDOW_MOUSE_ACTIVATE_AND_RAISE, false));
    CHECK(!window_mouse_command_consumes(WINDOW_MOUSE_ACTIVATE_AND_RAISE, true));
    CHECK(!window_mouse_command_consumes(WINDOW_MOUSE_ACTIVATE_RAISE_ON_RELEASE_AND_PASS_CLICK, false));
    CHECK(!window_mouse_command_consumes(WINDOW_MOUSE_NOTHING, false));
    CHECK(!window_focus_follows_pointer(WINDOW_FOCUS_CLICK));
    CHECK(window_focus_follows_pointer(WINDOW_FOCUS_UNDER_MOUSE));
}

static void test_resize_edges(void) {
    // A 300x300 window: corners in the outer thirds, sides in the middle band.
    CHECK(window_resize_edges_at(10, 10, 300, 300) == (WINDOW_EDGE_TOP | WINDOW_EDGE_LEFT));
    CHECK(window_resize_edges_at(150, 10, 300, 300) == WINDOW_EDGE_TOP);
    CHECK(window_resize_edges_at(290, 290, 300, 300) == (WINDOW_EDGE_BOTTOM | WINDOW_EDGE_RIGHT));
    CHECK(window_resize_edges_at(120, 150, 300, 300) == WINDOW_EDGE_LEFT);
    CHECK(window_resize_edges_at(160, 150, 300, 300) == WINDOW_EDGE_RIGHT);
    CHECK(window_resize_edges_at(5, 5, 0, 0) == (WINDOW_EDGE_BOTTOM | WINDOW_EDGE_RIGHT));
}

int main(void) {
    test_defaults();
    test_kwinrc();
    test_names();
    test_consumes();
    test_resize_edges();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
