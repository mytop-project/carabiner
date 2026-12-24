#include "window_menu.h"

#include <cairo.h>
#include <ctype.h>
#include <drm_fourcc.h>
#include <pango/pangocairo.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/types/wlr_buffer.h>

// Adds an entry; `label` may carry KDE's '&' before its mnemonic letter ("&&" is a literal '&').
static struct window_menu_entry *add(struct window_menu_panel *panel, const char *label,
        enum window_menu_command command, int argument) {
    if (panel->count == WINDOW_MENU_MAX_ENTRIES) return NULL;
    struct window_menu_entry *entry = &panel->entries[panel->count++];
    memset(entry, 0, sizeof(*entry));
    entry->command = command;
    entry->argument = argument;
    entry->enabled = true;
    entry->submenu = -1;
    size_t out = 0;
    for (const char *p = label; *p && out + 1 < sizeof(entry->label); p++) {
        if (*p == '&' && p[1] == '&') {
            entry->label[out++] = '&';
            p++;
        } else if (*p == '&' && p[1]) {
            if (!entry->mnemonic) entry->mnemonic = (char)tolower((unsigned char)p[1]);
        } else {
            entry->label[out++] = *p;
        }
    }
    entry->label[out] = '\0';
    return entry;
}

// A desktop's name shown as is: each '&' is doubled so it shows as a '&' and makes no mnemonic.
static void literal(const char *text, char *out, size_t size) {
    size_t n = 0;
    for (const char *p = text; *p && n + 2 < size; p++) {
        if (*p == '&') out[n++] = '&';
        out[n++] = *p;
    }
    out[n] = '\0';
}

static void separator(struct window_menu_panel *panel) {
    struct window_menu_entry *entry = add(panel, "", WINDOW_MENU_NONE, 0);
    if (entry) {
        entry->separator = true;
        entry->enabled = false;
    }
}

static struct window_menu_entry *check(struct window_menu_entry *entry, bool checked, bool enabled) {
    if (entry) {
        entry->checkable = true;
        entry->checked = checked;
        entry->enabled = enabled;
    }
    return entry;
}

