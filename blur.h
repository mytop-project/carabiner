// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <stdbool.h>

#include <wayland-server-core.h>

#include "effects.h"

// KWin's blur and background contrast (K12): KDE's org_kde_kwin_blur_manager and
// org_kde_kwin_contrast_manager, which plasmashell uses for panels, popups and the launcher.
// The background behind the region a client asks for is drawn by the compositor from its own
// scene (what lies under that surface), blurred with KWin's dual-Kawase settings, recoloured
// with its saturation or contrast, and shown as a scene buffer directly under the surface.
// The picture is never sent to any client, and a client can only ask for its own surfaces.
// Needs the GLES2 renderer; otherwise the globals still exist and surfaces draw flat.

struct wlr_renderer;
struct wlr_allocator;
struct wlr_output;
struct wlr_scene;
struct blur_manager;

struct blur_host {
    void *data;
    // Whether the blur and contrast effects are loaded right now.
    bool (*loaded)(void *data, enum effect_id id);
    // The effects settings (BlurStrength, NoiseStrength, Saturation).
    const struct effects_config *(*config)(void *data);
};

struct blur_manager *blur_manager_create(struct wl_display *display, struct wlr_renderer *renderer,
    struct wlr_allocator *allocator, struct wlr_scene *scene, const struct blur_host *host);
void blur_manager_destroy(struct blur_manager *manager);

// Brings the backgrounds on `output` up to date; call before the scene renders it. Only redraws
// a background when something under it changed, so an idle desktop stays idle.
void blur_manager_output_frame(struct blur_manager *manager, struct wlr_output *output);
// Settings or loaded effects changed: redraw every background.
void blur_manager_refresh(struct blur_manager *manager);
