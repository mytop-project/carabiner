#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

// Compositor side of zwp_input_method_v1: one bound input method client and at
// most one active context. See docs/input-method-v1-design.md. This module
// only manages the lifecycle and hands the context's requests to the host; it
// does not know about text inputs.

struct input_method_v1_host {
    void *data;
    // The only client allowed to see and bind the global.
    struct wl_client *(*authorized_client)(void *data);
    void (*commit_string)(void *data, uint32_t serial, const char *text);
    void (*preedit_string)(void *data, uint32_t serial, const char *text, const char *commit);
    void (*delete_surrounding_text)(void *data, int32_t index, uint32_t length);
    void (*keysym)(void *data, uint32_t serial, uint32_t time, uint32_t sym, uint32_t state, uint32_t modifiers);
    // The input method destroyed the context or disconnected.
    void (*context_closed)(void *data);
    // Optional (tracker #1017, piece G). KWin's InputMethod::setPreeditCursor and setPreeditStyling.
    void (*preedit_cursor)(void *data, int32_t index);
    void (*preedit_styling)(void *data, uint32_t index, uint32_t length, uint32_t style);
    // The input method grabbed the keyboard (fcitx5, ibus). The host sends the keymap, repeat info and
    // modifiers with the input_method_v1_grab_* calls, as KWin's InputMethod::installKeyboardGrab does.
    void (*keyboard_grabbed)(void *data);
    // A key the input method passes on to the focused window (raw evdev code), and the modifiers it sets.
    void (*key)(void *data, uint32_t serial, uint32_t time, uint32_t key, uint32_t state);
    void (*modifiers)(void *data, uint32_t serial, uint32_t depressed, uint32_t latched, uint32_t locked,
        uint32_t group);
};

struct input_method_v1;

struct input_method_v1 *input_method_v1_create(struct wl_display *display, const struct input_method_v1_host *host);
void input_method_v1_destroy(struct input_method_v1 *method);
bool input_method_v1_filter_global(const struct input_method_v1 *method, const struct wl_client *client,
    const struct wl_global *global, bool *visible);

bool input_method_v1_has_client(const struct input_method_v1 *method);
bool input_method_v1_active(const struct input_method_v1 *method);

// A text input became active. Creates a context and tells the input method.
// Returns false when no input method is bound or one is already active.
bool input_method_v1_activate(struct input_method_v1 *method, uint32_t content_hint, uint32_t content_purpose,
    uint32_t serial);
// Sends updated surrounding text and a new commit_state serial to the context.
void input_method_v1_update(struct input_method_v1 *method, const char *text, uint32_t cursor, uint32_t anchor,
    uint32_t serial);
// The text input went away. Sends deactivate and drops the context.
void input_method_v1_deactivate(struct input_method_v1 *method);

// Sends reset to the active context (KWin's commitPendingText does after committing).
void input_method_v1_reset(struct input_method_v1 *method);

// The keyboard grab of the active context (zwp_input_method_context_v1.grab_keyboard). It belongs to that
// context: once the context is deactivated or destroyed, nothing more goes to it.
bool input_method_v1_grabbing(const struct input_method_v1 *method);
// Keymap fd and size (the fd is only sent, not kept), repeat info (sent to a wl_keyboard of version 4 or later
// only), a key (evdev code) and the modifier state, all to the grab. Each does nothing without a grab.
void input_method_v1_grab_keymap(struct input_method_v1 *method, int fd, uint32_t size);
void input_method_v1_grab_repeat_info(struct input_method_v1 *method, int32_t rate, int32_t delay);
void input_method_v1_grab_key(struct input_method_v1 *method, uint32_t serial, uint32_t time, uint32_t key,
    uint32_t state);
void input_method_v1_grab_modifiers(struct input_method_v1 *method, uint32_t serial, uint32_t depressed,
    uint32_t latched, uint32_t locked, uint32_t group);
