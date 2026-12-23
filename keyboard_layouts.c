#include "keyboard_layouts.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "kconfig_file.h"

#define MAX_REMEMBERED 256
#define MAX_DESKTOPS 64
#define SETTINGS_FILE_MAX (256 * 1024)

struct remembered {
    const void *window;
    char app_id[128];
    uint32_t layout;
};

struct keyboard_layouts {
    struct keyboard_layouts_events events;
    int default_rate, default_delay;
    struct xkb_context *context;
    struct xkb_keymap *keymap;
    char *keymap_text; // to tell a real keymap change from a reload of the same settings
    struct keyboard_settings settings;
    char short_names[KEYBOARD_LAYOUTS_MAX][64];
    char display_names[KEYBOARD_LAYOUTS_MAX][64];
    uint32_t count, current, locked;
    bool have_last_used;
    uint32_t last_used;
    // The window, application and workspace that have keyboard focus now, for the switching policies.
    const void *active_window;
    char active_app[128];
    int active_workspace;
    bool have_workspace;
    struct remembered windows[MAX_REMEMBERED];
    size_t window_count;
    bool desktop_set[MAX_DESKTOPS];
    uint32_t desktop_layout[MAX_DESKTOPS];
};

// KConfig's readEntry<bool>: true, on, yes and 1 are true, any case.
static bool kconfig_bool(const char *value, bool fallback) {
    if (!value || !*value) return fallback;
    return !strcasecmp(value, "true") || !strcasecmp(value, "on") || !strcasecmp(value, "yes")
        || !strcmp(value, "1");
}

static bool read_value(const char *text, const char *group, const char *key, char *out, size_t size) {
    out[0] = '\0';
    return text && kconfig_text_value(text, group, key, out, size);
}

static bool read_int(const char *text, const char *group, const char *key, double *out) {
    char value[64];
    if (!read_value(text, group, key, value, sizeof(value)) || !*value) return false;
    char *end;
    errno = 0;
    const double number = strtod(value, &end);
    if (errno || end == value || *end != '\0' || !isfinite(number)) return false;
    *out = number;
    return true;
}

void keyboard_settings_read(struct keyboard_settings *settings, const char *kxkbrc, const char *kcminputrc,
        int default_rate, int default_delay) {
    memset(settings, 0, sizeof(*settings));
    char value[64];
    if (!read_value(kxkbrc, "Layout", "Model", settings->model, sizeof(settings->model)) || !*settings->model) {
        snprintf(settings->model, sizeof(settings->model), "%s", "pc104");
    }
    read_value(kxkbrc, "Layout", "LayoutList", settings->layout, sizeof(settings->layout));
    read_value(kxkbrc, "Layout", "VariantList", settings->variant, sizeof(settings->variant));
    read_value(kxkbrc, "Layout", "Options", settings->options, sizeof(settings->options));
    read_value(kxkbrc, "Layout", "ResetOldOptions", value, sizeof(value));
    settings->use_options = kconfig_bool(value, false);
    read_value(kxkbrc, "Layout", "DisplayNames", settings->display_names, sizeof(settings->display_names));
    settings->mode = KEYBOARD_SWITCH_GLOBAL;
    if (read_value(kxkbrc, "Layout", "SwitchMode", value, sizeof(value))) {
        if (!strcasecmp(value, "Desktop")) settings->mode = KEYBOARD_SWITCH_DESKTOP;
        else if (!strcasecmp(value, "Window")) settings->mode = KEYBOARD_SWITCH_WINDOW;
        else if (!strcasecmp(value, "WinClass")) settings->mode = KEYBOARD_SWITCH_WINCLASS;
    }

    double number;
    int delay = default_delay, rate = default_rate;
    if (read_int(kcminputrc, "Keyboard", "RepeatDelay", &number) && number >= 0 && number <= 60000) {
        delay = (int)number;
    }
    if (read_int(kcminputrc, "Keyboard", "RepeatRate", &number) && number >= 0 && number <= 1000) {
        rate = (int)number + (number > (int)number ? 1 : 0); // std::ceil
    }
    // KeyRepeat "repeat" repeats; "accent" (press and hold for accents) and "nothing" do not.
    if (read_value(kcminputrc, "Keyboard", "KeyRepeat", value, sizeof(value)) && *value && strcmp(value, "repeat")) {
        rate = 0;
        delay = 0;
    }
    settings->repeat_rate = rate < 0 ? 0 : rate;
    settings->repeat_delay = delay < 0 ? 0 : delay;
    settings->numlock = 2;
    if (read_int(kcminputrc, "Keyboard", "NumLock", &number) && (number == 0 || number == 1)) {
        settings->numlock = (int)number;
    }
}

