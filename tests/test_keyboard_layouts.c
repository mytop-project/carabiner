// Keyboard layouts as KWin keeps them: settings from kxkbrc and kcminputrc,
// switching, last used, and the SwitchMode policies (tracker #1017 piece A).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "keyboard_layouts.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

struct seen {
    int calls, announced;
    uint32_t last;
};

static void layout_changed(void *data, uint32_t index, bool announce) {
    struct seen *seen = data;
    seen->calls++;
    if (announce) seen->announced++;
    seen->last = index;
}

static const char *two_layouts =
    "[Layout]\nLayoutList=us,de\nVariantList=,nodeadkeys\nDisplayNames=,DE\nUse=true\n";

static void test_settings(void) {
    struct keyboard_settings s;
    keyboard_settings_read(&s, NULL, NULL, 25, 600);
    CHECK(!strcmp(s.model, "pc104"));
    CHECK(s.layout[0] == '\0' && !s.use_options && s.mode == KEYBOARD_SWITCH_GLOBAL);
    CHECK(s.repeat_rate == 25 && s.repeat_delay == 600 && s.numlock == 2);

    keyboard_settings_read(&s,
        "[Layout]\nModel=pc105\nLayoutList=us,de\nVariantList=,nodeadkeys\nOptions=grp:alt_shift_toggle\n"
        "ResetOldOptions=true\nSwitchMode=WinClass\nDisplayNames=,DE\n",
        "[Keyboard]\nRepeatRate=30.5\nRepeatDelay=250\nNumLock=0\n", 25, 600);
    CHECK(!strcmp(s.model, "pc105") && !strcmp(s.layout, "us,de") && !strcmp(s.variant, ",nodeadkeys"));
    CHECK(s.use_options && !strcmp(s.options, "grp:alt_shift_toggle"));
    CHECK(s.mode == KEYBOARD_SWITCH_WINCLASS && !strcmp(s.display_names, ",DE"));
    CHECK(s.repeat_rate == 31 && s.repeat_delay == 250 && s.numlock == 0); // RepeatRate rounds up, as std::ceil

    keyboard_settings_read(&s, "[Layout]\nSwitchMode=Window\n", "[Keyboard]\nKeyRepeat=accent\nRepeatRate=40\n",
        25, 600);
    CHECK(s.mode == KEYBOARD_SWITCH_WINDOW);
    CHECK(s.repeat_rate == 0 && s.repeat_delay == 0); // only "repeat" repeats
    keyboard_settings_read(&s, "[Layout]\nSwitchMode=Desktop\nResetOldOptions=false\nOptions=caps:none\n",
        "[Keyboard]\nRepeatRate=nonsense\nNumLock=7\n", 20, 500);
    CHECK(s.mode == KEYBOARD_SWITCH_DESKTOP && !s.use_options);
    CHECK(s.repeat_rate == 20 && s.repeat_delay == 500 && s.numlock == 2);

    // Xkb::applyEnvironmentRules: the environment fills only empty fields; Options only without ResetOldOptions.
    setenv("XKB_DEFAULT_LAYOUT", "fr", 1);
    setenv("XKB_DEFAULT_VARIANT", "azerty", 1);
    setenv("XKB_DEFAULT_OPTIONS", "compose:ralt", 1);
    struct xkb_rule_names names;
    keyboard_settings_read(&s, NULL, NULL, 25, 600);
    keyboard_settings_rule_names(&s, &names);
    CHECK(!strcmp(names.layout, "fr") && !strcmp(names.variant, "azerty"));
    CHECK(!strcmp(names.options, "compose:ralt") && !strcmp(names.model, "pc104"));
    keyboard_settings_read(&s, "[Layout]\nLayoutList=de\nOptions=caps:none\nResetOldOptions=true\n", NULL, 25, 600);
    keyboard_settings_rule_names(&s, &names);
    CHECK(!strcmp(names.layout, "de") && !strcmp(names.variant, "") && !strcmp(names.options, "caps:none"));
    unsetenv("XKB_DEFAULT_LAYOUT");
    unsetenv("XKB_DEFAULT_VARIANT");
    unsetenv("XKB_DEFAULT_OPTIONS");
}

