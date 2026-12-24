// Custom tile layouts as KWin keeps them (tracker #1017, piece E, E6): the default, KWin's saved JSON both
// ways, splitting, removing, resizing with neighbours, picking, window boxes, and the display's uuid.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "custom_tiles.h"
#include "json_reader.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static bool near(double a, double b) {
    return fabs(a - b) < 1e-6;
}

static bool rect_is(const struct custom_tiles *t, int tile, double x, double y, double w, double h) {
    const struct custom_tile_rect r = t->tiles[tile].rect;
    const bool ok = near(r.x, x) && near(r.y, y) && near(r.width, w) && near(r.height, h);
    if (!ok) fprintf(stderr, "tile %d is %g,%g %gx%g, want %g,%g %gx%g\n", tile, r.x, r.y, r.width, r.height, x, y, w, h);
    return ok;
}

static void test_json(void) {
    struct json_value *v = json_parse(" {\"a\": [1, 2.5e1, -0.5], \"b\": \"x\\u00e9\\n\", \"c\": true, \"d\": null} ");
    CHECK(v && v->type == JSON_OBJECT && v->count == 4);
    const struct json_value *a = json_get(v, "a");
    double n = 0;
    CHECK(a && a->type == JSON_ARRAY && a->count == 3 && json_number(&a->items[1], &n) && n == 25);
    CHECK(json_string(json_get(v, "b")) && !strcmp(json_string(json_get(v, "b")), "x\xc3\xa9\n"));
    CHECK(json_get(v, "c")->boolean && json_get(v, "d")->type == JSON_NULL && !json_get(v, "e"));
    json_free(v);
    CHECK(!json_parse("{\"a\": 1,}"));
    CHECK(!json_parse("[01]"));
    CHECK(!json_parse("{\"a\" 1}"));
    CHECK(!json_parse("\"\\ud800\""));
    CHECK(!json_parse("[1] x"));
    char deep[200];
    memset(deep, '[', 100);
    memset(deep + 100, ']', 99);
    deep[199] = '\0';
    CHECK(!json_parse(deep)); // too deep (and unbalanced)
}

static void test_default_and_save(void) {
    struct custom_tiles t;
    custom_tiles_default(&t);
    int leaves[CUSTOM_TILES_MAX];
    CHECK(custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX) == 3);
    CHECK(rect_is(&t, leaves[0], 0, 0, 0.25, 1) && rect_is(&t, leaves[1], 0.25, 0, 0.5, 1)
        && rect_is(&t, leaves[2], 0.75, 0, 0.25, 1));
    CHECK(t.padding == 4);
    char json[CUSTOM_TILES_JSON_MAX];
    CHECK(custom_tiles_save(&t, json, sizeof(json)));
    CHECK(!strcmp(json, "{\"layoutDirection\":\"horizontal\",\"tiles\":[{\"width\":0.25},{\"width\":0.5},{\"width\":0.25}]}"));
    char tiny[10];
    CHECK(!custom_tiles_save(&t, tiny, sizeof(tiny)));
}

