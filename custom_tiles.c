#include "custom_tiles.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json_reader.h"

#define EPSILON 1e-9
#define RECURSION_MAX 64

static double right_of(struct custom_tile_rect r) { return r.x + r.width; }
static double bottom_of(struct custom_tile_rect r) { return r.y + r.height; }
// QRectF's setLeft/setTop/setRight/setBottom: one edge moves, the opposite one stays.
static void set_left(struct custom_tile_rect *r, double v) { r->width += r->x - v; r->x = v; }
static void set_top(struct custom_tile_rect *r, double v) { r->height += r->y - v; r->y = v; }
static void set_right(struct custom_tile_rect *r, double v) { r->width = v - r->x; }
static void set_bottom(struct custom_tile_rect *r, double v) { r->height = v - r->y; }
static bool same(double a, double b) { return fabs(a - b) < EPSILON; }
static bool rect_same(struct custom_tile_rect a, struct custom_tile_rect b) {
    return same(a.x, b.x) && same(a.y, b.y) && same(a.width, b.width) && same(a.height, b.height);
}

// QRectF::intersected: an empty rect when they don't overlap.
static struct custom_tile_rect intersect(struct custom_tile_rect a, struct custom_tile_rect b) {
    const double left = fmax(a.x, b.x), top = fmax(a.y, b.y);
    const double right = fmin(right_of(a), right_of(b)), bottom = fmin(bottom_of(a), bottom_of(b));
    if (right <= left || bottom <= top) return (struct custom_tile_rect){0};
    return (struct custom_tile_rect){left, top, right - left, bottom - top};
}

static const struct custom_tile_rect unit = {0, 0, 1, 1};

bool custom_tiles_valid(const struct custom_tiles *tiles, int tile) {
    return tiles && tile >= 0 && tile < CUSTOM_TILES_MAX && tiles->tiles[tile].used;
}

bool custom_tiles_is_layout(const struct custom_tiles *tiles, int tile) {
    return custom_tiles_valid(tiles, tile) && tiles->tiles[tile].child_count > 0;
}

static int row_of(const struct custom_tiles *tiles, int tile) {
    const int parent = tiles->tiles[tile].parent;
    if (parent < 0) return 0;
    for (int i = 0; i < tiles->tiles[parent].child_count; i++) {
        if (tiles->tiles[parent].children[i] == tile) return i;
    }
    return -1;
}

static void reset(struct custom_tiles *tiles, double padding) {
    memset(tiles, 0, sizeof(*tiles));
    tiles->padding = padding;
    tiles->tiles[0] = (struct custom_tile){.used = true, .parent = -1, .rect = unit};
}

// CustomTile::createChildAt: the new tile's first geometry is set without moving neighbours (m_geometryLock).
static int create_child(struct custom_tiles *tiles, int parent, struct custom_tile_rect rect,
        enum custom_tile_layout layout, int position) {
    struct custom_tile *p = &tiles->tiles[parent];
    if (p->child_count == CUSTOM_TILE_CHILDREN_MAX) return -1;
    int index = -1;
    for (int i = 1; i < CUSTOM_TILES_MAX; i++) {
        if (!tiles->tiles[i].used) {
            index = i;
            break;
        }
    }
    if (index < 0) return -1;
    // Tile::setRelativeGeometry's minimum size.
    rect.width = fmax(rect.width, CUSTOM_TILE_MINIMUM);
    rect.height = fmax(rect.height, CUSTOM_TILE_MINIMUM);
    tiles->tiles[index] = (struct custom_tile){.used = true, .parent = parent, .layout = layout, .rect = rect};
    if (position < 0 || position > p->child_count) position = p->child_count;
    memmove(&p->children[position + 1], &p->children[position], (size_t)(p->child_count - position) * sizeof(int));
    p->children[position] = index;
    p->child_count++;
    return index;
}

