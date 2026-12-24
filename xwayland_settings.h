#pragma once

#include <stdbool.h>
#include <stdint.h>

// The Legacy X11 App Support settings (tracker #1017, piece K, K25), read where KDE's page writes them and
// applied with KWin 6.8's rules.
//
// KDE: kwin/src/kcms/xwayland (kwinxwaylandsettings.kcfg) writes kwinrc [Xwayland] XwaylandEavesdrops
// (None, Modifiers, Combinations, All; default Combinations) and XwaylandEavesdropsMouse (default false).
// kwin/src/xwayland/xwayland.cpp, XwaylandInputFilter::setMode, keyboardKey and pointerButton, then also send keys
// typed into Wayland windows to the Xwayland client so X11 apps' global shortcuts work:
//   Modifiers    -> keys that aren't characters (modifiers, Escape, function keys...), KWin's NonCharacterKeys
//   Combinations -> those, plus any key while Control, Alt or Meta is held (AllKeysWithModifier)
//   All          -> every key
//   Mouse        -> buttons other than left, middle and right, when keys are shared at all
// A key whose press was shared always has its release shared too.
//
// Lavender is stricter by design: nothing is shared while the session is locked, while a trusted prompt or the
// lock screen has focus, or while the focused text field is a password or other secret field. XwaylandEisNoPrompt
// has no effect: Carabiner starts Xwayland without the EI portal, so X11 apps can't drive input outside XWayland.

enum xwayland_eavesdrops {
    XWAYLAND_EAVESDROPS_NONE = 0,
    XWAYLAND_EAVESDROPS_MODIFIERS = 1,
    XWAYLAND_EAVESDROPS_COMBINATIONS = 2,
    XWAYLAND_EAVESDROPS_ALL = 3,
};

struct xwayland_settings {
    enum xwayland_eavesdrops eavesdrops;
    bool eavesdrops_mouse;
};

// kwinrc [Xwayland] from the file's text (NULL counts as empty), with KDE's defaults for anything missing or
// unknown. Accepts the choice names KConfig writes and their numbers.
void xwayland_settings_from_kwinrc(const char *kwinrc_text, struct xwayland_settings *out);

// True for a keysym KWin counts as a character key (Qt key below Qt::Key_Escape): it produces a printable
// character. Tab, Return, BackSpace, Escape, Delete, function keys, modifiers and media keys are not.
bool xwayland_settings_keysym_is_character(uint32_t keysym);

// True for the input-method and dead keys KWin leaves out of its non-character keys (Multi_key, Kanji,
// Hangul, dead_grave and the like).
bool xwayland_settings_keysym_is_excluded(uint32_t keysym);

// KWin's key filter: whether this key, with these modifiers held, is shared with X11 apps.
bool xwayland_settings_key_shared(const struct xwayland_settings *settings, uint32_t keysym, bool control, bool alt,
    bool meta);

// KWin's button filter (evdev button codes).
bool xwayland_settings_button_shared(const struct xwayland_settings *settings, uint32_t button);

// True for a text-input-v3 field whose content must stay private: purpose password or PIN, or the hidden-text or
// sensitive-data hint.
bool xwayland_settings_field_is_secret(uint32_t content_hint, uint32_t content_purpose);
