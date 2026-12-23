// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>

#include "a11y_effects.h"

// The post-processing pass for zoom, magnifier, invert, colour-blindness correction and the
// visual bell. After the scene renders an output's frame, the frame is copied and drawn back
// through one GLES shader that does all of them at once (a11y_effects.h builds what to draw).
// It works on the finished frame only: it can magnify or recolour what the scene drew, never
// add to it, and it never hands the result to a client. On a renderer other than GLES2 it is
// unavailable and outputs commit as before.

struct wlr_renderer;
struct wlr_allocator;
struct wlr_output;
struct wlr_scene_output;
struct a11y_render;

struct a11y_render *a11y_render_create(struct wlr_renderer *renderer, struct wlr_allocator *allocator);
void a11y_render_destroy(struct a11y_render *render);
bool a11y_render_available(const struct a11y_render *render);

// Call for every output frame. Returns true when this frame goes through the post pass (then
// call a11y_render_commit instead of wlr_scene_output_commit). When an effect has just ended on
// this output it puts the output back (hardware pointer, direct scan-out, one full redraw) and
// returns false.
bool a11y_render_wants(struct a11y_render *render, struct wlr_scene_output *view, struct wlr_output *output,
    const struct a11y_frame *frame);
// Builds, post-processes and commits the frame. True when the output committed.
bool a11y_render_commit(struct a11y_render *render, struct wlr_scene_output *view, struct wlr_output *output,
    const struct a11y_frame *frame);
