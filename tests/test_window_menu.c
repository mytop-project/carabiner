// The window menu as KWin's UserActionsMenu has it: entries, placement, pointer and keys, drawing
// (tracker #1017, piece E, K9).

#include <stdio.h>
#include <string.h>

#include <wlr/types/wlr_buffer.h>

#include "window_menu.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static int find(const struct window_menu_panel *panel, const char *label) {
    for (size_t i = 0; i < panel->count; i++) {
        if (!strcmp(panel->entries[i].label, label)) return (int)i;
    }
    return -1;
}

static struct window_menu_window_state state(void) {
    struct window_menu_window_state s = {
        .desktop_count = 5, .on_desktops = 1u << 2, .can_add_desktop = true,
        .screen_count = 2, .current_screen = 0,
        .maximizable = true, .minimizable = true, .closeable = true, .movable = true, .resizable = true,
        .fullscreenable = true, .keep_above = true, .rules_supported = true,
    };
    for (int i = 0; i < 5; i++) snprintf(s.desktop_names[i], sizeof(s.desktop_names[i]), "Desktop %d", i + 1);
    snprintf(s.desktop_names[4], sizeof(s.desktop_names[4]), "Mail & Chat");
    snprintf(s.screen_names[0], sizeof(s.screen_names[0]), "eDP-1");
    snprintf(s.screen_names[1], sizeof(s.screen_names[1]), "DP-2");
    return s;
}

static void test_entries(void) {
    struct window_menu menu;
    const struct window_menu_window_state s = state();
    window_menu_build(&menu, &s);
    const struct window_menu_panel *main = &menu.panels[WINDOW_MENU_MAIN];
    // KWin's order: Desktops, Move to Screen, Maximize, Minimize, Keep Above Others, More Actions, -, Close.
    CHECK(main->count == 8);
    CHECK(!strcmp(main->entries[0].label, "Desktops") && main->entries[0].submenu == WINDOW_MENU_DESKTOPS);
    CHECK(main->entries[0].mnemonic == 'd');
    CHECK(!strcmp(main->entries[1].label, "Move to Screen"));
    CHECK(!strcmp(main->entries[2].label, "Maximize") && main->entries[2].checkable && !main->entries[2].checked);
    CHECK(main->entries[4].checked); // keep above
    CHECK(main->entries[6].separator);
    CHECK(!strcmp(main->entries[7].label, "Close") && main->entries[7].command == WINDOW_MENU_CLOSE);
    const struct window_menu_panel *desktops = &menu.panels[WINDOW_MENU_DESKTOPS];
    // desktopPopupAboutToShow: All Desktops, -, each desktop, -, Move to each, -, Add to New Desktop.
    CHECK(desktops->count == 15);
    CHECK(!strcmp(desktops->entries[0].label, "All Desktops") && desktops->entries[0].checkable
        && !desktops->entries[0].checked && desktops->entries[0].command == WINDOW_MENU_ALL_DESKTOPS);
    CHECK(desktops->entries[1].separator);
    CHECK(!strcmp(desktops->entries[2].label, "Desktop 1") && !desktops->entries[2].checked
        && desktops->entries[2].command == WINDOW_MENU_TOGGLE_DESKTOP && desktops->entries[2].argument == 0);
    CHECK(desktops->entries[4].checked && desktops->entries[4].argument == 2);
    CHECK(!strcmp(desktops->entries[6].label, "Mail & Chat") && desktops->entries[6].mnemonic == 0);
    CHECK(desktops->entries[7].separator);
    CHECK(!strcmp(desktops->entries[8].label, "Move to Desktop 1")
        && desktops->entries[8].command == WINDOW_MENU_MOVE_TO_DESKTOP && desktops->entries[8].argument == 0);
    CHECK(!strcmp(desktops->entries[12].label, "Move to Mail & Chat") && desktops->entries[12].argument == 4);
    CHECK(desktops->entries[13].separator);
    CHECK(!strcmp(desktops->entries[14].label, "Add to New Desktop") && desktops->entries[14].enabled
        && desktops->entries[14].command == WINDOW_MENU_ADD_TO_NEW_DESKTOP);
    // On every desktop: All Desktops is checked and no single desktop is; at 25 desktops nothing can be added.
    struct window_menu_window_state everywhere = s;
    everywhere.on_all_desktops = true;
    everywhere.on_desktops = 0;
    everywhere.can_add_desktop = false;
    window_menu_build(&menu, &everywhere);
    CHECK(desktops->entries[0].checked && !desktops->entries[4].checked && !desktops->entries[14].enabled);
    window_menu_build(&menu, &s);
    const struct window_menu_panel *screens = &menu.panels[WINDOW_MENU_SCREENS];
    CHECK(screens->count == 2 && !strcmp(screens->entries[1].label, "Screen 2 (DP-2)"));
    const struct window_menu_panel *more = &menu.panels[WINDOW_MENU_MORE];
    CHECK(find(more, "Keep Below Others") >= 0);
    const int no_border = find(more, "No Titlebar and Frame");
    CHECK(no_border >= 0 && !more->entries[no_border].enabled); // waits for server-side decorations
    CHECK(find(more, "Configure Special Window Settings…") >= 0);

    // One desktop and one screen: those submenus are left out; nothing closeable: Close greyed out.
    struct window_menu_window_state small = s;
    small.desktop_count = 1;
    small.screen_count = 1;
    small.closeable = false;
    window_menu_build(&menu, &small);
    CHECK(menu.panels[WINDOW_MENU_MAIN].count == 6);
    CHECK(!strcmp(menu.panels[WINDOW_MENU_MAIN].entries[0].label, "Maximize"));
    CHECK(!menu.panels[WINDOW_MENU_MAIN].entries[5].enabled);
}

