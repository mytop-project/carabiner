// The tile editor (Meta+T, tracker #1017, piece E, E6): what each point hits, KWin's ready layouts, drawing.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/types/wlr_buffer.h>

#include "tile_editor.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static double width_of(const struct custom_tiles *t, int tile) {
    return t->tiles[tile].rect.width;
}

static void test_hits(void) {
    struct custom_tiles t;
    custom_tiles_default(&t);
    int leaves[CUSTOM_TILES_MAX];
    custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX);
    const struct tile_editor_view view = {.width = 1920, .height = 1080, .area = {0, 0, 1920, 1080}};
    // The middle column (480..1440) has its four buttons in a column at its centre.
    struct tile_editor_hit hit = tile_editor_hit_test(&t, &view, 960, 540 - 2 * 36 + 10);
    CHECK(hit.action == TILE_EDITOR_SPLIT_HORIZONTAL && hit.tile == leaves[1]);
    hit = tile_editor_hit_test(&t, &view, 960, 540 + 36 + 10);
    CHECK(hit.action == TILE_EDITOR_DELETE && hit.tile == leaves[1]);
    // The handle on the middle column's left edge; the left column has none on the display's edge.
    hit = tile_editor_hit_test(&t, &view, 481, 300);
    CHECK(hit.action == TILE_EDITOR_EDGE && hit.tile == leaves[1] && hit.edge == CUSTOM_TILE_LEFT);
    hit = tile_editor_hit_test(&t, &view, 1, 300);
    CHECK(hit.action == TILE_EDITOR_BACKGROUND);
    // Elsewhere in a tile: nothing there, so a click closes the editor as KWin's does.
    hit = tile_editor_hit_test(&t, &view, 700, 100);
    CHECK(hit.action == TILE_EDITOR_BACKGROUND);
    // The toolbar in the top-right corner.
    hit = tile_editor_hit_test(&t, &view, 1920 - 344 + 82 + 5, 20);
    CHECK(hit.action == TILE_EDITOR_PADDING_LESS);
    hit = tile_editor_hit_test(&t, &view, 1920 - 344 + 156 + 5, 20);
    CHECK(hit.action == TILE_EDITOR_PADDING_MORE);
    hit = tile_editor_hit_test(&t, &view, 1920 - 344 + 198 + 50, 20);
    CHECK(hit.action == TILE_EDITOR_LOAD_LAYOUT);
    hit = tile_editor_hit_test(&t, &view, 1920 - 344 + 20, 20);
    CHECK(hit.action == TILE_EDITOR_PANEL);
    // With Load Layout open, only the dialog answers; a click outside closes it.
    struct tile_editor_view dialog = view;
    dialog.layouts_open = true;
    const double dialog_x = (1920 - (3 * 120 + 4 * 12)) / 2.0, dialog_y = (1080 - (80 + 30 + 3 * 12)) / 2.0;
    hit = tile_editor_hit_test(&t, &dialog, dialog_x + 12 + 132 + 10, dialog_y + 12 + 10);
    CHECK(hit.action == TILE_EDITOR_PRESET_THREE_COLUMNS);
    hit = tile_editor_hit_test(&t, &dialog, 50, 50);
    CHECK(hit.action == TILE_EDITOR_CLOSE_LAYOUTS);
    // A small tile shows its buttons as a row of icons.
    struct tile_editor_view small = {.width = 600, .height = 150, .area = {0, 0, 600, 150}};
    hit = tile_editor_hit_test(&t, &small, 300 - (4 * 30 + 3 * 6) / 2.0 + 5, 75);
    CHECK(hit.action == TILE_EDITOR_SPLIT_HORIZONTAL && hit.tile == leaves[1]);
}

static void test_presets(void) {
    struct custom_tiles t;
    custom_tiles_default(&t);
    CHECK(tile_editor_apply_preset(&t, TILE_EDITOR_PRESET_TWO_COLUMNS));
    int leaves[CUSTOM_TILES_MAX];
    CHECK(custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX) == 2);
    CHECK(width_of(&t, leaves[0]) > 0.499 && width_of(&t, leaves[0]) < 0.501);
    CHECK(tile_editor_apply_preset(&t, TILE_EDITOR_PRESET_TWO_COLUMNS_SPLIT));
    CHECK(custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX) == 3);
    CHECK(width_of(&t, leaves[0]) > 0.399 && width_of(&t, leaves[0]) < 0.401);
    CHECK(t.tiles[leaves[0]].rect.height > 0.499 && t.tiles[leaves[0]].rect.height < 0.501);
    CHECK(width_of(&t, leaves[2]) > 0.599 && width_of(&t, leaves[2]) < 0.601);
    CHECK(tile_editor_apply_preset(&t, TILE_EDITOR_PRESET_THREE_COLUMNS));
    CHECK(custom_tiles_leaves(&t, leaves, CUSTOM_TILES_MAX) == 3);
    CHECK(width_of(&t, leaves[1]) > 0.499 && width_of(&t, leaves[1]) < 0.501);
    char json[CUSTOM_TILES_JSON_MAX];
    CHECK(custom_tiles_save(&t, json, sizeof(json)));
    CHECK(!strcmp(json, "{\"layoutDirection\":\"horizontal\",\"tiles\":[{\"width\":0.25},{\"width\":0.5},{\"width\":0.25}]}"));
    CHECK(!tile_editor_apply_preset(&t, TILE_EDITOR_DELETE));
}

static void test_render(void) {
    struct custom_tiles t;
    custom_tiles_default(&t);
    struct tile_editor_view view = {.width = 800, .height = 600, .area = {0, 30, 800, 570}};
    view.hover = (struct tile_editor_hit){.action = TILE_EDITOR_SPLIT_VERTICAL, .tile = 2};
    struct wlr_buffer *buffer = tile_editor_render(&t, &view, 1.5);
    CHECK(buffer && buffer->width == 1200 && buffer->height == 900);
    if (buffer) wlr_buffer_drop(buffer);
    view.layouts_open = true;
    buffer = tile_editor_render(&t, &view, 1);
    CHECK(buffer != NULL);
    if (buffer) wlr_buffer_drop(buffer);
    CHECK(!tile_editor_render(&t, &view, 0.5));
}

int main(void) {
    test_hits();
    test_presets();
    test_render();
    if (failures) {
        fprintf(stderr, "%d failure(s)\n", failures);
        return EXIT_FAILURE;
    }
    puts("tile editor: ok");
    return EXIT_SUCCESS;
}