int custom_tiles_next_at(const struct custom_tiles *tiles, int tile, enum custom_tile_edge edge) {
    if (!custom_tiles_valid(tiles, tile)) return -1;
    const int parent = tiles->tiles[tile].parent;
    if (parent < 0) return -1;
    const struct custom_tile *p = &tiles->tiles[parent];
    const int index = row_of(tiles, tile);
    int rows = 1, columns = 1;
    if (p->layout == CUSTOM_TILE_VERTICAL) {
        rows = p->child_count > 1 ? p->child_count : 1;
    } else {
        columns = p->child_count > 1 ? p->child_count : 1;
    }
    const int row = index / columns, column = index % columns;
    int sibling = -1;
    switch (edge) {
    case CUSTOM_TILE_LEFT:
        if (column > 0) sibling = p->children[index - 1];
        break;
    case CUSTOM_TILE_TOP:
        if (row > 0) sibling = p->children[columns * (row - 1) + column];
        break;
    case CUSTOM_TILE_RIGHT:
        if (column < columns - 1) sibling = p->children[index + 1];
        break;
    case CUSTOM_TILE_BOTTOM:
        if (row < rows - 1 && columns * (row + 1) + column < p->child_count) {
            sibling = p->children[columns * (row + 1) + column];
        }
        break;
    }
    return sibling >= 0 ? sibling : custom_tiles_next_at(tiles, parent, edge);
}

// Tile::setRelativeGeometry (the base class): only the minimum size.
static void assign(struct custom_tiles *tiles, int tile, struct custom_tile_rect rect) {
    rect.width = fmax(rect.width, CUSTOM_TILE_MINIMUM);
    rect.height = fmax(rect.height, CUSTOM_TILE_MINIMUM);
    tiles->tiles[tile].rect = rect;
}