static void test_place(void) {
    struct window_menu menu;
    const struct window_menu_window_state s = state();
    window_menu_build(&menu, &s);
    window_menu_place(&menu, 1800, 1000, 0, 0, 1920, 1080);
    const struct window_menu_panel *main = &menu.panels[WINDOW_MENU_MAIN];
    CHECK(main->x + main->width <= 1920 && main->y + main->height <= 1080);
    CHECK(main->x >= 0 && main->y >= 0);
    CHECK(window_menu_contains(&menu, main->x + 5, main->y + 5));
    CHECK(!window_menu_contains(&menu, main->x - 5, main->y + 5));
}

static void test_pointer(void) {
    struct window_menu menu;
    const struct window_menu_window_state s = state();
    window_menu_build(&menu, &s);
    window_menu_place(&menu, 100, 100, 0, 0, 1920, 1080);
    const struct window_menu_panel *main = &menu.panels[WINDOW_MENU_MAIN];
    const int item = WINDOW_MENU_ITEM_HEIGHT;
    // Hovering the first entry opens the desktop submenu beside the menu.
    struct window_menu_result r = window_menu_pointer_motion(&menu, 150, 100 + WINDOW_MENU_PADDING + 5);
    CHECK(r.redraw && menu.open_submenu == WINDOW_MENU_DESKTOPS && main->highlighted == 0);
    const struct window_menu_panel *desktops = &menu.panels[WINDOW_MENU_DESKTOPS];
    CHECK(desktops->x >= main->x + main->width - WINDOW_MENU_PADDING);
    // Clicking the fourth desktop's own entry (below All Desktops and a separator) adds the window to it.
    r = window_menu_pointer_press(&menu, desktops->x + 20,
        desktops->y + WINDOW_MENU_PADDING + item + WINDOW_MENU_SEPARATOR_HEIGHT + 3 * item + 5);
    CHECK(r.close && r.command == WINDOW_MENU_TOGGLE_DESKTOP && r.argument == 3);
    // Hovering Maximize closes the submenu; clicking it maximizes.
    window_menu_build(&menu, &s);
    window_menu_place(&menu, 100, 100, 0, 0, 1920, 1080);
    window_menu_pointer_motion(&menu, 150, 100 + WINDOW_MENU_PADDING + 5);
    r = window_menu_pointer_motion(&menu, 150, 100 + WINDOW_MENU_PADDING + 2 * item + 5);
    CHECK(menu.open_submenu == -1);
    r = window_menu_pointer_press(&menu, 150, 100 + WINDOW_MENU_PADDING + 2 * item + 5);
    CHECK(r.close && r.command == WINDOW_MENU_MAXIMIZE);
    // A click outside dismisses the menu with nothing chosen.
    window_menu_build(&menu, &s);
    window_menu_place(&menu, 100, 100, 0, 0, 1920, 1080);
    r = window_menu_pointer_press(&menu, 1500, 900);
    CHECK(r.close && r.command == WINDOW_MENU_NONE);
    // A click on the separator does nothing.
    r = window_menu_pointer_press(&menu, 150, 100 + WINDOW_MENU_PADDING + 6 * item + 3);
    CHECK(!r.close && r.command == WINDOW_MENU_NONE);
}

