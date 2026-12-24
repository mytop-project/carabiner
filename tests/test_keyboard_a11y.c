// Sticky keys and bounce keys as KWin's StickyKeysFilter and BounceKeysFilter, from kaccessrc
// (tracker #1017 piece A, K19 keyboard part).

#include <stdio.h>
#include <string.h>

#include "keyboard_a11y.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

enum { SHIFT = 0x1, CONTROL = 0x4, ALT = 0x8, META = 0x40, ALTGR = 0x80 };
#define KEY_A 30
#define KEY_SHIFT 42

int main(void) {
    struct keyboard_a11y_settings s;
    keyboard_a11y_settings_read(&s, NULL);
    CHECK(!s.sticky && s.sticky_latch && !s.sticky_auto_off && !s.bounce && s.bounce_delay_ms == 500);
    CHECK(!s.slow && s.slow_delay_ms == 500 && !s.mouse_keys && s.mk_delay == 160 && s.mk_interval == 40);
    CHECK(s.mk_time_to_max == 30 && s.mk_max_speed == 30 && s.mk_curve == 0);
    keyboard_a11y_settings_read(&s, "[Keyboard]\nStickyKeys=true\nStickyKeysLatch=false\nBounceKeys=true\n"
        "BounceKeysDelay=300\nSlowKeys=true\nSlowKeysDelay=nonsense\n[Mouse]\nMouseKeys=true\nMKMaxSpeed=50\n");
    CHECK(s.sticky && !s.sticky_latch && s.bounce && s.bounce_delay_ms == 300);
    CHECK(s.slow && s.slow_delay_ms == 500 && s.mouse_keys && s.mk_max_speed == 50);

    struct keyboard_a11y *a = keyboard_a11y_create();
    const uint32_t masks[KEYBOARD_A11Y_MODIFIERS] = {SHIFT, CONTROL, ALT, META, ALTGR};
    keyboard_a11y_set_masks(a, masks);
    CHECK(keyboard_a11y_managed(a) == (SHIFT | CONTROL | ALT | META | ALTGR));
    // Off: nothing happens.
    CHECK(keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, true, 0) == 0);
    CHECK(keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, false, 10) == 0);

    keyboard_a11y_settings_read(&s, "[Keyboard]\nStickyKeys=true\n");
    CHECK(!keyboard_a11y_configure(a, &s));
    // Shift alone: latched, then locked, then off.
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, true, 0);
    CHECK(keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, false, 10) == KEYBOARD_A11Y_CHANGED);
    CHECK(keyboard_a11y_latched(a) == SHIFT && keyboard_a11y_locked(a) == 0);
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, true, 20);
    CHECK(keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, false, 30) == KEYBOARD_A11Y_CHANGED);
    CHECK(keyboard_a11y_latched(a) == 0 && keyboard_a11y_locked(a) == SHIFT);
    // A key does not use up a lock.
    CHECK(keyboard_a11y_key(a, KEY_A, KEYBOARD_A11Y_NOT_MODIFIER, true, 40) == 0);
    keyboard_a11y_key(a, KEY_A, KEYBOARD_A11Y_NOT_MODIFIER, false, 50);
    CHECK(keyboard_a11y_locked(a) == SHIFT);
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, true, 60);
    CHECK(keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, false, 70) == KEYBOARD_A11Y_CHANGED);
    CHECK(keyboard_a11y_locked(a) == 0 && keyboard_a11y_latched(a) == 0);

    // A latch is used up by the next key or a click.
    keyboard_a11y_key(a, 29, KEYBOARD_A11Y_CONTROL, true, 80);
    keyboard_a11y_key(a, 29, KEYBOARD_A11Y_CONTROL, false, 90);
    CHECK(keyboard_a11y_latched(a) == CONTROL);
    CHECK(keyboard_a11y_key(a, KEY_A, KEYBOARD_A11Y_NOT_MODIFIER, true, 100) == KEYBOARD_A11Y_CHANGED);
    CHECK(keyboard_a11y_latched(a) == 0);
    keyboard_a11y_key(a, 56, KEYBOARD_A11Y_ALT, true, 110);
    keyboard_a11y_key(a, 56, KEYBOARD_A11Y_ALT, false, 120);
    CHECK(keyboard_a11y_pointer_released(a) && keyboard_a11y_latched(a) == 0);
    CHECK(!keyboard_a11y_pointer_released(a));

    // Held while another key is pressed: a shortcut, no latch on release.
    keyboard_a11y_key(a, 125, KEYBOARD_A11Y_META, true, 130);
    keyboard_a11y_key(a, KEY_A, KEYBOARD_A11Y_NOT_MODIFIER, true, 140);
    CHECK(keyboard_a11y_key(a, 125, KEYBOARD_A11Y_META, false, 150) == 0);
    CHECK(keyboard_a11y_latched(a) == 0);

    // StickyKeysLatch=false: a second press stays latched; switching it off drops a lock.
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, true, 160);
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, false, 170);
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, true, 180);
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, false, 190);
    CHECK(keyboard_a11y_locked(a) == SHIFT);
    keyboard_a11y_settings_read(&s, "[Keyboard]\nStickyKeys=true\nStickyKeysLatch=false\nStickyKeysAutoOff=true\n");
    CHECK(keyboard_a11y_configure(a, &s) && keyboard_a11y_locked(a) == 0);
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, true, 200);
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, false, 210);
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, true, 220);
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, false, 230);
    CHECK(keyboard_a11y_latched(a) == SHIFT && keyboard_a11y_locked(a) == 0);

    // StickyKeysAutoOff: a key pressed while a modifier is held turns sticky keys off until the next save.
    keyboard_a11y_key(a, 29, KEYBOARD_A11Y_CONTROL, true, 240);
    CHECK(keyboard_a11y_key(a, KEY_A, KEYBOARD_A11Y_NOT_MODIFIER, true, 250) == KEYBOARD_A11Y_CHANGED);
    CHECK(keyboard_a11y_latched(a) == 0);
    keyboard_a11y_key(a, 29, KEYBOARD_A11Y_CONTROL, false, 260);
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, true, 270);
    CHECK(keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, false, 280) == 0);
    CHECK(!keyboard_a11y_configure(a, &s));
    keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, true, 290);
    CHECK(keyboard_a11y_key(a, KEY_SHIFT, KEYBOARD_A11Y_SHIFT, false, 300) == KEYBOARD_A11Y_CHANGED);

    // Sticky keys off drops every latch and lock.
    keyboard_a11y_settings_read(&s, "[Keyboard]\nBounceKeys=true\nBounceKeysDelay=300\n");
    CHECK(keyboard_a11y_configure(a, &s) && keyboard_a11y_latched(a) == 0);

    // Bounce keys: the same key again within the delay is dropped; other keys and later presses are not.
    CHECK(keyboard_a11y_key(a, KEY_A, KEYBOARD_A11Y_NOT_MODIFIER, true, 1000) == 0);
    CHECK(keyboard_a11y_key(a, KEY_A, KEYBOARD_A11Y_NOT_MODIFIER, false, 1050) == 0);
    CHECK(keyboard_a11y_key(a, KEY_A, KEYBOARD_A11Y_NOT_MODIFIER, true, 1100) == KEYBOARD_A11Y_REJECT);
    CHECK(keyboard_a11y_key(a, 31, KEYBOARD_A11Y_NOT_MODIFIER, true, 1110) == 0);
    CHECK(keyboard_a11y_key(a, KEY_A, KEYBOARD_A11Y_NOT_MODIFIER, true, 1350) == KEYBOARD_A11Y_REJECT); // 250 ms
    CHECK(keyboard_a11y_key(a, KEY_A, KEYBOARD_A11Y_NOT_MODIFIER, true, 1700) == 0);

    keyboard_a11y_destroy(a);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("keyboard accessibility: all checks passed");
    return 0;
}
