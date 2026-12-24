#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "cursor_theme.h"

// Applies the pointer theme in the running compositor (tracker #1017, piece K, K24); the choice itself is in
// cursor_theme.h. A theme change swaps the compositor's xcursor manager: the cursor the compositor was showing is
// shown again from the new theme, a cursor a client set is left alone, and only then is the old manager freed.
//
// To know which of the two is on screen, main.c sends every wlr_cursor_set_xcursor and wlr_cursor_set_surface call
// through the two functions below (two #define lines next to its includes).

struct wlr_cursor;
struct wlr_surface;
struct wlr_xcursor_manager;
struct wlr_xwayland;

void cursor_theme_set_xcursor(struct wlr_cursor *cursor, struct wlr_xcursor_manager *manager, const char *name);
void cursor_theme_set_surface(struct wlr_cursor *cursor, struct wlr_surface *surface, int32_t hotspot_x,
    int32_t hotspot_y);

// One place that knows what the pointer shows (asked for by piece F's shake cursor). The observer is called after
// every change: with the xcursor `name` the compositor set (and `surface` NULL), or with `name` NULL and the
// client's `surface` (NULL when hidden). Re-showing the cursor after a theme change calls it too. One observer;
// NULL removes it.
typedef void (*cursor_theme_image_observer)(void *data, const char *name, struct wlr_surface *surface,
    int32_t hotspot_x, int32_t hotspot_y);
void cursor_theme_observe_image(cursor_theme_image_observer observer, void *data);

// The xcursor name the compositor is showing, or NULL when a client's surface (or nothing) is shown.
const char *cursor_theme_shown_xcursor(void);

// A manager for `choice`, falling back to KWin's fallback theme (breeze_cursors) and then to wlroots' built-in
// cursors when the theme has no "default" cursor. NULL only when wlroots can't make one at all.
struct wlr_xcursor_manager *cursor_theme_manager_create(const struct cursor_theme_choice *choice);

// Switches `*manager` to `choice` when it differs from `*current`: makes the new manager, re-shows the compositor's
// cursor, frees the old one, updates `*current`, and gives XWayland the new root cursor (`xwayland` may be NULL).
// False when nothing changed or the new theme could not be made (the old one stays).
bool cursor_theme_apply(struct wlr_cursor *cursor, struct wlr_xcursor_manager **manager,
    struct cursor_theme_choice *current, const struct cursor_theme_choice *choice, struct wlr_xwayland *xwayland);

// XWayland's root window cursor from `manager`'s "default" (scale 1). Does nothing without XWayland.
void cursor_theme_set_xwayland_cursor(struct wlr_xcursor_manager *manager, struct wlr_xwayland *xwayland);

// Calls `changed(data)` on each org.kde.KGlobalSettings.notifyChange(5 = CursorChanged, …) on /KGlobalSettings,
// which the Cursors settings page and plasma-apply-cursortheme send after writing kcminputrc. `sd_bus_handle` is
// an sd_bus *. Returns the watch (free it with cursor_theme_unwatch), or NULL without logind support or on error.
void *cursor_theme_watch(void *sd_bus_handle, void (*changed)(void *data), void *data);
void cursor_theme_unwatch(void *watch);
