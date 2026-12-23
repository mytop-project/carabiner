#pragma once

#include <stdbool.h>
#include <stdint.h>

// Accessibility keys from kaccessrc, as KWin's plug-ins (tracker #1017, piece A, K19 keyboard part):
//   [Keyboard] StickyKeys, StickyKeysLatch (default on), StickyKeysAutoOff, StickyKeysBeep
//              (kwin src/plugins/stickykeys/stickykeys.cpp)
//   [Keyboard] BounceKeys, BounceKeysDelay 500 ms (src/plugins/bouncekeys/bouncekeys.cpp)
//   [Keyboard] SlowKeys, SlowKeysDelay 500 ms (src/plugins/slowkeys/slowkeys.cpp)
//   [Mouse]    MouseKeys, MKDelay 160, MKInterval 40, MKTimeToMax 30, MKMaxSpeed 30, MKCurve 0
//              (src/plugins/mousekeys/mousekeys.cpp)
// Sticky keys and bounce keys act here; slow keys and mouse keys are read so Settings shows them, and act
// once their compositor parts land (they need key replay and pointer motion; see tracker #1017 piece A).
//
// Sticky keys: a modifier pressed and released alone latches for the next key; a second time locks it
// (with StickyKeysLatch); a third time unlocks it. A key or a pointer click uses up a latch. With
// StickyKeysAutoOff, pressing a key while a modifier is held turns sticky keys off until Settings saves
// again. Bounce keys: a press of the same key sooner than BounceKeysDelay after its last press is dropped.

enum keyboard_a11y_modifier {
    KEYBOARD_A11Y_SHIFT, KEYBOARD_A11Y_CONTROL, KEYBOARD_A11Y_ALT, KEYBOARD_A11Y_META, KEYBOARD_A11Y_ALTGR,
    KEYBOARD_A11Y_MODIFIERS,
    KEYBOARD_A11Y_NOT_MODIFIER = -1,
};

struct keyboard_a11y_settings {
    bool sticky, sticky_latch, sticky_auto_off, sticky_beep;
    bool bounce, slow;
    int bounce_delay_ms, slow_delay_ms;
    bool mouse_keys;
    int mk_delay, mk_interval, mk_time_to_max, mk_max_speed, mk_curve;
};

void keyboard_a11y_settings_read(struct keyboard_a11y_settings *settings, const char *kaccessrc);

struct keyboard_a11y;

struct keyboard_a11y *keyboard_a11y_create(void);
void keyboard_a11y_destroy(struct keyboard_a11y *a11y);

// New settings. Turning sticky keys off drops its latches and locks; turning latching off drops its locks.
// Returns true when the latched or locked modifiers changed.
bool keyboard_a11y_configure(struct keyboard_a11y *a11y, const struct keyboard_a11y_settings *settings);
// Reads kaccessrc from the XDG config directory, then configures.
bool keyboard_a11y_reload(struct keyboard_a11y *a11y);
const struct keyboard_a11y_settings *keyboard_a11y_settings(const struct keyboard_a11y *a11y);

// The xkb modifier bit of each modifier in the current keymap (Shift, Control, Mod1, Mod4, Mod5).
void keyboard_a11y_set_masks(struct keyboard_a11y *a11y, const uint32_t masks[KEYBOARD_A11Y_MODIFIERS]);

#define KEYBOARD_A11Y_REJECT 1u // drop the key: deliver it nowhere and leave the keyboard state alone
#define KEYBOARD_A11Y_CHANGED 2u // the latched or locked modifiers changed: give them to the keyboards

// A key from a real keyboard. `modifier` is which modifier the key is, or KEYBOARD_A11Y_NOT_MODIFIER.
unsigned keyboard_a11y_key(struct keyboard_a11y *a11y, uint32_t keycode, int modifier, bool pressed,
    uint32_t time_msec);
// A pointer button was released: latches are used up. Returns true when they changed.
bool keyboard_a11y_pointer_released(struct keyboard_a11y *a11y);

// The modifiers sticky keys holds now, as xkb masks, and every bit it manages.
uint32_t keyboard_a11y_latched(const struct keyboard_a11y *a11y);
uint32_t keyboard_a11y_locked(const struct keyboard_a11y *a11y);
uint32_t keyboard_a11y_managed(const struct keyboard_a11y *a11y);