// CustomTile::setRelativeGeometry, line for line: a tile's moved edge moves the neighbour across it, and its
// children follow it. `depth` guards against a layout that would never settle.
static bool set_rect(struct custom_tiles *tiles, int tile, struct custom_tile_rect geom, int depth) {
    if (depth > RECURSION_MAX) return false;
    struct custom_tile *t = &tiles->tiles[tile];
    if (rect_same(t->rect, geom)) return true;
    struct custom_tile_rect final = intersect(geom, unit);
    final.width = fmax(final.width, CUSTOM_TILE_MINIMUM);
    final.height = fmax(final.height, CUSTOM_TILE_MINIMUM);
    // Couldn't keep the minimum size inside the display: nothing changes.
    if (right_of(final) > 1 + EPSILON || bottom_of(final) > 1 + EPSILON) return false;

    const int parent = t->parent;
    const bool linear_parent = parent >= 0 && tiles->tiles[parent].layout != CUSTOM_TILE_FLOATING;
    if (!t->lock && linear_parent) {
        const bool saved = t->lock;
        t->lock = true;
        if (!same(final.x, t->rect.x)) {
            const int next = custom_tiles_next_at(tiles, tile, CUSTOM_TILE_LEFT);
            if (next >= 0) {
                struct custom_tile_rect g = tiles->tiles[next].rect;
                set_right(&g, final.x);
                if (g.width <= CUSTOM_TILE_MINIMUM) {
                    t->lock = saved;
                    return false;
                }
                set_rect(tiles, next, g, depth + 1);
                set_left(&final, right_of(tiles->tiles[next].rect));
            } else {
                set_left(&final, 0);
            }
        }
        if (!same(final.y, t->rect.y)) {
            const int next = custom_tiles_next_at(tiles, tile, CUSTOM_TILE_TOP);
            if (next >= 0) {
                struct custom_tile_rect g = tiles->tiles[next].rect;
                set_bottom(&g, final.y);
                if (g.height <= CUSTOM_TILE_MINIMUM) {
                    t->lock = saved;
                    return false;
                }
                set_rect(tiles, next, g, depth + 1);
                set_top(&final, bottom_of(tiles->tiles[next].rect));
            } else {
                set_top(&final, 0);
            }
        }
        if (!same(right_of(final), right_of(t->rect))) {
            const int next = custom_tiles_next_at(tiles, tile, CUSTOM_TILE_RIGHT);
            if (next >= 0) {
                struct custom_tile_rect g = tiles->tiles[next].rect;
                set_left(&g, right_of(final));
                if (g.width <= CUSTOM_TILE_MINIMUM) {
                    t->lock = saved;
                    return false;
                }
                set_rect(tiles, next, g, depth + 1);
                set_right(&final, tiles->tiles[next].rect.x);
            } else {
                set_right(&final, 1);
            }
        }
        if (!same(bottom_of(final), bottom_of(t->rect))) {
            const int next = custom_tiles_next_at(tiles, tile, CUSTOM_TILE_BOTTOM);
            if (next >= 0) {
                struct custom_tile_rect g = tiles->tiles[next].rect;
                set_top(&g, bottom_of(final));
                if (g.height <= CUSTOM_TILE_MINIMUM) {
                    t->lock = saved;
                    return false;
                }
                set_rect(tiles, next, g, depth + 1);
                set_bottom(&final, tiles->tiles[next].rect.y);
            } else {
                set_bottom(&final, 1);
            }
        }
        t->lock = saved;
    } else if (parent >= 0 && tiles->tiles[parent].layout == CUSTOM_TILE_FLOATING) {
        final = intersect(geom, tiles->tiles[parent].rect);
    }

    // Children fit in the new size.
    for (int i = 0; i < t->child_count; i++) {
        const int child = t->children[i];
        struct custom_tile_rect g = intersect(tiles->tiles[child].rect, final);
        if (t->layout == CUSTOM_TILE_HORIZONTAL) {
            set_top(&g, final.y);
            set_bottom(&g, bottom_of(final));
        } else if (t->layout == CUSTOM_TILE_VERTICAL) {
            set_left(&g, final.x);
            set_right(&g, right_of(final));
        }
        set_rect(tiles, child, g, depth + 1);
    }
    if (t->child_count > 0) {
        const int first = t->children[0];
        struct custom_tile_rect g = tiles->tiles[first].rect;
        if (t->layout == CUSTOM_TILE_HORIZONTAL) {
            set_left(&g, final.x);
        } else if (t->layout == CUSTOM_TILE_VERTICAL) {
            set_top(&g, final.y);
        }
        set_rect(tiles, first, g, depth + 1);
    }
    // The last child fills the area.
    if (!t->lock && t->child_count > 0 && t->layout != CUSTOM_TILE_FLOATING) {
        const int last = t->children[t->child_count - 1];
        struct custom_tile_rect g = tiles->tiles[last].rect;
        set_right(&g, right_of(final));
        set_bottom(&g, bottom_of(final));
        set_rect(tiles, last, g, depth + 1);
    }
    assign(tiles, tile, final);
    t->lock = false;
    return true;
}

bool custom_tiles_set_rect(struct custom_tiles *tiles, int tile, struct custom_tile_rect rect) {
    if (!custom_tiles_valid(tiles, tile) || tile == 0) return false;
    struct custom_tiles before = *tiles;
    if (!set_rect(tiles, tile, rect, 0)) {
        *tiles = before; // nothing changes on refusal, also when a neighbour already moved
        return false;
    }
    return true;
}

bool custom_tiles_move_edge(struct custom_tiles *tiles, int tile, enum custom_tile_edge edge, double position) {
    if (!custom_tiles_valid(tiles, tile) || tile == 0) return false;
    struct custom_tile_rect r = tiles->tiles[tile].rect;
    switch (edge) {
    case CUSTOM_TILE_LEFT: set_left(&r, position); break;
    case CUSTOM_TILE_TOP: set_top(&r, position); break;
    case CUSTOM_TILE_RIGHT: set_right(&r, position); break;
    case CUSTOM_TILE_BOTTOM: set_bottom(&r, position); break;
    }
    return custom_tiles_set_rect(tiles, tile, r);
}

