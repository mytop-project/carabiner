#include "cursor_theme.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kconfig_file.h"

bool cursor_theme_name_valid(const char *name) {
    if (!name || !name[0]) return false;
    const size_t length = strlen(name);
    if (length >= sizeof(((struct cursor_theme_choice *)0)->name)) return false;
    if (!strcmp(name, ".") || !strcmp(name, "..")) return false;
    if (name[0] == ' ' || name[length - 1] == ' ') return false;
    for (const char *c = name; *c; c++) {
        if (*c == '/' || *c == '\\' || (unsigned char)*c < 0x20 || (unsigned char)*c > 0x7e) return false;
    }
    return true;
}

static bool parse_size(const char *text, int *out) {
    if (!text || !text[0]) return false;
    errno = 0;
    char *end = NULL;
    const long value = strtol(text, &end, 10);
    if (errno || !end || *end || value < CURSOR_THEME_MIN_SIZE || value > CURSOR_THEME_MAX_SIZE) return false;
    *out = (int)value;
    return true;
}

static void set_defaults(struct cursor_theme_choice *out) {
    snprintf(out->name, sizeof(out->name), "%s", CURSOR_THEME_DEFAULT_NAME);
    out->size = CURSOR_THEME_DEFAULT_SIZE;
}

void cursor_theme_from_kcminputrc(const char *kcminputrc_text, struct cursor_theme_choice *out) {
    set_defaults(out);
    if (!kcminputrc_text) return;
    char value[160];
    if (kconfig_text_value(kcminputrc_text, "Mouse", "cursorTheme", value, sizeof(value))
            && cursor_theme_name_valid(value)) {
        memcpy(out->name, value, strlen(value) + 1);   // a valid name is shorter than out->name
    }
    int size = 0;
    if (kconfig_text_value(kcminputrc_text, "Mouse", "cursorSize", value, sizeof(value)) && parse_size(value, &size)) {
        out->size = size;
    }
}

void cursor_theme_initial(const char *env_theme, const char *env_size, const char *kcminputrc_text,
        struct cursor_theme_choice *out) {
    int size = 0;
    if (cursor_theme_name_valid(env_theme) && parse_size(env_size, &size)) {
        memcpy(out->name, env_theme, strlen(env_theme) + 1);   // a valid name is shorter than out->name
        out->size = size;
        return;
    }
    cursor_theme_from_kcminputrc(kcminputrc_text, out);
}

bool cursor_theme_choice_equal(const struct cursor_theme_choice *a, const struct cursor_theme_choice *b) {
    return a->size == b->size && !strcmp(a->name, b->name);
}
