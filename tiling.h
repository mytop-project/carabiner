// Quick tiling as KWin does it (tracker #1017, piece E, item K8): halves and quarters of a display's work area,
// set from the keyboard or by dragging a window against a screen edge.
//
// Pure logic only: no wlroots, no windows. main.c asks these functions what to do and does it.
// Each rule below follows KWin v6.8.4; the function it mirrors is named on each declaration.
#ifndef MYTOP_TILING_H
#define MYTOP_TILING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// KWin's QuickTileFlag values (kwin/src/effect/globals.h), so a mode means the same thing here as in KWin.
enum tile_flag {
    TILE_NONE = 0,
    TILE_LEFT = 1 << 0,
    TILE_RIGHT = 1 << 1,
    TILE_TOP = 1 << 2,
    TILE_BOTTOM = 1 << 3,
    TILE_CUSTOM = 1 << 4,   // a custom tile from the tile editor's layout (custom_tiles.h); never combined
    TILE_HORIZONTAL = TILE_LEFT | TILE_RIGHT,
    TILE_VERTICAL = TILE_TOP | TILE_BOTTOM,
};

struct tile_box {
    int x, y, width, height;
};

// The settings from kwinrc [Windows] that quick tiling reads. Defaults are kwin.kcfg's.
struct tiling_config {
    bool electric_border_tiling;     // ElectricBorderTiling: dragging to the left or right edge tiles
    bool electric_border_maximize;   // ElectricBorderMaximize: dragging to the top edge maximizes
    double electric_border_corner_ratio; // ElectricBorderCornerRatio: how far down a side still makes a quarter
};

void tiling_config_defaults(struct tiling_config *config);
// Reads the [Windows] keys above from the text of a kwinrc. Missing or unreadable keys keep their defaults.
// NULL `text` gives the defaults.
void tiling_config_from_kwinrc(const char *text, struct tiling_config *config);

// Drops a side pair asked for at once (left and right together, top and bottom together), as
// Window::setQuickTileMode does before picking a tile. The result is a half, a quarter or TILE_NONE.
uint32_t tiling_sanitize(uint32_t mode);

// Window::combineQuickTileMode (window.cpp): what a new direction does to the tile a window is already in.
uint32_t tiling_combine(uint32_t mode, uint32_t old);

// The box of a half or quarter inside `area`, as QuickRootTile lays them out (tiles/quicktile.cpp: halves at
// 0.5). False for TILE_NONE or an empty area. Odd sizes give the extra pixel to the right and bottom tiles.
bool tiling_geometry(uint32_t mode, struct tile_box area, struct tile_box *out);

enum tiling_direction { TILING_WEST, TILING_EAST, TILING_NORTH, TILING_SOUTH };

// Workspace::findOutput(reference, direction, wrapAround = false) (workspace.cpp): the display next to
// `boxes[reference]` in `direction`, among the displays on the same row (east, west) or column (north, south),
// ordered by their centres. Returns `reference` when there is none.
size_t tiling_next_display(const struct tile_box *boxes, size_t count, size_t reference, enum tiling_direction direction);

// What a quick-tile shortcut does: Window::handleQuickTileShortcut (window.cpp).
struct tiling_shortcut_input {
    uint32_t requested;    // the shortcut's mode: one side, or a corner for the quarter shortcuts
    uint32_t current;      // the window's tile now (TILE_NONE when floating or maximized)
    bool maximized;        // the window is maximized
    bool has_display[4];   // a display exists next to this one, indexed by enum tiling_direction
};
struct tiling_shortcut_result {
    uint32_t mode;         // the tile to set; TILE_NONE leaves the tile (the window floats again)
    bool remember_restore; // the window is leaving floating: remember its box first
    int move_horizontal;   // -1 move to the display to the west, 1 east, 0 stay
    int move_vertical;     // -1 north, 1 south, 0 stay
};
struct tiling_shortcut_result tiling_shortcut(const struct tiling_shortcut_input *input);

// Dragging a window: Window::checkQuickTilingMaximizationZones (window.cpp).
struct tiling_drag_input {
    struct tile_box display;  // the display under the pointer, whole
    struct tile_box area;     // its work area (KWin's MaximizeArea)
    double x, y;              // the pointer
    bool maximizable;
    // Another display continues past this edge of the work area (KWin's isInScreen checks one pixel outside).
    bool display_left, display_right, display_above;
};
struct tiling_drag_zone {
    uint32_t mode;       // a half or quarter, or TILE_NONE
    bool maximize;       // the top edge: maximize instead
    bool inner_border;   // the edge borders another display: KWin waits TILING_INNER_BORDER_DELAY_MS first
};
#define TILING_SIDE_ZONE_PX 20
#define TILING_TOP_ZONE_PX 5
#define TILING_INNER_BORDER_DELAY_MS 250
struct tiling_drag_zone tiling_drag_zone(const struct tiling_config *config, const struct tiling_drag_input *input);

// KWin's names for the modes, for logs and for the window menu ("left", "top-right", "none").
const char *tiling_mode_name(uint32_t mode);

#endif