static void test_switching(void) {
    struct seen seen = {0};
    const struct keyboard_layouts_events events = {.data = &seen, .layout_changed = layout_changed};
    struct keyboard_layouts *layouts = keyboard_layouts_create_from_text(&events, 25, 600, two_layouts,
        "[Keyboard]\nNumLock=0\n");
    CHECK(layouts != NULL);
    if (!layouts || !keyboard_layouts_keymap(layouts)) {
        fprintf(stderr, "No XKB data in this environment; keymap checks skipped\n");
        keyboard_layouts_destroy(layouts);
        return;
    }
    struct xkb_keymap *keymap = keyboard_layouts_keymap(layouts);
    const uint32_t num = 1u << xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_NUM);
    const uint32_t caps = 1u << xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_CAPS);
    CHECK(keyboard_layouts_count(layouts) == 2 && keyboard_layouts_current(layouts) == 0);
    CHECK(keyboard_layouts_locked(layouts) == num); // NumLock=0 turns Num Lock on at login

    const char *short_name, *display_name, *long_name;
    keyboard_layouts_names(layouts, 1, &short_name, &display_name, &long_name);
    CHECK(!strcmp(short_name, "de") && !strcmp(display_name, "DE") && *long_name);
    keyboard_layouts_names(layouts, 0, &short_name, &display_name, &long_name);
    CHECK(!strcmp(short_name, "us") && !strcmp(display_name, ""));
    keyboard_layouts_names(layouts, 5, &short_name, &display_name, &long_name);
    CHECK(!strcmp(short_name, "") && !strcmp(long_name, ""));

    CHECK(keyboard_layouts_switch_next(layouts));
    CHECK(keyboard_layouts_current(layouts) == 1 && seen.calls == 1 && seen.announced == 1 && seen.last == 1);
    CHECK(keyboard_layouts_switch_next(layouts) && keyboard_layouts_current(layouts) == 0); // wraps
    CHECK(keyboard_layouts_switch_previous(layouts) && keyboard_layouts_current(layouts) == 1);
    CHECK(keyboard_layouts_switch_last_used(layouts) && keyboard_layouts_current(layouts) == 0);
    CHECK(!keyboard_layouts_set(layouts, 2) && keyboard_layouts_current(layouts) == 0);
    const int before = seen.calls;
    CHECK(keyboard_layouts_set(layouts, 0) && seen.calls == before); // no change, no signal

    // A group toggle on one keyboard is a switch; a lock key changes the shared lock state.
    CHECK(!keyboard_layouts_keyboard_state(layouts, num, 1));
    CHECK(keyboard_layouts_current(layouts) == 1 && seen.last == 1);
    CHECK(keyboard_layouts_keyboard_state(layouts, num | caps, 1));
    CHECK(!keyboard_layouts_keyboard_state(layouts, num | caps, 7)); // not a layout of this keymap
    CHECK(keyboard_layouts_current(layouts) == 1);

    // A reload with the same settings changes nothing; a new list starts at the first layout and keeps the locks.
    CHECK(keyboard_layouts_reload_text(layouts, two_layouts, "[Keyboard]\nNumLock=0\n") == 0);
    unsigned changed = keyboard_layouts_reload_text(layouts, "[Layout]\nLayoutList=us,de,fr\n",
        "[Keyboard]\nNumLock=1\nRepeatRate=40\n");
    CHECK(changed & KEYBOARD_RELOAD_KEYMAP && changed & KEYBOARD_RELOAD_LIST && changed & KEYBOARD_RELOAD_REPEAT);
    keymap = keyboard_layouts_keymap(layouts);
    CHECK(keyboard_layouts_count(layouts) == 3 && keyboard_layouts_current(layouts) == 0);
    CHECK(keyboard_layouts_locked(layouts)
        == ((1u << xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_NUM))
            | (1u << xkb_keymap_mod_get_index(keymap, XKB_MOD_NAME_CAPS))));
    CHECK(keyboard_layouts_settings(layouts)->repeat_rate == 40);
    changed = keyboard_layouts_reload_text(layouts, "[Layout]\nLayoutList=us,de,fr\nDisplayNames=A,B,C\n",
        "[Keyboard]\nRepeatRate=40\n");
    CHECK(changed == KEYBOARD_RELOAD_LIST);
    keyboard_layouts_destroy(layouts);
}