static void test_load(void) {
    // What KWin writes for two columns, the right one split in two rows, and a floating layout.
    const char *saved = "{\"layoutDirection\":\"horizontal\",\"tiles\":[{\"width\":0.6},"
        "{\"layoutDirection\":\"vertical\",\"tiles\":[{\"height\":0.3},{\"height\":0.7}],\"width\":0.4}]}";
    struct custom_tiles t;
    CHECK(custom_tiles_load(&t, saved, 8));
    CHECK(t.padding == 8);
    int leaves[CUSTOM_TILES_MAX];
    CHECK(custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX) == 3);
    CHECK(rect_is(&t, leaves[0], 0, 0, 0.6, 1));
    CHECK(rect_is(&t, leaves[1], 0.6, 0, 0.4, 0.3));
    CHECK(rect_is(&t, leaves[2], 0.6, 0.3, 0.4, 0.7));
    char json[CUSTOM_TILES_JSON_MAX];
    CHECK(custom_tiles_save(&t, json, sizeof(json)) && !strcmp(json, saved)); // reads and writes back the same

    const char *floating = "{\"layoutDirection\":\"floating\",\"tiles\":["
        "{\"height\":0.5,\"width\":0.5,\"x\":0.1,\"y\":0.2},{\"height\":0.3,\"width\":0.3,\"x\":0.6,\"y\":0.6}]}";
    CHECK(custom_tiles_load(&t, floating, 4));
    CHECK(custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX) == 2 && rect_is(&t, leaves[0], 0.1, 0.2, 0.5, 0.5));
    CHECK(custom_tiles_save(&t, json, sizeof(json)) && !strcmp(json, floating));

    // Nothing saved: KWin's default. Broken JSON: the default too, and false.
    CHECK(custom_tiles_load(&t, NULL, 4) && custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX) == 3);
    CHECK(!custom_tiles_load(&t, "{oops", 4) && custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX) == 3);
    // Widths that don't add up: the last tile still reaches the right edge.
    CHECK(custom_tiles_load(&t, "{\"layoutDirection\":\"horizontal\",\"tiles\":[{\"width\":0.3},{\"width\":0.3}]}", 4));
    custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX);
    CHECK(rect_is(&t, leaves[1], 0.3, 0, 0.7, 1));
}

static void test_split_remove(void) {
    struct custom_tiles t;
    custom_tiles_default(&t);
    int leaves[CUSTOM_TILES_MAX];
    custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX);
    const int middle = leaves[1];
    // Splitting the middle column top and bottom makes a vertical layout inside it.
    const int lower = custom_tiles_split(&t, middle, CUSTOM_TILE_VERTICAL);
    CHECK(lower > 0 && custom_tiles_is_layout(&t, middle));
    CHECK(custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX) == 4);
    CHECK(rect_is(&t, leaves[1], 0.25, 0, 0.5, 0.5) && rect_is(&t, lower, 0.25, 0.5, 0.5, 0.5));
    // Removing one of the two rows leaves the middle column a plain tile again.
    CHECK(custom_tiles_remove(&t, lower));
    CHECK(!custom_tiles_is_layout(&t, middle) && custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX) == 3);
    CHECK(rect_is(&t, middle, 0.25, 0, 0.5, 1));
    CHECK(!custom_tiles_remove(&t, 0)); // the root stays

    // Two columns: splitting the left one left and right adds a column beside it in the root's row.
    CHECK(custom_tiles_load(&t, "{\"layoutDirection\":\"horizontal\",\"tiles\":[{\"width\":0.5},{\"width\":0.5}]}", 4));
    custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX);
    const int left = leaves[0], right = leaves[1];
    const int beside = custom_tiles_split(&t, left, CUSTOM_TILE_HORIZONTAL);
    CHECK(rect_is(&t, left, 0, 0, 0.25, 1) && rect_is(&t, beside, 0.25, 0, 0.25, 1));
    CHECK(t.tiles[0].child_count == 3 && t.tiles[0].children[1] == beside);
    // Removing it gives its room to both neighbours, half each.
    CHECK(custom_tiles_remove(&t, beside));
    CHECK(t.tiles[0].child_count == 2 && !custom_tiles_valid(&t, beside));
    CHECK(rect_is(&t, left, 0, 0, 0.375, 1) && rect_is(&t, right, 0.375, 0, 0.625, 1));
    // A quarter column can't be split in two: KWin's minimum tile size is 15% of the display.
    custom_tiles_default(&t);
    custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX);
    custom_tiles_split(&t, leaves[0], CUSTOM_TILE_HORIZONTAL);
    CHECK(t.tiles[leaves[0]].rect.width >= CUSTOM_TILE_MINIMUM - 1e-9);
}