bool custom_tiles_resizable_at(const struct custom_tiles *tiles, int tile, enum custom_tile_edge edge) {
    if (!custom_tiles_valid(tiles, tile) || tile == 0) return false;
    const int parent = tiles->tiles[tile].parent;
    if (parent >= 0 && tiles->tiles[parent].layout == CUSTOM_TILE_FLOATING) return true;
    // Tile::supportsResizeGravity: not at the display's own edges.
    const struct custom_tile_rect r = tiles->tiles[tile].rect;
    switch (edge) {
    case CUSTOM_TILE_LEFT: return r.x > EPSILON;
    case CUSTOM_TILE_TOP: return r.y > EPSILON;
    case CUSTOM_TILE_RIGHT: return right_of(r) < 1 - EPSILON;
    case CUSTOM_TILE_BOTTOM: return bottom_of(r) < 1 - EPSILON;
    }
    return false;
}

int custom_tiles_split(struct custom_tiles *tiles, int tile, enum custom_tile_layout direction) {
    if (!custom_tiles_valid(tiles, tile)) return -1;
    struct custom_tile *t = &tiles->tiles[tile];
    const int parent = t->parent;
    if (parent >= 0 && (tiles->tiles[parent].child_count < 2 || tiles->tiles[parent].layout == direction)) {
        // A new cell beside this one in the parent's layout.
        struct custom_tile *p = &tiles->tiles[parent];
        if (p->child_count == CUSTOM_TILE_CHILDREN_MAX) return -1;
        t->layout = direction;
        p->layout = direction;
        struct custom_tile_rect g = t->rect;
        if (direction == CUSTOM_TILE_FLOATING) {
            g = (struct custom_tile_rect){t->rect.x + 0.1, t->rect.y + 0.1, 0.3, 0.2};
            set_left(&g, fmax(g.x, p->rect.x));
            set_top(&g, fmax(g.y, p->rect.y));
            set_right(&g, fmin(right_of(g), right_of(p->rect)));
            set_bottom(&g, fmin(bottom_of(g), bottom_of(p->rect)));
        } else if (direction == CUSTOM_TILE_HORIZONTAL) {
            g.width = t->rect.width / 2;
            assign(tiles, tile, g);
            g.x += g.width;
        } else {
            g.height = t->rect.height / 2;
            assign(tiles, tile, g);
            g.y += g.height;
        }
        return create_child(tiles, parent, g, t->layout, row_of(tiles, tile) + 1);
    }
    // A new layout with tiles inside this one.
    t->layout = direction;
    struct custom_tile_rect g = t->rect;
    if (direction == CUSTOM_TILE_FLOATING) {
        struct custom_tile_rect start = t->child_count ? tiles->tiles[t->children[t->child_count - 1]].rect : t->rect;
        g = (struct custom_tile_rect){start.x + 0.05, start.y + 0.05, 0.3, 0.25};
        set_left(&g, fmax(g.x, t->rect.x));
        set_top(&g, fmax(g.y, t->rect.y));
        set_right(&g, fmin(right_of(g), right_of(t->rect)));
        set_bottom(&g, fmin(bottom_of(g), bottom_of(t->rect)));
        return create_child(tiles, tile, g, direction, t->child_count);
    }
    if (t->child_count + 2 > CUSTOM_TILE_CHILDREN_MAX) return -1;
    if (direction == CUSTOM_TILE_HORIZONTAL) {
        g.width = t->rect.width / 2;
        create_child(tiles, tile, g, direction, tiles->tiles[tile].child_count);
        g.x += g.width;
    } else {
        g.height = t->rect.height / 2;
        create_child(tiles, tile, g, direction, tiles->tiles[tile].child_count);
        g.y += g.height;
    }
    return create_child(tiles, tile, g, direction, tiles->tiles[tile].child_count);
}

