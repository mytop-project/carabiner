// Legacy X11 App Support as KDE's page writes it and KWin 6.8 applies it (tracker #1017, piece K, K25).

#include <stdio.h>

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "xwayland_settings.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static void test_kwinrc(void) {
    struct xwayland_settings s;
    xwayland_settings_from_kwinrc(NULL, &s);
    CHECK(s.eavesdrops == XWAYLAND_EAVESDROPS_COMBINATIONS && !s.eavesdrops_mouse);   // KDE's defaults
    xwayland_settings_from_kwinrc("[Xwayland]\nXwaylandEavesdrops=None\n", &s);
    CHECK(s.eavesdrops == XWAYLAND_EAVESDROPS_NONE);
    xwayland_settings_from_kwinrc("[Xwayland]\nXwaylandEavesdrops=Modifiers\nXwaylandEavesdropsMouse=true\n", &s);
    CHECK(s.eavesdrops == XWAYLAND_EAVESDROPS_MODIFIERS && s.eavesdrops_mouse);
    xwayland_settings_from_kwinrc("[Xwayland]\nXwaylandEavesdrops=All\n", &s);
    CHECK(s.eavesdrops == XWAYLAND_EAVESDROPS_ALL);
    xwayland_settings_from_kwinrc("[Xwayland]\nXwaylandEavesdrops=3\n", &s);
    CHECK(s.eavesdrops == XWAYLAND_EAVESDROPS_ALL);
    xwayland_settings_from_kwinrc("[Xwayland]\nXwaylandEavesdrops=Everything\nXwaylandEavesdropsMouse=maybe\n", &s);
    CHECK(s.eavesdrops == XWAYLAND_EAVESDROPS_COMBINATIONS && !s.eavesdrops_mouse);
    xwayland_settings_from_kwinrc("[Windows]\nXwaylandEavesdrops=All\n", &s);
    CHECK(s.eavesdrops == XWAYLAND_EAVESDROPS_COMBINATIONS);
}

static void test_classes(void) {
    CHECK(xwayland_settings_keysym_is_character(XKB_KEY_a));
    CHECK(xwayland_settings_keysym_is_character(XKB_KEY_A));
    CHECK(xwayland_settings_keysym_is_character(XKB_KEY_space));
    CHECK(xwayland_settings_keysym_is_character(XKB_KEY_KP_1));
    CHECK(xwayland_settings_keysym_is_character(XKB_KEY_Cyrillic_a));
    CHECK(!xwayland_settings_keysym_is_character(XKB_KEY_Return));
    CHECK(!xwayland_settings_keysym_is_character(XKB_KEY_Tab));
    CHECK(!xwayland_settings_keysym_is_character(XKB_KEY_BackSpace));
    CHECK(!xwayland_settings_keysym_is_character(XKB_KEY_Escape));
    CHECK(!xwayland_settings_keysym_is_character(XKB_KEY_Delete));
    CHECK(!xwayland_settings_keysym_is_character(XKB_KEY_F5));
    CHECK(!xwayland_settings_keysym_is_character(XKB_KEY_Control_L));
    CHECK(!xwayland_settings_keysym_is_character(XKB_KEY_XF86AudioPlay));
    CHECK(xwayland_settings_keysym_is_excluded(XKB_KEY_Multi_key));
    CHECK(xwayland_settings_keysym_is_excluded(XKB_KEY_Kanji));
    CHECK(xwayland_settings_keysym_is_excluded(XKB_KEY_Hangul));
    CHECK(xwayland_settings_keysym_is_excluded(XKB_KEY_Mode_switch));
    CHECK(xwayland_settings_keysym_is_excluded(XKB_KEY_dead_acute));
    CHECK(!xwayland_settings_keysym_is_excluded(XKB_KEY_Shift_L));
    CHECK(!xwayland_settings_keysym_is_excluded(XKB_KEY_F1));
}

static void test_filter(void) {
    struct xwayland_settings none = {XWAYLAND_EAVESDROPS_NONE, true};
    struct xwayland_settings modifiers = {XWAYLAND_EAVESDROPS_MODIFIERS, false};
    struct xwayland_settings combinations = {XWAYLAND_EAVESDROPS_COMBINATIONS, true};
    struct xwayland_settings all = {XWAYLAND_EAVESDROPS_ALL, false};
    // None: nothing, mouse setting or not.
    CHECK(!xwayland_settings_key_shared(&none, XKB_KEY_Control_L, false, false, false));
    CHECK(!xwayland_settings_button_shared(&none, BTN_SIDE));
    // Modifiers: non-character keys only, typing is never shared, even with Control held.
    CHECK(xwayland_settings_key_shared(&modifiers, XKB_KEY_Control_L, false, false, false));
    CHECK(xwayland_settings_key_shared(&modifiers, XKB_KEY_Super_L, false, false, false));
    CHECK(xwayland_settings_key_shared(&modifiers, XKB_KEY_F9, false, false, false));
    CHECK(!xwayland_settings_key_shared(&modifiers, XKB_KEY_a, false, false, false));
    CHECK(!xwayland_settings_key_shared(&modifiers, XKB_KEY_a, true, false, false));
    CHECK(!xwayland_settings_key_shared(&modifiers, XKB_KEY_dead_grave, false, false, false));
    CHECK(!xwayland_settings_button_shared(&modifiers, BTN_SIDE));   // mouse off
    // Combinations: plus any key with Control, Alt or Meta; plain typing and Shift+letter stay private.
    CHECK(xwayland_settings_key_shared(&combinations, XKB_KEY_a, true, false, false));
    CHECK(xwayland_settings_key_shared(&combinations, XKB_KEY_k, false, true, false));
    CHECK(xwayland_settings_key_shared(&combinations, XKB_KEY_e, false, false, true));
    CHECK(!xwayland_settings_key_shared(&combinations, XKB_KEY_a, false, false, false));
    CHECK(!xwayland_settings_key_shared(&combinations, XKB_KEY_A, false, false, false));
    CHECK(xwayland_settings_key_shared(&combinations, XKB_KEY_Escape, false, false, false));
    // Mouse: only buttons beyond left, middle and right.
    CHECK(xwayland_settings_button_shared(&combinations, BTN_SIDE));
    CHECK(xwayland_settings_button_shared(&combinations, BTN_EXTRA));
    CHECK(!xwayland_settings_button_shared(&combinations, BTN_LEFT));
    CHECK(!xwayland_settings_button_shared(&combinations, BTN_RIGHT));
    CHECK(!xwayland_settings_button_shared(&combinations, BTN_MIDDLE));
    // All: every key.
    CHECK(xwayland_settings_key_shared(&all, XKB_KEY_a, false, false, false));
    CHECK(xwayland_settings_key_shared(&all, XKB_KEY_dead_grave, false, false, false));
}

static void test_secret_fields(void) {
    CHECK(xwayland_settings_field_is_secret(0, 8));      // password
    CHECK(xwayland_settings_field_is_secret(0, 9));      // PIN
    CHECK(xwayland_settings_field_is_secret(0x40, 0));   // hidden text
    CHECK(xwayland_settings_field_is_secret(0x80, 0));   // sensitive data
    CHECK(!xwayland_settings_field_is_secret(0x1 | 0x2, 0));
    CHECK(!xwayland_settings_field_is_secret(0, 6));     // email
}

int main(void) {
    test_kwinrc();
    test_classes();
    test_filter();
    test_secret_fields();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("xwayland settings: all checks passed\n");
    return 0;
}
