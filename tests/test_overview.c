#include <assert.h>
#include <string.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_scene.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "overview.h"

static int closed_calls, desktop_calls;
static unsigned last_desktop;
static bool last_stay;

static void on_closed(void *data) {
    (void)data;
    closed_calls++;
}

static void on_desktop(void *data, unsigned desktop, bool stay_open) {
    (void)data;
    desktop_calls++;
    last_desktop = desktop;
    last_stay = stay_open;
}

int main(void) {
    /* Search matching: case-insensitive substring of the caption or app id. */
    assert(overview_text_matches("Kate - notes.txt", "org.kde.kate", ""));
    assert(overview_text_matches("Kate - notes.txt", "org.kde.kate", "NOTES"));
    assert(overview_text_matches("Untitled", "org.kde.konsole", "konsole"));
    assert(!overview_text_matches("Untitled", "org.kde.konsole", "dolphin"));
    assert(!overview_text_matches(NULL, NULL, "x"));
    assert(overview_text_matches("Café", NULL, "café"));

    /* Editing the search text, UTF-8 safe. */
    char text[8] = "";
    assert(overview_edit_text(text, sizeof(text), 'a'));
    assert(overview_edit_text(text, sizeof(text), 0xe9));   /* é, two bytes */
    assert(overview_edit_text(text, sizeof(text), 0x65e5)); /* 日, three bytes */
    assert(strcmp(text, "a\xc3\xa9\xe6\x97\xa5") == 0);
    assert(!overview_edit_text(text, sizeof(text), 0x1f600)); /* four more bytes don't fit */
    assert(!overview_edit_text(text, sizeof(text), '\n'));
    assert(overview_edit_text(text, sizeof(text), 0) && strcmp(text, "a\xc3\xa9") == 0);
    assert(overview_edit_text(text, sizeof(text), 0) && strcmp(text, "a") == 0);
    assert(overview_edit_text(text, sizeof(text), 0) && !text[0]);
    assert(!overview_edit_text(text, sizeof(text), 0));

    /* Arrow-key moves between boxes. */
    const struct wlr_box boxes[] = {{0, 0, 100, 100}, {200, 0, 100, 100}, {0, 200, 100, 100}, {200, 210, 100, 100}};
    assert(overview_next(boxes, 4, 0, 1, 0) == 1);
    assert(overview_next(boxes, 4, 0, 0, 1) == 2);
    assert(overview_next(boxes, 4, 1, 0, 1) == 3);
    assert(overview_next(boxes, 4, 3, -1, 0) == 2);
    assert(overview_next(boxes, 4, 0, -1, 0) == 4);
    assert(overview_next(boxes, 4, 0, 0, -1) == 4);

    /* A press becomes a drag after 8 px. */
    assert(!overview_drag_started(100, 100, 105, 105));
    assert(overview_drag_started(100, 100, 109, 100));

    /* Grid View's shape. */
    unsigned columns, rows;
    overview_grid_shape(5, 2, &columns, &rows);
    assert(columns == 3 && rows == 2);
    overview_grid_shape(4, 1, &columns, &rows);
    assert(columns == 4 && rows == 1);
    overview_grid_shape(2, 5, &columns, &rows);
    assert(columns == 1 && rows == 2);
    overview_grid_shape(0, 0, &columns, &rows);
    assert(columns == 1 && rows == 1);

    /* The overview in a scene, with windows that have no surfaces (skipped) on two outputs. */
    struct wl_event_loop *loop = wl_event_loop_create();
    struct wlr_scene *scene = wlr_scene_create();
    assert(loop && scene);
    const struct overview_callbacks callbacks = {.closed = on_closed, .select_desktop = on_desktop};
    struct overview *overview = overview_create(loop, &scene->tree, &callbacks);
    assert(overview && overview_current_mode(overview) == OVERVIEW_CLOSED);
    const struct overview_output outputs[] = {{{0, 0, 1920, 1080}, 1}, {{1920, 0, 1280, 1024}, 1.25}};
    const struct overview_window windows[] = {{.handle = (void *)1, .box = {10, 10, 800, 600}, .title = "a"}};
    const struct overview_desktops desktops = {.count = 5, .current = 1, .rows = 2};
    assert(!overview_open(overview, OVERVIEW_OVERVIEW, windows, 1, outputs, 0, desktops, NULL));
    assert(overview_open(overview, OVERVIEW_OVERVIEW, windows, 1, outputs, 2, desktops, "org.kde.kate"));
    assert(overview_current_mode(overview) == OVERVIEW_OVERVIEW);
    /* Typing filters (nothing matches: "No matches"), Backspace edits, Escape closes. */
    overview_key(overview, XKB_KEY_k, 'k');
    overview_key(overview, XKB_KEY_BackSpace, 0);
    overview_key(overview, XKB_KEY_Down, 0);
    /* The desktop bar: the third desktop on the first output (five 254x143 cells centred from x 301). */
    overview_pointer_motion(overview, 960, 50);
    overview_pointer_button(overview, 960, 50, 0x110, true);
    overview_pointer_button(overview, 960, 50, 0x110, false);
    assert(desktop_calls == 1 && last_desktop == 2 && last_stay);
    overview_key(overview, XKB_KEY_Escape, 0);
    assert(overview_current_mode(overview) == OVERVIEW_CLOSED && closed_calls == 1);

    /* Grid View: arrows move between desktops, Enter picks one and closes. */
    assert(overview_open(overview, OVERVIEW_GRID, windows, 1, outputs, 2, desktops, NULL));
    overview_key(overview, XKB_KEY_Right, 0);
    overview_key(overview, XKB_KEY_Return, 0);
    assert(overview_current_mode(overview) == OVERVIEW_CLOSED && closed_calls == 2);
    assert(desktop_calls == 2 && last_desktop == 2 && !last_stay);

    /* A click on empty space closes Present Windows. */
    assert(overview_open(overview, OVERVIEW_PRESENT_ALL, windows, 1, outputs, 2, desktops, NULL));
    overview_pointer_button(overview, 5, 1070, 0x110, true);
    overview_pointer_button(overview, 5, 1070, 0x110, false);
    assert(overview_current_mode(overview) == OVERVIEW_CLOSED && closed_calls == 3);

    overview_forget(overview, (void *)1);
    overview_destroy(overview);
    wlr_scene_node_destroy(&scene->tree.node);
    wl_event_loop_destroy(loop);
    return 0;
}