static void test_policies(void) {
    struct seen seen = {0};
    const struct keyboard_layouts_events events = {.data = &seen, .layout_changed = layout_changed};
    int a, b, c;
    struct keyboard_layouts *layouts = keyboard_layouts_create_from_text(&events, 25, 600,
        "[Layout]\nLayoutList=us,de,fr\nSwitchMode=Window\n", NULL);
    if (!layouts || keyboard_layouts_count(layouts) != 3) {
        keyboard_layouts_destroy(layouts);
        return;
    }
    // Window: each window keeps its own layout; a new window starts at the first.
    keyboard_layouts_focus(layouts, &a, "org.kde.kate", 0);
    keyboard_layouts_set(layouts, 1);
    keyboard_layouts_focus(layouts, &b, "org.kde.kate", 0);
    CHECK(keyboard_layouts_current(layouts) == 0);
    keyboard_layouts_set(layouts, 2);
    const int announced = seen.announced;
    keyboard_layouts_focus(layouts, &a, "org.kde.kate", 0);
    CHECK(keyboard_layouts_current(layouts) == 1 && seen.announced == announced); // restored quietly
    keyboard_layouts_focus(layouts, &b, "org.kde.kate", 0);
    CHECK(keyboard_layouts_current(layouts) == 2);
    keyboard_layouts_window_gone(layouts, &b);
    keyboard_layouts_focus(layouts, &a, "org.kde.kate", 0);
    keyboard_layouts_focus(layouts, &b, "org.kde.kate", 0); // a new window at the same identity
    CHECK(keyboard_layouts_current(layouts) == 0);

    // WinClass: windows of the same application share a layout.
    CHECK(keyboard_layouts_reload_text(layouts, "[Layout]\nLayoutList=us,de,fr\nSwitchMode=WinClass\n", NULL) == 0);
    keyboard_layouts_focus(layouts, &a, "org.kde.kate", 0);
    keyboard_layouts_set(layouts, 2);
    keyboard_layouts_focus(layouts, &c, "org.kde.konsole", 0);
    CHECK(keyboard_layouts_current(layouts) == 0);
    keyboard_layouts_focus(layouts, &b, "org.kde.kate", 0);
    CHECK(keyboard_layouts_current(layouts) == 2);

    // Desktop: each workspace keeps its layout.
    keyboard_layouts_reload_text(layouts, "[Layout]\nLayoutList=us,de,fr\nSwitchMode=Desktop\n", NULL);
    keyboard_layouts_focus(layouts, NULL, NULL, 0);
    keyboard_layouts_set(layouts, 1);
    keyboard_layouts_focus(layouts, &c, "org.kde.konsole", 1);
    CHECK(keyboard_layouts_current(layouts) == 0);
    keyboard_layouts_set(layouts, 2);
    keyboard_layouts_focus(layouts, &a, "org.kde.kate", 0);
    CHECK(keyboard_layouts_current(layouts) == 1);
    keyboard_layouts_focus(layouts, NULL, NULL, 1);
    CHECK(keyboard_layouts_current(layouts) == 2);

    // Global: focus never changes the layout.
    keyboard_layouts_reload_text(layouts, "[Layout]\nLayoutList=us,de,fr\n", NULL);
    keyboard_layouts_set(layouts, 1);
    keyboard_layouts_focus(layouts, &b, "x", 3);
    CHECK(keyboard_layouts_current(layouts) == 1);
    keyboard_layouts_destroy(layouts);
}

int main(void) {
    test_settings();
    test_switching();
    test_policies();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("keyboard layouts: all checks passed");
    return 0;
}