static void free_subtree(struct custom_tiles *tiles, int tile) {
    for (int i = 0; i < tiles->tiles[tile].child_count; i++) free_subtree(tiles, tiles->tiles[tile].children[i]);
    tiles->tiles[tile].used = false;
}

bool custom_tiles_remove(struct custom_tiles *tiles, int tile) {
    if (!custom_tiles_valid(tiles, tile) || tile == 0) return false;
    const int parent = tiles->tiles[tile].parent;
    struct custom_tile *p = &tiles->tiles[parent];
    const int row = row_of(tiles, tile);
    const int prev = row > 0 ? p->children[row - 1] : -1;
    const int next = row + 1 < p->child_count ? p->children[row + 1] : -1;
    const struct custom_tile_rect gone = tiles->tiles[tile].rect;
    memmove(&p->children[row], &p->children[row + 1], (size_t)(p->child_count - row - 1) * sizeof(int));
    p->child_count--;
    free_subtree(tiles, tile);

    if (p->layout == CUSTOM_TILE_HORIZONTAL) {
        const double middle = gone.x + gone.width / 2;
        if (prev >= 0 && next >= 0) {
            struct custom_tile_rect g = tiles->tiles[prev].rect;
            set_right(&g, middle);
            set_rect(tiles, prev, g, 0);
            g = tiles->tiles[next].rect;
            set_left(&g, middle);
            set_rect(tiles, next, g, 0);
        } else if (prev >= 0) {
            struct custom_tile_rect g = tiles->tiles[prev].rect;
            set_right(&g, right_of(gone));
            set_rect(tiles, prev, g, 0);
        } else if (next >= 0) {
            struct custom_tile_rect g = tiles->tiles[next].rect;
            set_left(&g, gone.x);
            set_rect(tiles, next, g, 0);
        }
    } else if (p->layout == CUSTOM_TILE_VERTICAL) {
        const double middle = gone.y + gone.height / 2;
        if (prev >= 0 && next >= 0) {
            struct custom_tile_rect g = tiles->tiles[prev].rect;
            set_bottom(&g, middle);
            set_rect(tiles, prev, g, 0);
            g = tiles->tiles[next].rect;
            set_top(&g, middle);
            set_rect(tiles, next, g, 0);
        } else if (prev >= 0) {
            struct custom_tile_rect g = tiles->tiles[prev].rect;
            set_bottom(&g, bottom_of(gone));
            set_rect(tiles, prev, g, 0);
        } else if (next >= 0) {
            struct custom_tile_rect g = tiles->tiles[next].rect;
            set_top(&g, gone.y);
            set_rect(tiles, next, g, 0);
        }
    }
    // A linear layout left with one leaf becomes a leaf itself.
    if (parent != 0 && p->child_count == 1 && p->layout != CUSTOM_TILE_FLOATING) {
        const int last = p->children[0];
        if (tiles->tiles[last].child_count == 0) custom_tiles_remove(tiles, last);
    }
    return true;
}

static void collect_leaves(const struct custom_tiles *tiles, int tile, int *out, int max, int *count) {
    const struct custom_tile *t = &tiles->tiles[tile];
    if (t->child_count == 0) {
        if (tile != 0 && *count < max) out[(*count)++] = tile;
        return;
    }
    for (int i = 0; i < t->child_count; i++) collect_leaves(tiles, t->children[i], out, max, count);
}

int custom_tiles_leaves(const struct custom_tiles *tiles, int *out, int max) {
    int count = 0;
    if (tiles && tiles->tiles[0].used) collect_leaves(tiles, 0, out, max, &count);
    return count;
}

struct custom_tile_box custom_tiles_box(const struct custom_tiles *tiles, int tile, struct custom_tile_box area) {
    if (!custom_tiles_valid(tiles, tile)) return (struct custom_tile_box){0};
    const struct custom_tile_rect r = tiles->tiles[tile].rect;
    return (struct custom_tile_box){
        .x = (int)lround(area.x + r.x * area.width), .y = (int)lround(area.y + r.y * area.height),
        .width = (int)lround(r.width * area.width), .height = (int)lround(r.height * area.height),
    };
}