void window_menu_build(struct window_menu *menu, const struct window_menu_window_state *s) {
    memset(menu, 0, sizeof(*menu));
    menu->open_submenu = -1;
    menu->focus_panel = WINDOW_MENU_MAIN;
    for (int i = 0; i < WINDOW_MENU_PANEL_COUNT; i++) menu->panels[i].highlighted = -1;
    struct window_menu_panel *main = &menu->panels[WINDOW_MENU_MAIN];

    // UserActionsMenu::init and desktopPopupAboutToShow / screenPopupAboutToShow, in KWin's order and words.
    if (s->desktop_count > 1) {
        // initDesktopPopup and desktopPopupAboutToShow (KWin 6.8).
        struct window_menu_entry *entry = add(main, "&Desktops", WINDOW_MENU_NONE, 0);
        if (entry) entry->submenu = WINDOW_MENU_DESKTOPS;
        struct window_menu_panel *desktops = &menu->panels[WINDOW_MENU_DESKTOPS];
        check(add(desktops, "&All Desktops", WINDOW_MENU_ALL_DESKTOPS, 0), s->on_all_desktops, true);
        separator(desktops);
        const int count = s->desktop_count < WINDOW_MENU_MAX_DESKTOPS ? s->desktop_count : WINDOW_MENU_MAX_DESKTOPS;
        for (int i = 0; i < count; i++) {
            char label[WINDOW_MENU_LABEL_MAX];
            literal(s->desktop_names[i], label, sizeof(label));
            const bool listed = (s->on_desktops >> i) & 1u;
            check(add(desktops, label, WINDOW_MENU_TOGGLE_DESKTOP, i), !s->on_all_desktops && listed, true);
        }
        separator(desktops);
        for (int i = 0; i < count; i++) {
            char name[WINDOW_MENU_LABEL_MAX];
            literal(s->desktop_names[i], name, sizeof(name));
            char label[WINDOW_MENU_LABEL_MAX];
            snprintf(label, sizeof(label), "Move to %s", name);
            add(desktops, label, WINDOW_MENU_MOVE_TO_DESKTOP, i);
        }
        separator(desktops);
        struct window_menu_entry *add_new = add(desktops, "Add to &New Desktop", WINDOW_MENU_ADD_TO_NEW_DESKTOP, 0);
        if (add_new) add_new->enabled = s->can_add_desktop;
    }
    if (s->screen_count > 1) {
        struct window_menu_entry *entry = add(main, "Move to &Screen", WINDOW_MENU_NONE, 0);
        if (entry) entry->submenu = WINDOW_MENU_SCREENS;
        struct window_menu_panel *screens = &menu->panels[WINDOW_MENU_SCREENS];
        for (int i = 0; i < s->screen_count && i < WINDOW_MENU_MAX_SCREENS; i++) {
            char label[WINDOW_MENU_LABEL_MAX];
            // KWin: "Screen &%1" with the output's name after it.
            if (i < 9) {
                snprintf(label, sizeof(label), "Screen &%d (%s)", i + 1, s->screen_names[i]);
            } else {
                snprintf(label, sizeof(label), "Screen %d (%s)", i + 1, s->screen_names[i]);
            }
            check(add(screens, label, WINDOW_MENU_MOVE_TO_SCREEN, i), i == s->current_screen, true);
        }
    }
    check(add(main, "Ma&ximize", WINDOW_MENU_MAXIMIZE, 0), s->maximized, s->maximizable);
    struct window_menu_entry *minimize = add(main, "Mi&nimize", WINDOW_MENU_MINIMIZE, 0);
    if (minimize) minimize->enabled = s->minimizable;
    check(add(main, "Keep &Above Others", WINDOW_MENU_KEEP_ABOVE, 0), s->keep_above, true);
    struct window_menu_entry *more = add(main, "&More Actions", WINDOW_MENU_NONE, 0);
    if (more) more->submenu = WINDOW_MENU_MORE;
    separator(main);
    struct window_menu_entry *close = add(main, "&Close", WINDOW_MENU_CLOSE, 0);
    if (close) close->enabled = s->closeable;

    struct window_menu_panel *advanced = &menu->panels[WINDOW_MENU_MORE];
    struct window_menu_entry *entry = add(advanced, "&Move", WINDOW_MENU_MOVE, 0);
    if (entry) entry->enabled = s->movable;
    entry = add(advanced, "&Resize", WINDOW_MENU_RESIZE, 0);
    if (entry) entry->enabled = s->resizable;
    check(add(advanced, "Keep &Below Others", WINDOW_MENU_KEEP_BELOW, 0), s->keep_below, true);
    check(add(advanced, "&Fullscreen", WINDOW_MENU_FULLSCREEN, 0), s->fullscreen, s->fullscreenable);
    check(add(advanced, "&No Titlebar and Frame", WINDOW_MENU_NO_BORDER, 0), s->no_border, s->no_border_supported);
    check(add(advanced, "&Hide from Screenshots and Screen Recordings", WINDOW_MENU_EXCLUDE_FROM_CAPTURE, 0),
        s->exclude_from_capture, s->exclude_from_capture_supported);
    separator(advanced);
    entry = add(advanced, "Configure Special &Window Settings…", WINDOW_MENU_WINDOW_RULES, 0);
    if (entry) entry->enabled = s->rules_supported;
    entry = add(advanced, "Configure S&pecial Application Settings…", WINDOW_MENU_APPLICATION_RULES, 0);
    if (entry) entry->enabled = s->rules_supported;
}

static int panel_height(const struct window_menu_panel *panel) {
    int height = 2 * WINDOW_MENU_PADDING;
    for (size_t i = 0; i < panel->count; i++) {
        height += panel->entries[i].separator ? WINDOW_MENU_SEPARATOR_HEIGHT : WINDOW_MENU_ITEM_HEIGHT;
    }
    return height;
}

static int entry_top(const struct window_menu_panel *panel, size_t index) {
    int y = WINDOW_MENU_PADDING;
    for (size_t i = 0; i < index && i < panel->count; i++) {
        y += panel->entries[i].separator ? WINDOW_MENU_SEPARATOR_HEIGHT : WINDOW_MENU_ITEM_HEIGHT;
    }
    return y;
}

static int clamp(int value, int low, int high) {
    if (high < low) return low;
    return value < low ? low : value > high ? high : value;
}

void window_menu_place(struct window_menu *menu, int anchor_x, int anchor_y, int bx, int by, int bw, int bh) {
    menu->bounds_x = bx;
    menu->bounds_y = by;
    menu->bounds_width = bw;
    menu->bounds_height = bh;
    struct window_menu_panel *main = &menu->panels[WINDOW_MENU_MAIN];
    main->width = WINDOW_MENU_WIDTH;
    main->height = panel_height(main);
    main->x = clamp(anchor_x, bx, bx + bw - main->width);
    main->y = clamp(anchor_y, by, by + bh - main->height);
}

