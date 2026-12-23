#include <assert.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_scene.h>

#include "window_switcher.h"

static void test_config(void) {
    struct switcher_config config;
    switcher_config_defaults(&config);
    /* KWin 6.8's tabboxconfig.h defaults. */
    assert(config.layout == SWITCHER_LAYOUT_GRID && config.show_popup && config.highlight);
    assert(config.desktop_mode == SWITCHER_DESKTOPS_CURRENT && config.applications_mode == SWITCHER_APPS_ALL);
    assert(config.minimized_mode == SWITCHER_MINIMIZED_ANY && !config.minimized_last);
    assert(config.switching_mode == SWITCHER_ORDER_RECENT && config.delay_ms == 90);

    const char *kwinrc =
        "[TabBox]\n"
        "LayoutName=compact\n"
        "HighlightWindows=false\n"
        "MinimizedMode=1\n"
        "OrderMinimizedMode=1\n"
        "DelayTime=0\n"
        "DesktopMode=7\n"
        "SwitchingMode=1\n"
        "\n"
        "[TabBoxAlternative]\n"
        "LayoutName=thumbnail_grid\n"
        "ApplicationsMode=1\n"
        "ShowTabBox=false\n";
    switcher_config_parse(&config, kwinrc, "TabBox");
    assert(config.layout == SWITCHER_LAYOUT_LIST && !config.highlight);
    assert(config.minimized_mode == SWITCHER_MINIMIZED_HIDE && config.minimized_last && config.delay_ms == 0);
    assert(config.desktop_mode == SWITCHER_DESKTOPS_CURRENT); /* out of range: default kept */
    assert(config.switching_mode == SWITCHER_ORDER_STACKING);
    switcher_config_defaults(&config);
    switcher_config_parse(&config, kwinrc, "TabBoxAlternative");
    assert(config.layout == SWITCHER_LAYOUT_GRID && config.applications_mode == SWITCHER_APPS_ONE_EACH);
    assert(!config.show_popup && config.highlight);
    /* Missing text or group leaves the defaults. */
    switcher_config_defaults(&config);
    switcher_config_parse(&config, NULL, "TabBox");
    switcher_config_parse(&config, "[Other]\nDelayTime=5\n", "TabBox");
    assert(config.delay_ms == 90);
}

static void test_choose(void) {
    const struct switcher_candidate windows[] = {
        {.app_id = "kate", .current_desktop = true, .stacking = 3},
        {.app_id = "konsole", .minimized = true, .current_desktop = true, .stacking = 1},
        {.app_id = "kate", .current_desktop = true, .stacking = 0},
        {.app_id = "dolphin", .current_desktop = false, .stacking = 2},
        {.app_id = NULL, .current_desktop = true, .stacking = 4},
    };
    size_t out[5];
    struct switcher_config config;
    switcher_config_defaults(&config);
    assert(switcher_choose(windows, 5, &config, false, NULL, out) == 4);
    assert(out[0] == 0 && out[1] == 1 && out[2] == 2 && out[3] == 4);
    /* Walk Through Windows of Current Application. */
    assert(switcher_choose(windows, 5, &config, true, "kate", out) == 2 && out[0] == 0 && out[1] == 2);
    assert(switcher_choose(windows, 5, &config, true, NULL, out) == 0);
    assert(switcher_choose(windows, 5, &config, true, "", out) == 0);
    /* One window per application keeps the most recent one; windows without an app id each count. */
    config.applications_mode = SWITCHER_APPS_ONE_EACH;
    assert(switcher_choose(windows, 5, &config, false, NULL, out) == 3);
    assert(out[0] == 0 && out[1] == 1 && out[2] == 4);
    switcher_config_defaults(&config);
    config.minimized_mode = SWITCHER_MINIMIZED_HIDE;
    assert(switcher_choose(windows, 5, &config, false, NULL, out) == 3 && out[1] == 2);
    config.minimized_mode = SWITCHER_MINIMIZED_ONLY;
    assert(switcher_choose(windows, 5, &config, false, NULL, out) == 1 && out[0] == 1);
    switcher_config_defaults(&config);
    config.minimized_last = true;
    assert(switcher_choose(windows, 5, &config, false, NULL, out) == 4);
    assert(out[0] == 0 && out[1] == 2 && out[2] == 4 && out[3] == 1);
    switcher_config_defaults(&config);
    config.switching_mode = SWITCHER_ORDER_STACKING;
    assert(switcher_choose(windows, 5, &config, false, NULL, out) == 4);
    assert(out[0] == 2 && out[1] == 1 && out[2] == 0 && out[3] == 4);
    switcher_config_defaults(&config);
    config.desktop_mode = SWITCHER_DESKTOPS_ALL;
    assert(switcher_choose(windows, 5, &config, false, NULL, out) == 5);
    config.desktop_mode = SWITCHER_DESKTOPS_OTHERS;
    assert(switcher_choose(windows, 5, &config, false, NULL, out) == 1 && out[0] == 3);
}