struct custom_tile_box custom_tiles_window_box(const struct custom_tiles *tiles, int tile,
        struct custom_tile_box area) {
    struct custom_tile_box box = custom_tiles_box(tiles, tile, area);
    if (!custom_tiles_valid(tiles, tile)) return box;
    // Inside the area.
    const int right = box.x + box.width < area.x + area.width ? box.x + box.width : area.x + area.width;
    const int bottom = box.y + box.height < area.y + area.height ? box.y + box.height : area.y + area.height;
    if (box.x < area.x) box.x = area.x;
    if (box.y < area.y) box.y = area.y;
    box.width = right - box.x;
    box.height = bottom - box.y;
    const struct custom_tile_rect r = tiles->tiles[tile].rect;
    const double p = tiles->padding;
    const double left = r.x > EPSILON ? p / 2 : p, top = r.y > EPSILON ? p / 2 : p;
    const double right_margin = right_of(r) < 1 - EPSILON ? p / 2 : p;
    const double bottom_margin = bottom_of(r) < 1 - EPSILON ? p / 2 : p;
    box.x += (int)lround(left);
    box.y += (int)lround(top);
    box.width -= (int)lround(left + right_margin);
    box.height -= (int)lround(top + bottom_margin);
    if (box.width < 1) box.width = 1;
    if (box.height < 1) box.height = 1;
    return box;
}

int custom_tiles_pick(const struct custom_tiles *tiles, struct custom_tile_box area, double x, double y) {
    int leaves[CUSTOM_TILES_MAX];
    const int count = custom_tiles_leaves(tiles, leaves, CUSTOM_TILES_MAX);
    int best = -1;
    double best_distance = INFINITY;
    for (int i = 0; i < count; i++) {
        const struct custom_tile_box b = custom_tiles_box(tiles, leaves[i], area);
        double distance = fabs(b.x + b.width / 2.0 - x) + fabs(b.y + b.height / 2.0 - y);
        const bool inside = x >= b.x && x < b.x + b.width && y >= b.y && y < b.y + b.height;
        // Tiles can overlap (floating ones): a tile that holds the point wins, then the nearest centre.
        if (!inside) distance += area.width;
        if (distance < best_distance) {
            best_distance = distance;
            best = leaves[i];
        }
    }
    return best;
}

static void default_layout(struct custom_tiles *tiles, double padding) {
    reset(tiles, padding);
    tiles->tiles[0].layout = CUSTOM_TILE_HORIZONTAL;
    create_child(tiles, 0, (struct custom_tile_rect){0, 0, 0.25, 1}, CUSTOM_TILE_HORIZONTAL, 0);
    create_child(tiles, 0, (struct custom_tile_rect){0.25, 0, 0.5, 1}, CUSTOM_TILE_HORIZONTAL, 1);
    create_child(tiles, 0, (struct custom_tile_rect){0.75, 0, 0.25, 1}, CUSTOM_TILE_HORIZONTAL, 2);
}

void custom_tiles_default(struct custom_tiles *tiles) {
    default_layout(tiles, CUSTOM_TILES_DEFAULT_PADDING);
}

static bool layout_from_name(const char *name, enum custom_tile_layout *out) {
    // TileManager's strToLayoutDirection: anything else is floating.
    if (name && !strcmp(name, "horizontal")) *out = CUSTOM_TILE_HORIZONTAL;
    else if (name && !strcmp(name, "vertical")) *out = CUSTOM_TILE_VERTICAL;
    else *out = CUSTOM_TILE_FLOATING;
    return true;
}

static bool rect_empty(struct custom_tile_rect r) {
    return r.width <= 0 || r.height <= 0;
}