static bool panel_open(const struct window_menu *menu, int id) {
    return id == WINDOW_MENU_MAIN ? menu->panels[id].height > 0 : id == menu->open_submenu;
}

bool window_menu_contains(const struct window_menu *menu, double x, double y) {
    for (int id = 0; id < WINDOW_MENU_PANEL_COUNT; id++) {
        const struct window_menu_panel *p = &menu->panels[id];
        if (panel_open(menu, id) && x >= p->x && x < p->x + p->width && y >= p->y && y < p->y + p->height) {
            return true;
        }
    }
    return false;
}

// The entry under a point: returns the panel id and sets *index, or -1.
static int hit(const struct window_menu *menu, double x, double y, int *index) {
    // The submenu is on top of the main panel where they overlap.
    const int order[WINDOW_MENU_PANEL_COUNT] = {menu->open_submenu, WINDOW_MENU_MAIN, -1, -1};
    for (int k = 0; k < 2; k++) {
        const int id = order[k];
        if (id < 0 || !panel_open(menu, id)) continue;
        const struct window_menu_panel *p = &menu->panels[id];
        if (x < p->x || x >= p->x + p->width || y < p->y || y >= p->y + p->height) continue;
        *index = -1;
        for (size_t i = 0; i < p->count; i++) {
            const int top = p->y + entry_top(p, i);
            const int height = p->entries[i].separator ? WINDOW_MENU_SEPARATOR_HEIGHT : WINDOW_MENU_ITEM_HEIGHT;
            if (y >= top && y < top + height) {
                *index = (int)i;
                break;
            }
        }
        return id;
    }
    return -1;
}

static void open_submenu(struct window_menu *menu, int submenu, size_t parent_index) {
    struct window_menu_panel *main = &menu->panels[WINDOW_MENU_MAIN];
    struct window_menu_panel *panel = &menu->panels[submenu];
    menu->open_submenu = submenu;
    panel->width = WINDOW_MENU_WIDTH;
    panel->height = panel_height(panel);
    panel->highlighted = -1;
    // To the right of the main panel at the entry's height, or to its left when there is no room.
    int x = main->x + main->width - WINDOW_MENU_PADDING;
    if (x + panel->width > menu->bounds_x + menu->bounds_width) x = main->x - panel->width + WINDOW_MENU_PADDING;
    panel->x = clamp(x, menu->bounds_x, menu->bounds_x + menu->bounds_width - panel->width);
    panel->y = clamp(main->y + entry_top(main, parent_index) - WINDOW_MENU_PADDING, menu->bounds_y,
        menu->bounds_y + menu->bounds_height - panel->height);
}

static void close_submenu(struct window_menu *menu) {
    if (menu->open_submenu >= 0) {
        menu->panels[menu->open_submenu].height = 0;
        menu->panels[menu->open_submenu].highlighted = -1;
    }
    menu->open_submenu = -1;
    menu->focus_panel = WINDOW_MENU_MAIN;
}

static struct window_menu_result choose(struct window_menu *menu, int panel_id, int index) {
    struct window_menu_result result = {0};
    struct window_menu_panel *panel = &menu->panels[panel_id];
    if (index < 0 || (size_t)index >= panel->count) return result;
    const struct window_menu_entry *entry = &panel->entries[index];
    if (entry->separator || !entry->enabled) return result;
    if (entry->submenu >= 0) {
        if (menu->open_submenu != entry->submenu) {
            close_submenu(menu);
            open_submenu(menu, entry->submenu, (size_t)index);
        }
        panel->highlighted = index;
        result.redraw = true;
        return result;
    }
    result.close = true;
    result.command = entry->command;
    result.argument = entry->argument;
    return result;
}

struct window_menu_result window_menu_pointer_motion(struct window_menu *menu, double x, double y) {
    struct window_menu_result result = {0};
    int index = -1;
    const int id = hit(menu, x, y, &index);
    if (id < 0) return result;
    struct window_menu_panel *panel = &menu->panels[id];
    const struct window_menu_entry *entry = index >= 0 ? &panel->entries[index] : NULL;
    const int wanted = entry && !entry->separator && entry->enabled ? index : -1;
    if (panel->highlighted != wanted) {
        panel->highlighted = wanted;
        result.redraw = true;
    }
    menu->focus_panel = id;
    if (id == WINDOW_MENU_MAIN && entry) {
        if (entry->submenu >= 0 && entry->enabled) {
            if (menu->open_submenu != entry->submenu) {
                close_submenu(menu);
                open_submenu(menu, entry->submenu, (size_t)index);
                result.redraw = true;
            }
        } else if (!entry->separator && menu->open_submenu >= 0) {
            close_submenu(menu);
            result.redraw = true;
        }
    }
    return result;
}

