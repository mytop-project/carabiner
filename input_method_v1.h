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