static bool empty(const char *value) {
    return !value || !*value;
}

void keyboard_settings_rule_names(const struct keyboard_settings *settings, struct xkb_rule_names *names) {
    memset(names, 0, sizeof(*names));
    names->model = settings->model;
    names->layout = settings->layout;
    names->variant = settings->variant;
    names->options = settings->use_options ? settings->options : NULL;
    if (empty(names->rules)) names->rules = getenv("XKB_DEFAULT_RULES");
    if (empty(names->model)) names->model = getenv("XKB_DEFAULT_MODEL");
    if (empty(names->layout)) {
        names->layout = getenv("XKB_DEFAULT_LAYOUT");
        names->variant = getenv("XKB_DEFAULT_VARIANT");
    }
    if (!names->options) names->options = getenv("XKB_DEFAULT_OPTIONS");
}

// Splits a KConfig list into fixed slots; returns how many entries it had.
static size_t split_list(const char *list, char out[][64], size_t max) {
    memset(out, 0, max * sizeof(out[0])); // whole slots: lists are compared with memcmp
    if (empty(list)) return 0;
    size_t count = 0;
    const char *start = list;
    for (;;) {
        const char *comma = strchr(start, ',');
        const size_t length = comma ? (size_t)(comma - start) : strlen(start);
        if (count < max) {
            const size_t kept = length < 63 ? length : 63;
            memcpy(out[count], start, kept);
            out[count][kept] = '\0';
        }
        count++;
        if (!comma) break;
        start = comma + 1;
    }
    return count;
}

static char *read_settings_file(const char *name) {
    char path[4096];
    if (!kconfig_config_path(name, path, sizeof(path))) return NULL;
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct stat st;
    char *text = NULL;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size < SETTINGS_FILE_MAX) {
        text = malloc((size_t)st.st_size + 1);
        size_t used = 0;
        while (text && used < (size_t)st.st_size) {
            const ssize_t got = read(fd, text + used, (size_t)st.st_size - used);
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) break;
            used += (size_t)got;
        }
        if (text) text[used] = '\0';
    }
    close(fd);
    return text;
}