struct window_menu_result window_menu_pointer_press(struct window_menu *menu, double x, double y) {
    int index = -1;
    const int id = hit(menu, x, y, &index);
    if (id < 0) {
        return (struct window_menu_result){.close = true, .command = WINDOW_MENU_NONE};
    }
    return choose(menu, id, index);
}

static int step(const struct window_menu_panel *panel, int from, int direction) {
    if (panel->count == 0) return -1;
    int index = from;
    for (size_t tries = 0; tries < panel->count; tries++) {
        index = index < 0 ? (direction > 0 ? 0 : (int)panel->count - 1)
            : (index + direction + (int)panel->count) % (int)panel->count;
        const struct window_menu_entry *entry = &panel->entries[index];
        if (!entry->separator && entry->enabled) return index;
    }
    return -1;
}

struct window_menu_result window_menu_key(struct window_menu *menu, enum window_menu_key key) {
    struct window_menu_result result = {.redraw = true};
    struct window_menu_panel *panel = &menu->panels[menu->focus_panel];
    switch (key) {
    case WINDOW_MENU_KEY_DOWN:
        panel->highlighted = step(panel, panel->highlighted, 1);
        break;
    case WINDOW_MENU_KEY_UP:
        panel->highlighted = step(panel, panel->highlighted, -1);
        break;
    case WINDOW_MENU_KEY_HOME:
        panel->highlighted = step(panel, -1, 1);
        break;
    case WINDOW_MENU_KEY_END:
        panel->highlighted = step(panel, -1, -1);
        break;
    case WINDOW_MENU_KEY_RIGHT:
        if (menu->focus_panel == WINDOW_MENU_MAIN && panel->highlighted >= 0
                && panel->entries[panel->highlighted].submenu >= 0) {
            const int submenu = panel->entries[panel->highlighted].submenu;
            close_submenu(menu);
            open_submenu(menu, submenu, (size_t)panel->highlighted);
            menu->focus_panel = submenu;
            menu->panels[submenu].highlighted = step(&menu->panels[submenu], -1, 1);
        }
        break;
    case WINDOW_MENU_KEY_LEFT:
        if (menu->focus_panel != WINDOW_MENU_MAIN) close_submenu(menu);
        break;
    case WINDOW_MENU_KEY_ESCAPE:
        if (menu->focus_panel != WINDOW_MENU_MAIN) {
            close_submenu(menu);
        } else {
            return (struct window_menu_result){.close = true, .command = WINDOW_MENU_NONE};
        }
        break;
    case WINDOW_MENU_KEY_ACTIVATE: {
        const int id = menu->focus_panel, index = panel->highlighted;
        if (index >= 0 && panel->entries[index].submenu >= 0) {
            return window_menu_key(menu, WINDOW_MENU_KEY_RIGHT);
        }
        result = choose(menu, id, index);
        result.redraw = true;
        return result;
    }
    }
    return result;
}

struct window_menu_result window_menu_mnemonic(struct window_menu *menu, char letter) {
    struct window_menu_panel *panel = &menu->panels[menu->focus_panel];
    letter = (char)tolower((unsigned char)letter);
    for (size_t i = 0; letter && i < panel->count; i++) {
        const struct window_menu_entry *entry = &panel->entries[i];
        if (entry->mnemonic == letter && entry->enabled && !entry->separator) {
            panel->highlighted = (int)i;
            return window_menu_key(menu, WINDOW_MENU_KEY_ACTIVATE);
        }
    }
    return (struct window_menu_result){0};
}

struct menu_image {
    struct wlr_buffer buffer;
    cairo_surface_t *surface;
};

static void image_destroy(struct wlr_buffer *buffer) {
    struct menu_image *image = (struct menu_image *)buffer;
    cairo_surface_destroy(image->surface);
    free(image);
}

static bool image_access(struct wlr_buffer *buffer, uint32_t flags, void **data, uint32_t *format, size_t *stride) {
    struct menu_image *image = (struct menu_image *)buffer;
    if (flags & WLR_BUFFER_DATA_PTR_ACCESS_WRITE) return false;
    *data = cairo_image_surface_get_data(image->surface);
    *format = DRM_FORMAT_ARGB8888;
    *stride = cairo_image_surface_get_stride(image->surface);
    return true;
}