static void test_keys(void) {
    struct window_menu menu;
    const struct window_menu_window_state s = state();
    window_menu_build(&menu, &s);
    window_menu_place(&menu, 100, 100, 0, 0, 1920, 1080);
    struct window_menu_result r = window_menu_key(&menu, WINDOW_MENU_KEY_DOWN);
    CHECK(menu.panels[WINDOW_MENU_MAIN].highlighted == 0);
    // Up from the first entry wraps to Close, skipping the separator.
    window_menu_key(&menu, WINDOW_MENU_KEY_UP);
    CHECK(menu.panels[WINDOW_MENU_MAIN].highlighted == 7);
    window_menu_key(&menu, WINDOW_MENU_KEY_UP);
    CHECK(menu.panels[WINDOW_MENU_MAIN].highlighted == 5);
    // Right opens More Actions with its first entry highlighted; Escape goes back; Escape again dismisses.
    window_menu_key(&menu, WINDOW_MENU_KEY_RIGHT);
    CHECK(menu.open_submenu == WINDOW_MENU_MORE && menu.focus_panel == WINDOW_MENU_MORE);
    CHECK(menu.panels[WINDOW_MENU_MORE].highlighted == 0);
    window_menu_key(&menu, WINDOW_MENU_KEY_DOWN);
    r = window_menu_key(&menu, WINDOW_MENU_KEY_ACTIVATE);
    CHECK(r.close && r.command == WINDOW_MENU_RESIZE);
    window_menu_build(&menu, &s);
    window_menu_place(&menu, 100, 100, 0, 0, 1920, 1080);
    window_menu_key(&menu, WINDOW_MENU_KEY_END);
    window_menu_key(&menu, WINDOW_MENU_KEY_UP);
    window_menu_key(&menu, WINDOW_MENU_KEY_ACTIVATE);
    CHECK(menu.open_submenu == WINDOW_MENU_MORE);
    r = window_menu_key(&menu, WINDOW_MENU_KEY_ESCAPE);
    CHECK(!r.close && menu.open_submenu == -1);
    r = window_menu_key(&menu, WINDOW_MENU_KEY_ESCAPE);
    CHECK(r.close && r.command == WINDOW_MENU_NONE);
    // Mnemonics: 'x' maximizes, 'c' closes.
    window_menu_build(&menu, &s);
    window_menu_place(&menu, 100, 100, 0, 0, 1920, 1080);
    r = window_menu_mnemonic(&menu, 'X');
    CHECK(r.close && r.command == WINDOW_MENU_MAXIMIZE);
    r = window_menu_mnemonic(&menu, 'q');
    CHECK(!r.close);
}

static void test_render(void) {
    struct window_menu menu;
    const struct window_menu_window_state s = state();
    window_menu_build(&menu, &s);
    CHECK(window_menu_render(&menu, WINDOW_MENU_MAIN, 1) == NULL); // not placed yet
    window_menu_place(&menu, 100, 100, 0, 0, 1920, 1080);
    struct wlr_buffer *buffer = window_menu_render(&menu, WINDOW_MENU_MAIN, 2);
    CHECK(buffer && buffer->width == 2 * WINDOW_MENU_WIDTH);
    if (buffer) wlr_buffer_drop(buffer);
    CHECK(window_menu_render(&menu, WINDOW_MENU_MORE, 1) == NULL); // closed submenu
    CHECK(window_menu_render(&menu, WINDOW_MENU_MAIN, 9) == NULL);
}

int main(void) {
    test_entries();
    test_place();
    test_pointer();
    test_keys();
    test_render();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