static struct xkb_keymap *compile(struct keyboard_layouts *layouts, const struct keyboard_settings *settings,
        char short_names[][64]) {
    struct xkb_rule_names names;
    keyboard_settings_rule_names(settings, &names);
    struct xkb_keymap *keymap = xkb_keymap_new_from_names(layouts->context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (!keymap) {
        // Xkb::loadDefaultKeymap: the environment alone.
        memset(&names, 0, sizeof(names));
        names.rules = getenv("XKB_DEFAULT_RULES");
        names.model = getenv("XKB_DEFAULT_MODEL");
        names.layout = getenv("XKB_DEFAULT_LAYOUT");
        names.variant = getenv("XKB_DEFAULT_VARIANT");
        names.options = getenv("XKB_DEFAULT_OPTIONS");
        keymap = xkb_keymap_new_from_names(layouts->context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    }
    if (!keymap) {
        // So the keyboard stays usable, as the compositor did before.
        const struct xkb_rule_names us = {.rules = "evdev", .model = "pc105", .layout = "us", .variant = "",
            .options = ""};
        names = us;
        keymap = xkb_keymap_new_from_names(layouts->context, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    }
    split_list(names.layout ? names.layout : "", short_names, KEYBOARD_LAYOUTS_MAX);
    return keymap;
}

static uint32_t mod_bit(struct xkb_keymap *keymap, const char *name) {
    if (!keymap) return 0;
    const xkb_mod_index_t index = xkb_keymap_mod_get_index(keymap, name);
    return index == XKB_MOD_INVALID || index >= 32 ? 0 : 1u << index;
}

static void clear_policy_cache(struct keyboard_layouts *layouts) {
    layouts->window_count = 0;
    memset(layouts->desktop_set, 0, sizeof(layouts->desktop_set));
}

static unsigned apply_settings(struct keyboard_layouts *layouts, const struct keyboard_settings *settings,
        bool startup) {
    unsigned changed = 0;
    char short_names[KEYBOARD_LAYOUTS_MAX][64];
    struct xkb_keymap *keymap = compile(layouts, settings, short_names);
    const bool compiled = keymap != NULL;
    char *text = keymap ? xkb_keymap_get_as_string(keymap, XKB_KEYMAP_FORMAT_TEXT_V1) : NULL;
    const bool new_keymap = keymap && (!layouts->keymap_text || !text || strcmp(text, layouts->keymap_text));
    if (new_keymap) {
        // Xkb::updateKeymap keeps Caps Lock and Num Lock across a reload and, at login, applies NumLock.
        uint32_t locked = 0;
        if (startup) {
            if (settings->numlock == 0) locked |= mod_bit(keymap, XKB_MOD_NAME_NUM);
        } else {
            if (layouts->locked & mod_bit(layouts->keymap, XKB_MOD_NAME_NUM)) locked |= mod_bit(keymap, XKB_MOD_NAME_NUM);
            if (layouts->locked & mod_bit(layouts->keymap, XKB_MOD_NAME_CAPS)) {
                locked |= mod_bit(keymap, XKB_MOD_NAME_CAPS);
            }
        }
        if (layouts->keymap) xkb_keymap_unref(layouts->keymap);
        free(layouts->keymap_text);
        layouts->keymap = keymap;
        layouts->keymap_text = text;
        layouts->locked = locked;
        const xkb_layout_index_t count = xkb_keymap_num_layouts(keymap);
        layouts->count = count > KEYBOARD_LAYOUTS_MAX ? KEYBOARD_LAYOUTS_MAX : count;
        layouts->current = 0;
        changed |= KEYBOARD_RELOAD_KEYMAP | KEYBOARD_RELOAD_LIST;
    } else {
        if (keymap) xkb_keymap_unref(keymap);
        free(text);
    }
    if (settings->repeat_rate != layouts->settings.repeat_rate
            || settings->repeat_delay != layouts->settings.repeat_delay || startup) {
        changed |= KEYBOARD_RELOAD_REPEAT;
    }
    char display_names[KEYBOARD_LAYOUTS_MAX][64];
    split_list(settings->display_names, display_names, KEYBOARD_LAYOUTS_MAX);
    if (memcmp(display_names, layouts->display_names, sizeof(display_names))
            || memcmp(short_names, layouts->short_names, sizeof(short_names))) {
        changed |= KEYBOARD_RELOAD_LIST;
    }
    if (compiled) {
        memcpy(layouts->short_names, short_names, sizeof(short_names));
    }
    memcpy(layouts->display_names, display_names, sizeof(display_names));
    if (settings->mode != layouts->settings.mode) clear_policy_cache(layouts);
    layouts->settings = *settings;
    // KeyboardLayout::resetLayout: layoutsReconfigured clears what the policies remembered.
    if (changed & KEYBOARD_RELOAD_LIST) clear_policy_cache(layouts);
    return changed;
}

struct keyboard_layouts *keyboard_layouts_create_from_text(const struct keyboard_layouts_events *events,
        int default_rate, int default_delay, const char *kxkbrc, const char *kcminputrc) {
    struct keyboard_layouts *layouts = calloc(1, sizeof(*layouts));
    if (!layouts) return NULL;
    if (events) layouts->events = *events;
    layouts->default_rate = default_rate;
    layouts->default_delay = default_delay;
    layouts->context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!layouts->context) {
        free(layouts);
        return NULL;
    }
    struct keyboard_settings settings;
    keyboard_settings_read(&settings, kxkbrc, kcminputrc, default_rate, default_delay);
    apply_settings(layouts, &settings, true);
    return layouts;
}

struct keyboard_layouts *keyboard_layouts_create(const struct keyboard_layouts_events *events,
        int default_rate, int default_delay) {
    char *kxkbrc = read_settings_file("kxkbrc");
    char *kcminputrc = read_settings_file("kcminputrc");
    struct keyboard_layouts *layouts = keyboard_layouts_create_from_text(events, default_rate, default_delay,
        kxkbrc, kcminputrc);
    free(kxkbrc);
    free(kcminputrc);
    return layouts;
}

void keyboard_layouts_destroy(struct keyboard_layouts *layouts) {
    if (!layouts) return;
    if (layouts->keymap) xkb_keymap_unref(layouts->keymap);
    free(layouts->keymap_text);
    xkb_context_unref(layouts->context);
    free(layouts);
}

unsigned keyboard_layouts_reload_text(struct keyboard_layouts *layouts, const char *kxkbrc,
        const char *kcminputrc) {
    if (!layouts) return 0;
    struct keyboard_settings settings;
    keyboard_settings_read(&settings, kxkbrc, kcminputrc, layouts->default_rate, layouts->default_delay);
    return apply_settings(layouts, &settings, false);
}

unsigned keyboard_layouts_reload(struct keyboard_layouts *layouts) {
    if (!layouts) return 0;
    char *kxkbrc = read_settings_file("kxkbrc");
    char *kcminputrc = read_settings_file("kcminputrc");
    const unsigned changed = keyboard_layouts_reload_text(layouts, kxkbrc, kcminputrc);
    free(kxkbrc);
    free(kcminputrc);
    return changed;
}

struct xkb_keymap *keyboard_layouts_keymap(const struct keyboard_layouts *layouts) {
    return layouts ? layouts->keymap : NULL;
}

const struct keyboard_settings *keyboard_layouts_settings(const struct keyboard_layouts *layouts) {
    return layouts ? &layouts->settings : NULL;
}

uint32_t keyboard_layouts_count(const struct keyboard_layouts *layouts) {
    return layouts ? layouts->count : 0;
}

uint32_t keyboard_layouts_current(const struct keyboard_layouts *layouts) {
    return layouts ? layouts->current : 0;
}

uint32_t keyboard_layouts_locked(const struct keyboard_layouts *layouts) {
    return layouts ? layouts->locked : 0;
}

void keyboard_layouts_names(const struct keyboard_layouts *layouts, uint32_t index, const char **short_name,
        const char **display_name, const char **long_name) {
    *short_name = *display_name = *long_name = "";
    if (!layouts || index >= layouts->count) return;
    *short_name = layouts->short_names[index];
    *display_name = layouts->display_names[index];
    const char *name = layouts->keymap ? xkb_keymap_layout_get_name(layouts->keymap, index) : NULL;
    if (name) *long_name = name;
}

static struct remembered *find_window(struct keyboard_layouts *layouts, const void *window) {
    for (size_t i = 0; window && i < layouts->window_count; i++) {
        if (layouts->windows[i].window == window) return &layouts->windows[i];
    }
    return NULL;
}

// Policy::layoutChanged: what the active window, application or desktop uses now.
static void remember(struct keyboard_layouts *layouts, uint32_t index) {
    switch (layouts->settings.mode) {
    case KEYBOARD_SWITCH_GLOBAL:
        return;
    case KEYBOARD_SWITCH_DESKTOP:
        if (layouts->have_workspace && layouts->active_workspace >= 0 && layouts->active_workspace < MAX_DESKTOPS) {
            layouts->desktop_set[layouts->active_workspace] = true;
            layouts->desktop_layout[layouts->active_workspace] = index;
        }
        return;
    case KEYBOARD_SWITCH_WINDOW:
    case KEYBOARD_SWITCH_WINCLASS:
        break;
    }
    if (!layouts->active_window) return;
    struct remembered *entry = find_window(layouts, layouts->active_window);
    if (!entry) {
        if (layouts->window_count == MAX_REMEMBERED) {
            memmove(&layouts->windows[0], &layouts->windows[1], (MAX_REMEMBERED - 1) * sizeof(layouts->windows[0]));
            layouts->window_count--;
        }
        entry = &layouts->windows[layouts->window_count++];
        entry->window = layouts->active_window;
        snprintf(entry->app_id, sizeof(entry->app_id), "%s", layouts->active_app);
    }
    entry->layout = index;
}

// KeyboardLayout::checkLayoutChange after a switch the person made.
static bool switched(struct keyboard_layouts *layouts, uint32_t previous) {
    if (layouts->current == previous) return false;
    layouts->have_last_used = true;
    layouts->last_used = previous;
    remember(layouts, layouts->current);
    if (layouts->events.layout_changed) layouts->events.layout_changed(layouts->events.data, layouts->current, true);
    return true;
}

bool keyboard_layouts_set(struct keyboard_layouts *layouts, uint32_t index) {
    if (!layouts || index >= layouts->count) return false;
    const uint32_t previous = layouts->current;
    layouts->current = index;
    switched(layouts, previous);
    return true;
}

bool keyboard_layouts_switch_next(struct keyboard_layouts *layouts) {
    if (!layouts || layouts->count < 2) return false;
    return keyboard_layouts_set(layouts, (layouts->current + 1) % layouts->count);
}

bool keyboard_layouts_switch_previous(struct keyboard_layouts *layouts) {
    if (!layouts || layouts->count < 2) return false;
    return keyboard_layouts_set(layouts, layouts->current == 0 ? layouts->count - 1 : layouts->current - 1);
}

bool keyboard_layouts_switch_last_used(struct keyboard_layouts *layouts) {
    if (!layouts || layouts->count < 2) return false;
    if (!layouts->have_last_used || layouts->last_used >= layouts->count) {
        return keyboard_layouts_switch_previous(layouts);
    }
    return keyboard_layouts_set(layouts, layouts->last_used);
}

bool keyboard_layouts_keyboard_state(struct keyboard_layouts *layouts, uint32_t locked, uint32_t group) {
    if (!layouts) return false;
    bool changed = false;
    if (locked != layouts->locked) {
        layouts->locked = locked;
        changed = true;
    }
    if (group != layouts->current && group < layouts->count) {
        const uint32_t previous = layouts->current;
        layouts->current = group;
        switched(layouts, previous);
    }
    return changed;
}

// Policy::setLayout: a policy restores a layout without the on-screen notice.
static void restore(struct keyboard_layouts *layouts, uint32_t index) {
    if (index >= layouts->count || index == layouts->current) return;
    layouts->current = index;
    remember(layouts, index);
    if (layouts->events.layout_changed) layouts->events.layout_changed(layouts->events.data, index, false);
}

void keyboard_layouts_focus(struct keyboard_layouts *layouts, const void *window, const char *app_id,
        int workspace) {
    if (!layouts) return;
    const bool workspace_changed = !layouts->have_workspace || workspace != layouts->active_workspace;
    const bool window_changed = window != layouts->active_window;
    layouts->active_window = window;
    snprintf(layouts->active_app, sizeof(layouts->active_app), "%s", app_id ? app_id : "");
    layouts->active_workspace = workspace;
    layouts->have_workspace = true;
    switch (layouts->settings.mode) {
    case KEYBOARD_SWITCH_GLOBAL:
        return;
    case KEYBOARD_SWITCH_DESKTOP:
        // VirtualDesktopPolicy::desktopChanged: the desktop's layout, or the first one.
        if (workspace_changed) {
            const bool known = workspace >= 0 && workspace < MAX_DESKTOPS && layouts->desktop_set[workspace];
            restore(layouts, known ? layouts->desktop_layout[workspace] : 0);
        }
        return;
    case KEYBOARD_SWITCH_WINDOW: {
        // WindowPolicy: windowActivated restores the window's layout, or the first one.
        if (!window || !window_changed) return;
        const struct remembered *entry = find_window(layouts, window);
        restore(layouts, entry ? entry->layout : 0);
        return;
    }
    case KEYBOARD_SWITCH_WINCLASS: {
        // ApplicationPolicy::windowActivated: the window's layout, else another window of the same
        // application's, else the first one.
        if (!window || !window_changed) return;
        const struct remembered *entry = find_window(layouts, window);
        if (entry) {
            restore(layouts, entry->layout);
            return;
        }
        for (size_t i = 0; *layouts->active_app && i < layouts->window_count; i++) {
            if (!strcmp(layouts->windows[i].app_id, layouts->active_app)) {
                const uint32_t layout = layouts->windows[i].layout;
                restore(layouts, layout);
                remember(layouts, layout);
                return;
            }
        }
        restore(layouts, 0);
        if (layouts->current) remember(layouts, layouts->current);
        return;
    }
    }
}

void keyboard_layouts_window_gone(struct keyboard_layouts *layouts, const void *window) {
    if (!layouts || !window) return;
    for (size_t i = 0; i < layouts->window_count; i++) {
        if (layouts->windows[i].window == window) {
            memmove(&layouts->windows[i], &layouts->windows[i + 1],
                (layouts->window_count - i - 1) * sizeof(layouts->windows[0]));
            layouts->window_count--;
            break;
        }
    }
    if (layouts->active_window == window) layouts->active_window = NULL;
}