// TileManager::parseTilingJSon.
static void parse_into(struct custom_tiles *tiles, const struct json_value *value, struct custom_tile_rect avail,
        int parent, int depth);

static int parse_object(struct custom_tiles *tiles, const struct json_value *object, struct custom_tile_rect avail,
        int parent, int depth) {
    const enum custom_tile_layout direction = tiles->tiles[parent].layout;
    int created = -1;
    double number;
    if (direction == CUSTOM_TILE_HORIZONTAL) {
        struct custom_tile_rect r = avail;
        if (json_number(json_get(object, "width"), &number)) r.width = fmin(number, avail.width);
        if (!rect_empty(r)) created = create_child(tiles, parent, r, direction, tiles->tiles[parent].child_count);
    } else if (direction == CUSTOM_TILE_VERTICAL) {
        struct custom_tile_rect r = avail;
        if (json_number(json_get(object, "height"), &number)) r.height = fmin(number, avail.height);
        if (!rect_empty(r)) created = create_child(tiles, parent, r, direction, tiles->tiles[parent].child_count);
    } else {
        struct custom_tile_rect r = {0};
        json_number(json_get(object, "x"), &r.x);
        json_number(json_get(object, "y"), &r.y);
        json_number(json_get(object, "width"), &r.width);
        json_number(json_get(object, "height"), &r.height);
        if (!rect_empty(r)) created = create_child(tiles, parent, r, direction, tiles->tiles[parent].child_count);
    }
    const struct json_value *children = json_get(object, "tiles");
    if (created >= 0 && children && children->type == JSON_ARRAY && children->count > 0) {
        layout_from_name(json_string(json_get(object, "layoutDirection")), &tiles->tiles[created].layout);
        parse_into(tiles, children, tiles->tiles[created].rect, created, depth + 1);
    }
    return created;
}

static void parse_into(struct custom_tiles *tiles, const struct json_value *value, struct custom_tile_rect avail,
        int parent, int depth) {
    if (depth > 16 || rect_empty(avail) || value->type != JSON_ARRAY) return;
    for (size_t i = 0; i < value->count; i++) {
        if (value->items[i].type != JSON_OBJECT) continue;
        const int tile = parse_object(tiles, &value->items[i], avail, parent, depth);
        if (tile < 0) continue;
        if (tiles->tiles[parent].layout == CUSTOM_TILE_HORIZONTAL) {
            set_left(&avail, right_of(tiles->tiles[tile].rect));
        } else if (tiles->tiles[parent].layout == CUSTOM_TILE_VERTICAL) {
            set_top(&avail, bottom_of(tiles->tiles[tile].rect));
        }
    }
    // The children fill the parent exactly; the last one grows to its end.
    const struct custom_tile *p = &tiles->tiles[parent];
    if (p->layout != CUSTOM_TILE_FLOATING && p->child_count > 0) {
        struct custom_tile *last = &tiles->tiles[p->children[p->child_count - 1]];
        set_right(&last->rect, right_of(p->rect));
        if (p->layout == CUSTOM_TILE_VERTICAL) set_bottom(&last->rect, bottom_of(p->rect));
    }
}

bool custom_tiles_load(struct custom_tiles *tiles, const char *json, double padding) {
    padding = padding >= 0 ? padding : CUSTOM_TILES_DEFAULT_PADDING;
    if (!json || !*json) {
        default_layout(tiles, padding);
        return true;
    }
    struct json_value *doc = json_parse(json);
    if (!doc || doc->type != JSON_OBJECT) {
        json_free(doc);
        default_layout(tiles, padding);
        return false;
    }
    reset(tiles, padding);
    const struct json_value *children = json_get(doc, "tiles");
    if (children && children->type == JSON_ARRAY && children->count > 0) {
        layout_from_name(json_string(json_get(doc, "layoutDirection")), &tiles->tiles[0].layout);
        parse_into(tiles, children, unit, 0, 0);
    }
    json_free(doc);
    return true;
}