static void test_grid(void) {
    struct switcher_grid grid;
    /* Three windows on a full HD screen: one row of 288x162 thumbnails with a 36 px caption row. */
    assert(switcher_grid_layout(3, 0, 1920, 1080, &grid));
    assert(grid.unit == 18 && grid.thumb_width == 288 && grid.thumb_height == 162 && grid.caption_height == 36);
    assert(grid.columns == 3 && grid.rows == 1 && grid.cell_width == 300 && grid.cell_height == 210);
    assert(grid.width == 924 && grid.height == 234);
    /* Seven windows: main.qml's greedy column count picks 4 columns (fewest empty cells). */
    assert(switcher_grid_layout(7, 5, 1920, 1080, &grid));
    assert(grid.columns == 4 && grid.rows == 2 && grid.visible_rows == 2 && grid.first_row == 0);
    int x, y;
    assert(switcher_grid_thumb(&grid, 5, &x, &y) && x == 318 && y == 228);
    /* Forty windows scroll to keep the selected one in view. */
    assert(switcher_grid_layout(40, 39, 1920, 1080, &grid));
    assert(grid.columns == 5 && grid.rows == 8 && grid.visible_rows == 3 && grid.first_row == 5);
    assert(!switcher_grid_thumb(&grid, 0, &x, &y) && switcher_grid_thumb(&grid, 39, &x, &y));
    /* Too small for a cell: the caller falls back to the list. */
    assert(!switcher_grid_layout(2, 0, 200, 150, &grid));
    assert(!switcher_grid_layout(0, 0, 1920, 1080, &grid));
    assert(!switcher_grid_layout(2, 2, 1920, 1080, &grid));

    /* The popup in a scene; windows without surfaces get no thumbnails but the chrome still draws. */
    struct wlr_scene *scene = wlr_scene_create();
    assert(scene);
    struct switcher_view *view = switcher_view_create(&scene->tree);
    assert(view);
    const struct switcher_view_window windows[] = {
        {.title = "Document"}, {.title = "<b>Bold?</b> \xff"}, {.app_id = "org.kde.konsole", .minimized = true}};
    assert(switcher_view_show(view, windows, 3, 0, 0, 0, 1920, 1080, 1.5));
    assert(switcher_view_show(view, windows, 3, 2, 0, 0, 1920, 1080, 1.5));
    assert(!switcher_view_show(view, windows, 2, 0, 0, 0, 1920, 1080, 1)); /* the list can't change */
    switcher_view_destroy(view);
    wlr_scene_node_destroy(&scene->tree.node);
}

int main(void) {
    test_config();
    test_choose();
    test_grid();
    assert(switcher_edge_start(11, 200, 600));
    assert(!switcher_edge_start(12, 200, 600));
    assert(!switcher_edge_start(0, 80, 600));
    assert(switcher_edge_finish(72, 36, 650));
    assert(!switcher_edge_finish(71, 0, 650));
    assert(!switcher_edge_finish(100, 37, 650));
    assert(!switcher_edge_finish(100, 0, 651));
    assert(switcher_touch_row(20, 40, 440, 2) == 0);
    assert(switcher_touch_row(20, 76, 440, 2) == 1);
    assert(switcher_touch_row(20, 112, 440, 2) == 2);
    assert(switcher_touch_row(0, 76, 440, 2) == 2);
    assert(switcher_step(3, 0, false) == 1);
    assert(switcher_step(3, 2, false) == 0);
    assert(switcher_step(3, 0, true) == 2);
    assert(switcher_step(3, 3, false) == 0);
    assert(switcher_step(3, 3, true) == 2);
    assert(switcher_first_row(12, 0, 5) == 0);
    assert(switcher_first_row(12, 8, 5) == 6);
    assert(switcher_first_row(12, 11, 5) == 7);
    assert(switcher_first_row(3, 2, 5) == 0);

    const struct switcher_entry entries[] = {
        {.title = "Document"},
        {.title = "<i>Invalid UTF-8 \xff and 日本語</i>", .minimized = true}};
    assert(!switcher_render(entries, 2, 0, 0, 2, 16, 145, 1, false));
    struct wlr_buffer *image = switcher_render(entries, 2, 1, 0, 2, 440, 145, 1.5, true);
    assert(image && image->width == 660 && image->height == 218);
    void *pixels;
    uint32_t format;
    size_t stride;
    assert(wlr_buffer_begin_data_ptr_access(image, WLR_BUFFER_DATA_PTR_ACCESS_READ,
        &pixels, &format, &stride));
    assert(pixels && stride >= 660 * 4);
    wlr_buffer_end_data_ptr_access(image);
    wlr_buffer_drop(image);
    return 0;
}
