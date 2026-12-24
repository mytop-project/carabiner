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

// Sets the colour lookup table for `output` (a11y_effects.h describes the layout: size³ RGB
// triples, red fastest, 0..1, size A11Y_LUT_MIN_SIZE..A11Y_LUT_MAX_SIZE), or clears it with
// rgb NULL. The table is copied. It is applied last, after zoom, the magnifier,
// colour-blindness correction, invert and the bell, so it corrects everything on that output,
// the pointer included (drawn into the frame while a table is set). It lasts until cleared or
// the output goes away; a reconnected output needs it set again. False when the size is out of
// range, memory runs out or the renderer isn't GLES2 (nothing changes then). The table is stored
// as 8 bits per channel and filtered between grid points.
bool a11y_render_set_output_lut(struct a11y_render *render, struct wlr_output *output, const float *rgb,
    uint32_t size);
