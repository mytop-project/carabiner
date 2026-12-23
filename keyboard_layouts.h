#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <xkbcommon/xkbcommon.h>

// Keyboard layouts the way KWin keeps them (tracker #1017, piece A, item K2).
//
// One keymap and one current layout for every keyboard of the seat, built from
// System Settings' files:
//   kxkbrc [Layout]      Model, LayoutList, VariantList, Options (only with
//                        ResetOldOptions=true), SwitchMode, DisplayNames
//                        (kwin src/xkb.cpp Xkb::loadKeymapFromConfig)
//   kcminputrc [Keyboard] RepeatDelay, RepeatRate, KeyRepeat, NumLock
//                        (kwin src/keyboard_input.cpp reconfigure, Xkb::updateKeymap)
// Empty layout fields fall back to XKB_DEFAULT_* (Xkb::applyEnvironmentRules).
//
// Switching follows kwin src/keyboard_layout.cpp (next, previous, an index,
// last used) and the SwitchMode policies of src/keyboard_layout_switching.cpp:
// Global, Window (a layout per window), WinClass (per application) and Desktop
// (per workspace). The module holds no wlroots state: the compositor applies
// the keymap, the layout index and the lock keys to its keyboards.

#define KEYBOARD_LAYOUTS_MAX 32

enum keyboard_switch_mode {
    KEYBOARD_SWITCH_GLOBAL,
    KEYBOARD_SWITCH_DESKTOP,
    KEYBOARD_SWITCH_WINDOW,
    KEYBOARD_SWITCH_WINCLASS,
};

struct keyboard_settings {
    char model[64], layout[256], variant[256], options[512];
    bool use_options; // ResetOldOptions=true: Options replaces the defaults
    enum keyboard_switch_mode mode;
    char display_names[256]; // DisplayNames, comma separated as KConfig writes lists
    int repeat_rate, repeat_delay; // rate 0: keys do not repeat
    int numlock; // at login: 0 on, 1 off, 2 leave as it is
};

// Reads both files' text (NULL counts as an empty file). `default_rate` and
// `default_delay` apply when kcminputrc has no value.
void keyboard_settings_read(struct keyboard_settings *settings, const char *kxkbrc, const char *kcminputrc,
    int default_rate, int default_delay);

// The XKB rule names KWin compiles from these settings, with XKB_DEFAULT_*
// filling empty fields. The strings point into `settings` or the environment.
void keyboard_settings_rule_names(const struct keyboard_settings *settings, struct xkb_rule_names *names);

struct keyboard_layouts_events {
    void *data;
    // The current layout is now `index`: give it to every keyboard. `announce`
    // is true when KDE shows its on-screen layout notice (a switch the person
    // made), false when a switching policy restored a window's layout.
    void (*layout_changed)(void *data, uint32_t index, bool announce);
};

struct keyboard_layouts;

// Reads the settings files from the XDG config directory and compiles the
// first keymap. NULL only when xkbcommon has no context.
struct keyboard_layouts *keyboard_layouts_create(const struct keyboard_layouts_events *events,
    int default_rate, int default_delay);
// The same without reading any file (tests): starts from the given text.
struct keyboard_layouts *keyboard_layouts_create_from_text(const struct keyboard_layouts_events *events,
    int default_rate, int default_delay, const char *kxkbrc, const char *kcminputrc);
void keyboard_layouts_destroy(struct keyboard_layouts *layouts);

#define KEYBOARD_RELOAD_KEYMAP 1u // a new keymap: set it on every keyboard
#define KEYBOARD_RELOAD_REPEAT 2u // new repeat rate or delay
#define KEYBOARD_RELOAD_LIST 4u   // the layout list or its names changed (org.kde.keyboard layoutListChanged)

// Rereads the files. Returns KEYBOARD_RELOAD_* bits for what changed. A new
// keymap starts at its first layout, keeping Caps Lock and Num Lock, as KWin does.
unsigned keyboard_layouts_reload(struct keyboard_layouts *layouts);
unsigned keyboard_layouts_reload_text(struct keyboard_layouts *layouts, const char *kxkbrc, const char *kcminputrc);

// Borrowed; stays valid until the next reload that reports KEYBOARD_RELOAD_KEYMAP.
struct xkb_keymap *keyboard_layouts_keymap(const struct keyboard_layouts *layouts);
const struct keyboard_settings *keyboard_layouts_settings(const struct keyboard_layouts *layouts);

uint32_t keyboard_layouts_count(const struct keyboard_layouts *layouts);
uint32_t keyboard_layouts_current(const struct keyboard_layouts *layouts);
// org.kde.keyboard's names for a layout: the short name from LayoutList, the
// DisplayNames entry and the keymap's long name. Empty strings, never NULL.
void keyboard_layouts_names(const struct keyboard_layouts *layouts, uint32_t index, const char **short_name,
    const char **display_name, const char **long_name);
// The locked modifiers (Caps Lock, Num Lock) every keyboard should carry: KWin
// has one keyboard state for the seat, so a lock key on one keyboard counts on all.
uint32_t keyboard_layouts_locked(const struct keyboard_layouts *layouts);

// Switches the person asked for; each announces and remembers the layout it
// left for "last used". False when there is nothing to switch to.
bool keyboard_layouts_switch_next(struct keyboard_layouts *layouts);
bool keyboard_layouts_switch_previous(struct keyboard_layouts *layouts);
bool keyboard_layouts_switch_last_used(struct keyboard_layouts *layouts);
// False when `index` is not a layout of the keymap (org.kde.keyboard setLayout).
bool keyboard_layouts_set(struct keyboard_layouts *layouts, uint32_t index);

// One keyboard reports its modifier state, as after an XKB group toggle option
// or a lock key. A new group counts as a switch the person made. Returns true
// when the shared lock state changed, so the other keyboards need it.
bool keyboard_layouts_keyboard_state(struct keyboard_layouts *layouts, uint32_t locked, uint32_t group);

// Keyboard focus moved to `window` (an identity only, never dereferenced;
// NULL for no window) of application `app_id` (may be NULL) on `workspace`.
void keyboard_layouts_focus(struct keyboard_layouts *layouts, const void *window, const char *app_id,
    int workspace);
// A window closed: forget the layout it had.
void keyboard_layouts_window_gone(struct keyboard_layouts *layouts, const void *window);
