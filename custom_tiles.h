#pragma once

// Custom tile layouts, as KWin 6.8 keeps them (kwin src/tiles/customtile.cpp, tile.cpp, tilemanager.cpp):
// for each desktop on each display, a tree of tiles. A layout tile splits its area into children side
// by side (horizontal), stacked (vertical) or freely placed (floating); the leaves are where windows
// go. Sizes are fractions of the display's work area. Tracker #1017, piece E, part E6.
//
// Layouts are read from and written to where KWin keeps them, kwinrc [Tiling][<desktop id>][<display
// uuid>] tiles= (the JSON TileManager::tileToJSon writes) and padding=, so KDE and Lavender share them.
// This file holds the tree and its rules only; main.c keeps one per desktop and display, places
// windows and draws the editor.

#include <stdbool.h>
#include <stddef.h>

#define CUSTOM_TILES_MAX 64
#define CUSTOM_TILE_CHILDREN_MAX 16
#define CUSTOM_TILE_MINIMUM 0.15        // Tile::m_minimumSize, a fraction of the display
#define CUSTOM_TILES_DEFAULT_PADDING 4  // Tile::m_padding, in pixels
#define CUSTOM_TILES_JSON_MAX 8192

enum custom_tile_layout { CUSTOM_TILE_HORIZONTAL, CUSTOM_TILE_VERTICAL, CUSTOM_TILE_FLOATING };

enum custom_tile_edge { CUSTOM_TILE_LEFT, CUSTOM_TILE_TOP, CUSTOM_TILE_RIGHT, CUSTOM_TILE_BOTTOM };

struct custom_tile_rect {
    double x, y, width, height;
};

struct custom_tile_box {
    int x, y, width, height;
};

struct custom_tile {
    bool used;
    int parent;                                  // -1 for the root, which is always tile 0
    int children[CUSTOM_TILE_CHILDREN_MAX];
    int child_count;
    enum custom_tile_layout layout;
    struct custom_tile_rect rect;
    bool lock;                                   // CustomTile::m_geometryLock
};

struct custom_tiles {
    struct custom_tile tiles[CUSTOM_TILES_MAX];
    double padding;
};

// TileManager::readSettings's createDefaultSetup: three columns, 25%, 50% and 25%.
void custom_tiles_default(struct custom_tiles *tiles);
// TileManager::readSettings: `json` is the tiles= value. NULL or empty text gives the default; text that
// does not parse gives the default too, and false. `padding` comes from padding= (KWin's default 4).
bool custom_tiles_load(struct custom_tiles *tiles, const char *json, double padding);
// TileManager::tileToJSon in QJsonDocument::Compact form (keys in Qt's sorted order). False when it does
// not fit.
bool custom_tiles_save(const struct custom_tiles *tiles, char *out, size_t size);

bool custom_tiles_valid(const struct custom_tiles *tiles, int tile);
bool custom_tiles_is_layout(const struct custom_tiles *tiles, int tile);
// The leaves (tiles windows go in), in tree order; returns how many, at most `max`.
int custom_tiles_leaves(const struct custom_tiles *tiles, int *out, int max);

// CustomTile::split: a leaf becomes two (or gets a floating tile). Returns the new tile, or -1.
int custom_tiles_split(struct custom_tiles *tiles, int tile, enum custom_tile_layout direction);
// CustomTile::remove: the tile goes and its neighbours take its room. The root can't be removed.
bool custom_tiles_remove(struct custom_tiles *tiles, int tile);
// CustomTile::setRelativeGeometry: neighbours and children follow; false when the minimum size or the
// display's edges refuse it (nothing changes then).
bool custom_tiles_set_rect(struct custom_tiles *tiles, int tile, struct custom_tile_rect rect);
// Moves one edge of a tile to `position` (a fraction of the display), with its neighbours. For the
// editor's handles and for resizing a window in a tile (Tile::resizeByPixels, resizeFromGravity).
bool custom_tiles_move_edge(struct custom_tiles *tiles, int tile, enum custom_tile_edge edge, double position);
// CustomTile::nextTileAt: the tile across an edge, looking up the tree; -1 at the display's edge.
int custom_tiles_next_at(const struct custom_tiles *tiles, int tile, enum custom_tile_edge edge);
// Whether the tile has a neighbour across the edge it would be resized from (Tile::supportsResizeGravity).
bool custom_tiles_resizable_at(const struct custom_tiles *tiles, int tile, enum custom_tile_edge edge);

// Tile::absoluteGeometry in `area` (the display's work area, layout coordinates).
struct custom_tile_box custom_tiles_box(const struct custom_tiles *tiles, int tile, struct custom_tile_box area);
// Tile::windowGeometry: the box less padding, half between tiles and whole at the display's edges.
struct custom_tile_box custom_tiles_window_box(const struct custom_tiles *tiles, int tile,
    struct custom_tile_box area);
// RootTile::pick: the leaf under the point, or the nearest one; -1 when there are no leaves.
int custom_tiles_pick(const struct custom_tiles *tiles, struct custom_tile_box area, double x, double y);

// The display's uuid as KWin names it in kwinoutputconfig.json (the "outputs" list), found by connector
// name when exactly one entry has it. False when the file says nothing about the display; then carabiner
// uses the connector name, as it already reports to KDE's display settings.
bool custom_tiles_output_uuid(const char *kwinoutputconfig, const char *connector, char *out, size_t size);
