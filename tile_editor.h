#pragma once

// The tile editor (Meta+T), as KWin 6.8's tileseditor effect shows it (src/plugins/tileseditor: Main.qml,
// TileDelegate.qml, ResizeHandle.qml): over each display, the custom tile layout of the current desktop with
// Split Left/Right, Split Top/Bottom, Add Floating Tile and Delete on every tile, handles between tiles to
// resize them, and in the top-right corner the padding and Load Layout… with KWin's three ready layouts.
// Tracker #1017, piece E, part E6.
//
// The compositor draws it, like the window menu, so no program can draw over it or imitate it; main.c gives it
// the physical seat's pointer and keys only. This file holds where each control is, what a point hits, the
// ready layouts and the drawing. Coordinates are layout pixels relative to the display's top-left corner.

#include <stdbool.h>

#include "custom_tiles.h"

enum tile_editor_action {
    TILE_EDITOR_NONE,
    TILE_EDITOR_BACKGROUND,        // nothing there: KWin's editor closes on such a click
    TILE_EDITOR_SPLIT_HORIZONTAL,  // Split Left/Right
    TILE_EDITOR_SPLIT_VERTICAL,    // Split Top/Bottom
    TILE_EDITOR_ADD_FLOATING,      // Add Floating Tile
    TILE_EDITOR_DELETE,
    TILE_EDITOR_EDGE,              // a resize handle: drag `edge` of `tile`
    TILE_EDITOR_MOVE,              // the body of a floating tile: drag it
    TILE_EDITOR_PADDING_LESS,
    TILE_EDITOR_PADDING_MORE,
    TILE_EDITOR_LOAD_LAYOUT,       // Load Layout… (Alt+L)
    TILE_EDITOR_PRESET_TWO_COLUMNS,
    TILE_EDITOR_PRESET_THREE_COLUMNS,
    TILE_EDITOR_PRESET_TWO_COLUMNS_SPLIT, // two columns, the left one split top and bottom
    TILE_EDITOR_CLOSE_LAYOUTS,     // the Load Layout dialog's Close
    TILE_EDITOR_PANEL,             // on the toolbar or the dialog, but on no control
};

struct tile_editor_hit {
    enum tile_editor_action action;
    int tile;
    enum custom_tile_edge edge;
};

struct tile_editor_view {
    int width, height;              // the display, in layout pixels
    struct custom_tile_box area;    // its work area, relative to the display
    bool layouts_open;              // the Load Layout dialog
    struct tile_editor_hit hover;   // drawn highlighted
};

#define TILE_EDITOR_PADDING_MAX 64  // KWin's padding spin box goes from 0 to 64 (Main.qml)

struct tile_editor_hit tile_editor_hit_test(const struct custom_tiles *tiles, const struct tile_editor_view *view,
    double x, double y);
bool tile_editor_hit_same(struct tile_editor_hit a, struct tile_editor_hit b);

// The Load Layout dialog's buttons (Main.qml): the layout is replaced by the one chosen.
bool tile_editor_apply_preset(struct custom_tiles *tiles, enum tile_editor_action preset);

struct wlr_buffer;
// The whole editor for one display at `scale`; NULL for a bad view or scale.
struct wlr_buffer *tile_editor_render(const struct custom_tiles *tiles, const struct tile_editor_view *view,
    double scale);