static void test_resize(void) {
    struct custom_tiles t;
    custom_tiles_default(&t);
    int leaves[CUSTOM_TILES_MAX];
    custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX);
    // Dragging the edge between the left and middle columns moves both.
    CHECK(custom_tiles_move_edge(&t, leaves[0], CUSTOM_TILE_RIGHT, 0.4));
    CHECK(rect_is(&t, leaves[0], 0, 0, 0.4, 1) && rect_is(&t, leaves[1], 0.4, 0, 0.35, 1));
    CHECK(rect_is(&t, leaves[2], 0.75, 0, 0.25, 1));
    // Not below KWin's minimum tile size: nothing changes.
    CHECK(!custom_tiles_move_edge(&t, leaves[0], CUSTOM_TILE_RIGHT, 0.7));
    CHECK(rect_is(&t, leaves[0], 0, 0, 0.4, 1) && rect_is(&t, leaves[1], 0.4, 0, 0.35, 1));
    // A tile in a nested layout: its left edge is the column beside, and its sibling follows.
    const int lower = custom_tiles_split(&t, leaves[1], CUSTOM_TILE_VERTICAL);
    custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX);
    CHECK(custom_tiles_move_edge(&t, lower, CUSTOM_TILE_LEFT, 0.3));
    CHECK(rect_is(&t, leaves[0], 0, 0, 0.3, 1));
    CHECK(near(t.tiles[leaves[1]].rect.x, 0.3) && near(t.tiles[lower].rect.x, 0.3));
    CHECK(custom_tiles_next_at(&t, lower, CUSTOM_TILE_LEFT) == leaves[0]);
    CHECK(custom_tiles_next_at(&t, lower, CUSTOM_TILE_TOP) == leaves[1]);
    CHECK(custom_tiles_next_at(&t, leaves[0], CUSTOM_TILE_LEFT) == -1);
    CHECK(!custom_tiles_resizable_at(&t, leaves[0], CUSTOM_TILE_LEFT));
    CHECK(custom_tiles_resizable_at(&t, leaves[0], CUSTOM_TILE_RIGHT));
}

static void test_boxes_and_pick(void) {
    struct custom_tiles t;
    custom_tiles_default(&t);
    int leaves[CUSTOM_TILES_MAX];
    custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX);
    const struct custom_tile_box area = {0, 32, 1920, 1048}; // a panel at the top
    const struct custom_tile_box left = custom_tiles_box(&t, leaves[0], area);
    CHECK(left.x == 0 && left.y == 32 && left.width == 480 && left.height == 1048);
    // Padding 4: whole at the display's edges, half between tiles.
    const struct custom_tile_box window = custom_tiles_window_box(&t, leaves[0], area);
    CHECK(window.x == 4 && window.y == 36 && window.width == 480 - 4 - 2 && window.height == 1048 - 8);
    const struct custom_tile_box middle = custom_tiles_window_box(&t, leaves[1], area);
    CHECK(middle.x == 482 && middle.width == 960 - 4);
    CHECK(custom_tiles_pick(&t, area, 1000, 500) == leaves[1]);
    CHECK(custom_tiles_pick(&t, area, 1919, 40) == leaves[2]);
    CHECK(custom_tiles_pick(&t, area, -50, 500) == leaves[0]); // outside: the nearest
}

static void test_output_uuid(void) {
    const char *config = "[{\"name\":\"outputs\",\"data\":[{\"connectorName\":\"eDP-1\",\"uuid\":\"aa-11\"},"
        "{\"connectorName\":\"DP-2\",\"uuid\":\"bb-22\"},{\"connectorName\":\"DP-2\",\"uuid\":\"cc-33\"}]},"
        "{\"name\":\"setups\",\"data\":[]}]";
    char uuid[64];
    CHECK(custom_tiles_output_uuid(config, "eDP-1", uuid, sizeof(uuid)) && !strcmp(uuid, "aa-11"));
    CHECK(!custom_tiles_output_uuid(config, "DP-2", uuid, sizeof(uuid))); // two entries: can't tell which
    CHECK(!custom_tiles_output_uuid(config, "HDMI-A-1", uuid, sizeof(uuid)));
    CHECK(!custom_tiles_output_uuid(NULL, "eDP-1", uuid, sizeof(uuid)));
}

int main(void) {
    test_json();
    test_default_and_save();
    test_load();
    test_split_remove();
    test_resize();
    test_boxes_and_pick();
    test_output_uuid();
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return EXIT_FAILURE;
    }
    puts("custom tiles: ok");
    return EXIT_SUCCESS;
}
