// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>

// Small helpers for the effects that draw with GLES inside wlroots' GLES2 renderer
// (the accessibility pass and blur): entering wlroots' EGL context and leaving it as it was,
// compiling programs, and the GL texture and framebuffer of a wlr_buffer. Only built with
// MYTOP_HAVE_GLES; every call fails cleanly on another renderer.

struct wlr_renderer;
struct wlr_buffer;
struct wlr_texture;

struct effects_gl_context {
    void *display, *context, *draw, *read;   // the EGL state before effects_gl_begin
    void *own_display;
    bool entered;
};

bool effects_gl_available(struct wlr_renderer *renderer);
// Makes wlroots' EGL context current. Pair with effects_gl_end.
bool effects_gl_begin(struct wlr_renderer *renderer, struct effects_gl_context *saved);
void effects_gl_end(struct effects_gl_context *saved);

// Links a program from a vertex source and fragment parts (joined in order); attribute 0 is
// "pos". Returns 0 on failure (logged). Needs the context current.
unsigned int effects_gl_program(const char *vertex, const char *const *fragment_parts, int fragment_count);

// The framebuffer wlroots keeps for `buffer` (0 on failure). Needs the context current.
unsigned int effects_gl_buffer_fbo(struct wlr_renderer *renderer, struct wlr_buffer *buffer);
// GL target and name of a texture wlroots made; false when it isn't a GLES2 texture.
bool effects_gl_texture(struct wlr_texture *texture, unsigned int *target, unsigned int *name);
// True when `target` is GL_TEXTURE_EXTERNAL_OES (needs a samplerExternalOES program).
bool effects_gl_target_external(unsigned int target);