// QJsonDocument::Compact writes doubles in the shortest form that reads back the same.
static void put_number(char *out, size_t size, double value) {
    for (int precision = 1; precision <= 17; precision++) {
        snprintf(out, size, "%.*g", precision, value);
        if (strtod(out, NULL) == value) return;
    }
}

struct writer {
    char *out;
    size_t size, length;
    bool full;
};

static void put(struct writer *w, const char *text) {
    const size_t n = strlen(text);
    if (w->full || w->length + n + 1 > w->size) {
        w->full = true;
        return;
    }
    memcpy(w->out + w->length, text, n + 1);
    w->length += n;
}

static void put_key_number(struct writer *w, bool *first, const char *key, double value) {
    char number[40];
    put_number(number, sizeof(number), value);
    put(w, *first ? "\"" : ",\"");
    put(w, key);
    put(w, "\":");
    put(w, number);
    *first = false;
}

// TileManager::tileToJSon, with QJsonObject's sorted keys: height, layoutDirection, tiles, width, x, y.
static void write_tile(struct writer *w, const struct custom_tiles *tiles, int tile) {
    const struct custom_tile *t = &tiles->tiles[tile];
    const int parent = t->parent;
    const enum custom_tile_layout direction = parent >= 0 ? tiles->tiles[parent].layout : CUSTOM_TILE_HORIZONTAL;
    bool first = true;
    put(w, "{");
    if (parent >= 0 && direction != CUSTOM_TILE_HORIZONTAL) {
        put_key_number(w, &first, "height", t->rect.height);
    }
    if (t->child_count > 0) {
        static const char *const names[] = {"horizontal", "vertical", "floating"};
        put(w, first ? "\"layoutDirection\":\"" : ",\"layoutDirection\":\"");
        put(w, names[t->layout]);
        put(w, "\",\"tiles\":[");
        for (int i = 0; i < t->child_count; i++) {
            if (i) put(w, ",");
            write_tile(w, tiles, t->children[i]);
        }
        put(w, "]");
        first = false;
    }
    if (parent >= 0 && direction != CUSTOM_TILE_VERTICAL) {
        put_key_number(w, &first, "width", t->rect.width);
    }
    if (parent >= 0 && direction == CUSTOM_TILE_FLOATING) {
        put_key_number(w, &first, "x", t->rect.x);
        put_key_number(w, &first, "y", t->rect.y);
    }
    put(w, "}");
}

bool custom_tiles_save(const struct custom_tiles *tiles, char *out, size_t size) {
    if (!tiles || !out || size == 0) return false;
    struct writer w = {.out = out, .size = size};
    out[0] = '\0';
    write_tile(&w, tiles, 0);
    return !w.full;
}

bool custom_tiles_output_uuid(const char *kwinoutputconfig, const char *connector, char *out, size_t size) {
    if (!kwinoutputconfig || !connector || !out || size == 0) return false;
    struct json_value *doc = json_parse(kwinoutputconfig);
    bool found = false;
    const char *uuid = NULL;
    int matches = 0;
    for (size_t i = 0; doc && doc->type == JSON_ARRAY && i < doc->count; i++) {
        const struct json_value *section = &doc->items[i];
        const char *name = json_string(json_get(section, "name"));
        const struct json_value *data = json_get(section, "data");
        if (!name || strcmp(name, "outputs") || !data || data->type != JSON_ARRAY) continue;
        for (size_t j = 0; j < data->count; j++) {
            const char *entry_connector = json_string(json_get(&data->items[j], "connectorName"));
            const char *entry_uuid = json_string(json_get(&data->items[j], "uuid"));
            if (entry_connector && entry_uuid && *entry_uuid && !strcmp(entry_connector, connector)) {
                uuid = entry_uuid;
                matches++;
            }
        }
    }
    if (matches == 1 && strlen(uuid) < size) {
        snprintf(out, size, "%s", uuid);
        found = true;
    }
    json_free(doc);
    return found;
}