static void image_end_access(struct wlr_buffer *buffer) {
    (void)buffer;
}

static const struct wlr_buffer_impl image_impl = {
    .destroy = image_destroy,
    .begin_data_ptr_access = image_access,
    .end_data_ptr_access = image_end_access,
};

// Breeze's light colours (KDE's default colour scheme): window background, text, highlight.
static void rgb(cairo_t *cr, unsigned value) {
    cairo_set_source_rgb(cr, ((value >> 16) & 0xff) / 255.0, ((value >> 8) & 0xff) / 255.0, (value & 0xff) / 255.0);
}

struct wlr_buffer *window_menu_render(const struct window_menu *menu, enum window_menu_panel_id id, double scale) {
    if ((int)id < 0 || id >= WINDOW_MENU_PANEL_COUNT || !panel_open(menu, id) || scale < 1 || scale > 4) return NULL;
    const struct window_menu_panel *panel = &menu->panels[id];
    const int width = panel->width, height = panel->height;
    if (width <= 0 || height <= 0) return NULL;
    const int pw = (int)(width * scale + 0.5), ph = (int)(height * scale + 0.5);
    struct menu_image *image = calloc(1, sizeof(*image));
    if (!image) return NULL;
    image->surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    if (cairo_surface_status(image->surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(image->surface);
        free(image);
        return NULL;
    }
    cairo_t *cr = cairo_create(image->surface);
    cairo_scale(cr, scale, scale);
    rgb(cr, 0xffffff);
    cairo_paint(cr);
    cairo_set_line_width(cr, 1);
    cairo_rectangle(cr, 0.5, 0.5, width - 1, height - 1);
    rgb(cr, 0xbcbebf);
    cairo_stroke(cr);

    PangoLayout *layout = pango_cairo_create_layout(cr);
    PangoFontDescription *font = pango_font_description_from_string("Noto Sans 10");
    pango_layout_set_font_description(layout, font);
    pango_font_description_free(font);
    pango_layout_set_single_paragraph_mode(layout, TRUE);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    const int text_x = 34, text_width = width - text_x - 28;
    pango_layout_set_width(layout, text_width * PANGO_SCALE);

    for (size_t i = 0; i < panel->count; i++) {
        const struct window_menu_entry *entry = &panel->entries[i];
        const int top = entry_top(panel, i);
        if (entry->separator) {
            rgb(cr, 0xdcdddf);
            cairo_rectangle(cr, 8, top + WINDOW_MENU_SEPARATOR_HEIGHT / 2, width - 16, 1);
            cairo_fill(cr);
            continue;
        }
        const bool highlighted = (int)i == panel->highlighted;
        if (highlighted) {
            rgb(cr, 0x3daee9);
            cairo_rectangle(cr, 3, top, width - 6, WINDOW_MENU_ITEM_HEIGHT);
            cairo_fill(cr);
        }
        const unsigned text_colour = !entry->enabled ? 0xa0a2a3 : highlighted ? 0xffffff : 0x232629;
        if (entry->checkable) {
            // A check box, ticked when the setting is on.
            rgb(cr, text_colour);
            cairo_rectangle(cr, 10.5, top + 8.5, 13, 13);
            cairo_stroke(cr);
            if (entry->checked) {
                cairo_move_to(cr, 13, top + 15);
                cairo_line_to(cr, 16, top + 18);
                cairo_line_to(cr, 21, top + 11);
                cairo_set_line_width(cr, 2);
                cairo_stroke(cr);
                cairo_set_line_width(cr, 1);
            }
        }
        rgb(cr, text_colour);
        pango_layout_set_text(layout, entry->label, -1);
        int lw = 0, lh = 0;
        pango_layout_get_pixel_size(layout, &lw, &lh);
        cairo_move_to(cr, text_x, top + (WINDOW_MENU_ITEM_HEIGHT - lh) / 2.0);
        pango_cairo_show_layout(cr, layout);
        if (entry->submenu >= 0) {
            // The arrow that says a submenu opens here.
            cairo_move_to(cr, width - 18, top + 10);
            cairo_line_to(cr, width - 13, top + 15);
            cairo_line_to(cr, width - 18, top + 20);
            cairo_stroke(cr);
        }
    }
    g_object_unref(layout);
    cairo_destroy(cr);
    cairo_surface_flush(image->surface);
    wlr_buffer_init(&image->buffer, &image_impl, pw, ph);
    return &image->buffer;
}
