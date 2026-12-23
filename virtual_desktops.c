#include "virtual_desktops.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <unistd.h>

#include "kconfig_file.h"

#define MAX_LISTENERS 4

struct desktop {
    char id[VIRTUAL_DESKTOP_ID_SIZE];
    char name[VIRTUAL_DESKTOP_NAME_SIZE];
};

struct virtual_desktops {
    struct desktop desktops[VIRTUAL_DESKTOPS_MAX];
    unsigned count, current, rows;
    bool wrapping;
    char *config_path;
    struct virtual_desktops_listener listeners[MAX_LISTENERS];
    size_t listener_count;
};

#define NOTIFY(desktops, event, ...) \
    do { \
        for (size_t i_ = 0; i_ < (desktops)->listener_count; i_++) { \
            const struct virtual_desktops_listener *l_ = &(desktops)->listeners[i_]; \
            if (l_->event) l_->event(l_->data, ##__VA_ARGS__); \
        } \
    } while (0)

// KWin's i18n("Desktop %1", n). Lavender's compositor has no translations, so an untranslated
// default is what both sides compare against when deciding whether a name is custom.
static void default_name(unsigned number, char *out, size_t size) {
    snprintf(out, size, "Desktop %u", number);
}

// QUuid::createUuid().toString(QUuid::WithoutBraces): a random (version 4) UUID, lower case.
static void generate_id(char out[VIRTUAL_DESKTOP_ID_SIZE]) {
    uint8_t bytes[16] = {0};
    if (getrandom(bytes, sizeof(bytes), 0) != (ssize_t)sizeof(bytes)) {
        // Never expected; ids only need to differ from each other.
        static uint32_t counter;
        uint32_t seed = (uint32_t)getpid() ^ ++counter ^ (uint32_t)(uintptr_t)out;
        for (size_t i = 0; i < sizeof(bytes); i++) {
            seed = seed * 1103515245u + 12345u;
            bytes[i] = (uint8_t)(seed >> 16);
        }
    }
    bytes[6] = (uint8_t)((bytes[6] & 0x0f) | 0x40);
    bytes[8] = (uint8_t)((bytes[8] & 0x3f) | 0x80);
    snprintf(out, VIRTUAL_DESKTOP_ID_SIZE,
        "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7],
        bytes[8], bytes[9], bytes[10], bytes[11], bytes[12], bytes[13], bytes[14], bytes[15]);
}

// A value that fits on one kwinrc line; anything else is not stored.
static bool usable_text(const char *text) {
    return text && !strchr(text, '\n') && !strchr(text, '\r');
}

static void set_name(struct desktop *desktop, unsigned number, const char *name) {
    if (!usable_text(name) || !name[0] || strlen(name) >= sizeof(desktop->name)) {
        default_name(number, desktop->name, sizeof(desktop->name));
    } else {
        memcpy(desktop->name, name, strlen(name) + 1);
    }
}

// KWin's updateLayout(): rows never exceed the count.
static void clamp_rows(struct virtual_desktops *desktops) {
    if (desktops->rows > desktops->count) desktops->rows = desktops->count;
    if (desktops->rows == 0) desktops->rows = 1;
}

static char *with_number(char *text, const char *key, unsigned value) {
    if (!text) return NULL;
    char number[16];
    snprintf(number, sizeof(number), "%u", value);
    char *next = kconfig_text_with_value(text, "Desktops", key, number);
    free(text);
    return next;
}

static char *with_text(char *text, const char *key, const char *value) {
    if (!text) return NULL;
    char *next = kconfig_text_with_value(text, "Desktops", key, value);
    free(text);
    return next;
}

static char *without(char *text, const char *key) {
    if (!text) return NULL;
    char *next = kconfig_text_without_value(text, "Desktops", key);
    free(text);
    return next;
}

// KWin's save(): Number, Id_N and Rows always; Name_N only for a name that is not the default;
// entries past the count are taken out. One write of the file.
static void save(struct virtual_desktops *desktops) {
    if (!desktops->config_path) return;
    char *text = kconfig_file_read(desktops->config_path);
    if (!text) text = strdup("");
    char key[32], value[VIRTUAL_DESKTOP_NAME_SIZE];
    for (unsigned n = desktops->count + 1; n <= VIRTUAL_DESKTOPS_MAX && text; n++) {
        snprintf(key, sizeof(key), "Id_%u", n);
        const bool had_id = kconfig_text_value(text, "Desktops", key, value, sizeof(value));
        text = without(text, key);
        snprintf(key, sizeof(key), "Name_%u", n);
        text = without(text, key);
        if (!had_id) break;
    }
    text = with_number(text, "Number", desktops->count);
    for (unsigned i = 0; i < desktops->count && text; i++) {
        const unsigned number = i + 1;
        char fallback[VIRTUAL_DESKTOP_NAME_SIZE];
        default_name(number, fallback, sizeof(fallback));
        snprintf(key, sizeof(key), "Name_%u", number);
        if (strcmp(desktops->desktops[i].name, fallback) != 0) {
            text = with_text(text, key, desktops->desktops[i].name);
        } else {
            text = without(text, key);
        }
        snprintf(key, sizeof(key), "Id_%u", number);
        text = with_text(text, key, desktops->desktops[i].id);
    }
    text = with_number(text, "Rows", desktops->rows);
    if (text) kconfig_file_write(desktops->config_path, text);
    free(text);
}

static bool read_bool(const char *text, const char *group, const char *key, bool fallback) {
    char value[16];
    if (!text || !kconfig_text_value(text, group, key, value, sizeof(value))) return fallback;
    return !strcmp(value, "true") || !strcmp(value, "1") || !strcmp(value, "on") || !strcmp(value, "yes");
}

// KWin's load(): Number (default 1, clamped to 1..25), Name_N (default "Desktop N"), Id_N (a new
// id when missing; a repeated id would make two desktops one, so it gets a new one too), Rows
// (default 2, clamped to 1..count). RollOverDesktops comes from [Windows] (kwin.kcfg default false).
static void load(struct virtual_desktops *desktops) {
    char *text = desktops->config_path ? kconfig_file_read(desktops->config_path) : NULL;
    char value[VIRTUAL_DESKTOP_NAME_SIZE], key[32];
    long number = 1;
    if (text && kconfig_text_value(text, "Desktops", "Number", value, sizeof(value))) {
        char *end = NULL;
        number = strtol(value, &end, 10);
        if (end == value) number = 1;
    }
    if (number < 1) number = 1;
    if (number > VIRTUAL_DESKTOPS_MAX) number = VIRTUAL_DESKTOPS_MAX;
    desktops->count = (unsigned)number;
    for (unsigned i = 0; i < desktops->count; i++) {
        struct desktop *desktop = &desktops->desktops[i];
        snprintf(key, sizeof(key), "Name_%u", i + 1);
        set_name(desktop, i + 1, text && kconfig_text_value(text, "Desktops", key, value, sizeof(value)) ? value : NULL);
        snprintf(key, sizeof(key), "Id_%u", i + 1);
        bool have_id = text && kconfig_text_value(text, "Desktops", key, value, sizeof(value)) && value[0]
            && strlen(value) < sizeof(desktop->id) && usable_text(value);
        for (unsigned j = 0; have_id && j < i; j++) {
            if (!strcmp(desktops->desktops[j].id, value)) have_id = false;
        }
        if (have_id) {
            memcpy(desktop->id, value, strlen(value) + 1);
        } else {
            generate_id(desktop->id);
        }
    }
    long rows = 2;
    if (text && kconfig_text_value(text, "Desktops", "Rows", value, sizeof(value))) {
        char *end = NULL;
        rows = strtol(value, &end, 10);
        if (end == value) rows = 2;
    }
    if (rows < 1) rows = 1;
    if (rows > (long)desktops->count) rows = (long)desktops->count;
    desktops->rows = (unsigned)rows;
    desktops->wrapping = read_bool(text, "Windows", "RollOverDesktops", false);
    desktops->current = 0;
    free(text);
}

struct virtual_desktops *virtual_desktops_create(const char *config_path) {
    struct virtual_desktops *desktops = calloc(1, sizeof(*desktops));
    if (!desktops) return NULL;
    if (config_path && !(desktops->config_path = strdup(config_path))) {
        free(desktops);
        return NULL;
    }
    load(desktops);
    return desktops;
}

void virtual_desktops_destroy(struct virtual_desktops *desktops) {
    if (!desktops) return;
    free(desktops->config_path);
    free(desktops);
}

bool virtual_desktops_add_listener(struct virtual_desktops *desktops, const struct virtual_desktops_listener *listener) {
    if (!desktops || !listener || desktops->listener_count == MAX_LISTENERS) return false;
    desktops->listeners[desktops->listener_count++] = *listener;
    return true;
}

void virtual_desktops_remove_listener(struct virtual_desktops *desktops, const struct virtual_desktops_listener *listener) {
    if (!desktops || !listener) return;
    for (size_t i = 0; i < desktops->listener_count; i++) {
        if (!memcmp(&desktops->listeners[i], listener, sizeof(*listener))) {
            memmove(&desktops->listeners[i], &desktops->listeners[i + 1],
                (desktops->listener_count - i - 1) * sizeof(*listener));
            desktops->listener_count--;
            return;
        }
    }
}

unsigned virtual_desktops_count(const struct virtual_desktops *desktops) {
    return desktops ? desktops->count : 1;
}

unsigned virtual_desktops_current(const struct virtual_desktops *desktops) {
    return desktops ? desktops->current : 0;
}

unsigned virtual_desktops_rows(const struct virtual_desktops *desktops) {
    return desktops ? desktops->rows : 1;
}

unsigned virtual_desktops_columns(const struct virtual_desktops *desktops) {
    if (!desktops) return 1;
    return (desktops->count + desktops->rows - 1) / desktops->rows;
}

bool virtual_desktops_wrapping(const struct virtual_desktops *desktops) {
    return desktops && desktops->wrapping;
}

const char *virtual_desktops_id(const struct virtual_desktops *desktops, unsigned position) {
    return desktops && position < desktops->count ? desktops->desktops[position].id : NULL;
}

const char *virtual_desktops_name(const struct virtual_desktops *desktops, unsigned position) {
    return desktops && position < desktops->count ? desktops->desktops[position].name : NULL;
}

int virtual_desktops_find(const struct virtual_desktops *desktops, const char *id) {
    if (!desktops || !id) return -1;
    for (unsigned i = 0; i < desktops->count; i++) {
        if (!strcmp(desktops->desktops[i].id, id)) return (int)i;
    }
    return -1;
}

unsigned virtual_desktops_fallback(const struct virtual_desktops *desktops, unsigned position) {
    const unsigned count = virtual_desktops_count(desktops);
    return position < count ? position : count - 1;
}

unsigned virtual_desktops_next(const struct virtual_desktops *desktops) {
    if (!desktops) return 0;
    if (desktops->current + 1 < desktops->count) return desktops->current + 1;
    return desktops->wrapping ? 0 : desktops->current;
}

unsigned virtual_desktops_previous(const struct virtual_desktops *desktops) {
    if (!desktops) return 0;
    if (desktops->current > 0) return desktops->current - 1;
    return desktops->wrapping ? desktops->count - 1 : desktops->current;
}

int virtual_desktops_insert(struct virtual_desktops *desktops, unsigned position, const char *name) {
    if (!desktops || desktops->count == VIRTUAL_DESKTOPS_MAX) return -1;
    if (position > desktops->count) position = desktops->count;
    memmove(&desktops->desktops[position + 1], &desktops->desktops[position],
        (desktops->count - position) * sizeof(desktops->desktops[0]));
    struct desktop *desktop = &desktops->desktops[position];
    memset(desktop, 0, sizeof(*desktop));
    set_name(desktop, position + 1, name);
    desktops->count++;
    // A repeated id would make two desktops one.
    bool repeated;
    do {
        generate_id(desktop->id);
        repeated = false;
        for (unsigned i = 0; i < desktops->count && !repeated; i++) {
            repeated = i != position && !strcmp(desktops->desktops[i].id, desktop->id);
        }
    } while (repeated);
    const bool current_moved = desktops->current >= position && desktops->count > 1;
    if (current_moved) desktops->current++;
    clamp_rows(desktops);
    save(desktops);
    NOTIFY(desktops, created, position);
    NOTIFY(desktops, rows_changed);
    if (current_moved) NOTIFY(desktops, current_changed);
    return (int)position;
}

bool virtual_desktops_remove(struct virtual_desktops *desktops, unsigned position) {
    if (!desktops || desktops->count <= 1 || position >= desktops->count) return false;
    char id[VIRTUAL_DESKTOP_ID_SIZE];
    memcpy(id, desktops->desktops[position].id, sizeof(id));
    memmove(&desktops->desktops[position], &desktops->desktops[position + 1],
        (desktops->count - position - 1) * sizeof(desktops->desktops[0]));
    desktops->count--;
    bool current_changed = false;
    if (desktops->current == position) {
        desktops->current = virtual_desktops_fallback(desktops, position);
        current_changed = true;
    } else if (desktops->current > position) {
        desktops->current--;
        current_changed = true;
    }
    clamp_rows(desktops);
    save(desktops);
    NOTIFY(desktops, removed, position, id);
    NOTIFY(desktops, rows_changed);
    if (current_changed) NOTIFY(desktops, current_changed);
    return true;
}

bool virtual_desktops_rename(struct virtual_desktops *desktops, unsigned position, const char *name) {
    if (!desktops || position >= desktops->count) return false;
    struct desktop renamed = desktops->desktops[position];
    set_name(&renamed, position + 1, name);
    if (!strcmp(renamed.name, desktops->desktops[position].name)) return false;
    desktops->desktops[position] = renamed;
    save(desktops);
    NOTIFY(desktops, renamed, position);
    return true;
}

bool virtual_desktops_set_rows(struct virtual_desktops *desktops, unsigned rows) {
    if (!desktops || rows == 0 || rows > desktops->count || rows == desktops->rows) return false;
    desktops->rows = rows;
    save(desktops);
    NOTIFY(desktops, rows_changed);
    return true;
}

void virtual_desktops_set_current(struct virtual_desktops *desktops, unsigned position) {
    if (!desktops || position >= desktops->count || position == desktops->current) return;
    desktops->current = position;
    NOTIFY(desktops, current_changed);
}

void virtual_desktops_set_wrapping(struct virtual_desktops *desktops, bool wrapping) {
    if (!desktops || desktops->wrapping == wrapping) return;
    desktops->wrapping = wrapping;
    NOTIFY(desktops, wrapping_changed);
}

void virtual_desktops_reload_settings(struct virtual_desktops *desktops) {
    if (!desktops || !desktops->config_path) return;
    char *text = kconfig_file_read(desktops->config_path);
    virtual_desktops_set_wrapping(desktops, read_bool(text, "Windows", "RollOverDesktops", false));
    free(text);
}
