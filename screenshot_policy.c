#define _DEFAULT_SOURCE
#include "screenshot_policy.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { DESKTOP_FILE_MAX = 256 * 1024, DESKTOP_FILES_PER_DIR = 4096 };

static const char *const system_application_dirs[] = {
    "/usr/share/applications",
    "/usr/local/share/applications",
};

static const char *const system_program_dirs[] = {
    "/usr/bin", "/usr/local/bin", "/usr/sbin", "/usr/libexec", "/bin",
};

static const struct screenshot_policy_config system_config = {
    .application_dirs = system_application_dirs,
    .application_dir_count = sizeof(system_application_dirs) / sizeof(system_application_dirs[0]),
    .program_dirs = system_program_dirs,
    .program_dir_count = sizeof(system_program_dirs) / sizeof(system_program_dirs[0]),
    .trusted_owner = 0,
};

const struct screenshot_policy_config *screenshot_policy_system(void) {
    return &system_config;
}

static bool stat_trusted(const struct stat *st, uid_t owner) {
    return st->st_uid == owner && (st->st_mode & (S_IWGRP | S_IWOTH)) == 0;
}

static bool directory_trusted(const char *dir, uid_t owner) {
    struct stat st;
    return stat(dir, &st) == 0 && S_ISDIR(st.st_mode) && stat_trusted(&st, owner);
}

bool screenshot_policy_file_trusted(const char *path, uid_t owner) {
    if (!path || path[0] != '/') return false;
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || !stat_trusted(&st, owner)) return false;
    char dir[PATH_MAX];
    const char *slash = strrchr(path, '/');
    const size_t length = (size_t)(slash - path);
    if (length >= sizeof(dir)) return false;
    if (length == 0) {
        snprintf(dir, sizeof(dir), "/");
    } else {
        memcpy(dir, path, length);
        dir[length] = '\0';
    }
    return directory_trusted(dir, owner);
}

static const char *skip_blanks(const char *p, const char *end) {
    while (p < end && (*p == ' ' || *p == '\t')) p++;
    return p;
}

// True when the list value (a;b;c or a,b,c) contains `item` exactly.
static bool list_contains(const char *value, const char *end, const char *item) {
    const size_t item_length = strlen(item);
    const char *p = value;
    while (p < end) {
        p = skip_blanks(p, end);
        const char *stop = p;
        while (stop < end && *stop != ';' && *stop != ',') stop++;
        const char *last = stop;
        while (last > p && (last[-1] == ' ' || last[-1] == '\t')) last--;
        if ((size_t)(last - p) == item_length && memcmp(p, item, item_length) == 0) return true;
        p = stop + 1;
    }
    return false;
}

bool screenshot_policy_desktop_grants(const char *contents, const char *interface, char *program,
        size_t program_size) {
    if (!contents || !interface || !*interface || !program || program_size == 0) return false;
    bool in_entry = false, granted = false, have_exec = false;
    const char *line = contents;
    while (*line) {
        const char *end = strchr(line, '\n');
        if (!end) end = line + strlen(line);
        const char *p = skip_blanks(line, end);
        if (p < end && *p == '[') {
            in_entry = (size_t)(end - p) >= 15 && strncmp(p, "[Desktop Entry]", 15) == 0;
        } else if (in_entry && p < end && *p != '#') {
            const char *eq = memchr(p, '=', (size_t)(end - p));
            if (eq) {
                const char *key_end = eq;
                while (key_end > p && (key_end[-1] == ' ' || key_end[-1] == '\t')) key_end--;
                const size_t key_length = (size_t)(key_end - p);
                const char *value = skip_blanks(eq + 1, end);
                const char *value_end = end;
                if (value_end > value && value_end[-1] == '\r') value_end--;
                if (key_length == 32 && strncmp(p, "X-KDE-DBUS-Restricted-Interfaces", 32) == 0) {
                    granted = list_contains(value, value_end, interface);
                } else if (key_length == 4 && strncmp(p, "Exec", 4) == 0 && !have_exec) {
                    const char *start = value, *stop;
                    if (start < value_end && *start == '"') {
                        start++;
                        stop = memchr(start, '"', (size_t)(value_end - start));
                        if (!stop) return false;
                    } else {
                        stop = start;
                        while (stop < value_end && *stop != ' ' && *stop != '\t') stop++;
                    }
                    const size_t length = (size_t)(stop - start);
                    if (length == 0 || length >= program_size) return false;
                    memcpy(program, start, length);
                    program[length] = '\0';
                    have_exec = true;
                }
            }
        }
        line = *end ? end + 1 : end;
    }
    return granted && have_exec;
}

// The canonical path of the desktop file's program, looked up only in the configured directories when bare.
static bool resolve_program(const struct screenshot_policy_config *config, const char *program, char *out) {
    if (program[0] == '/') {
        return realpath(program, out) != NULL;
    }
    if (strchr(program, '/') || strchr(program, '=')) return false; // relative paths and env-style prefixes
    for (size_t i = 0; i < config->program_dir_count; i++) {
        char candidate[PATH_MAX];
        const int n = snprintf(candidate, sizeof(candidate), "%s/%s", config->program_dirs[i], program);
        if (n < 0 || (size_t)n >= sizeof(candidate)) continue;
        if (access(candidate, X_OK) == 0 && realpath(candidate, out)) return true;
    }
    return false;
}

// Reads a desktop file that is itself trusted. Returns a malloc'd, NUL-terminated copy, or NULL.
static char *read_trusted_file(int dir_fd, const char *name, uid_t owner) {
    const int fd = openat(dir_fd, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || !stat_trusted(&st, owner) || st.st_size <= 0
            || st.st_size > DESKTOP_FILE_MAX) {
        close(fd);
        return NULL;
    }
    char *text = malloc((size_t)st.st_size + 1);
    size_t used = 0;
    while (text && used < (size_t)st.st_size) {
        const ssize_t n = read(fd, text + used, (size_t)st.st_size - used);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        used += (size_t)n;
    }
    close(fd);
    if (!text) return NULL;
    text[used] = '\0';
    return text;
}

static bool ends_with(const char *s, const char *suffix) {
    const size_t a = strlen(s), b = strlen(suffix);
    return a >= b && strcmp(s + a - b, suffix) == 0;
}

bool screenshot_policy_allows(const struct screenshot_policy_config *config, const char *exe, const char *interface,
        char *why, size_t why_size) {
    char dummy[1];
    if (!why || why_size == 0) {
        why = dummy;
        why_size = sizeof(dummy);
    }
    why[0] = '\0';
    if (!config || !exe || exe[0] != '/' || !interface) {
        snprintf(why, why_size, "the program is unknown");
        return false;
    }
    if (!screenshot_policy_file_trusted(exe, config->trusted_owner)) {
        snprintf(why, why_size, "the program file or its folder can be changed by the user");
        return false;
    }
    for (size_t i = 0; i < config->application_dir_count; i++) {
        const char *dir_path = config->application_dirs[i];
        if (!directory_trusted(dir_path, config->trusted_owner)) continue;
        DIR *dir = opendir(dir_path);
        if (!dir) continue;
        size_t seen = 0;
        struct dirent *entry;
        while ((entry = readdir(dir)) && seen < DESKTOP_FILES_PER_DIR) {
            if (entry->d_name[0] == '.' || !ends_with(entry->d_name, ".desktop")) continue;
            seen++;
            char *text = read_trusted_file(dirfd(dir), entry->d_name, config->trusted_owner);
            if (!text) continue;
            char program[PATH_MAX], resolved[PATH_MAX];
            const bool grants = screenshot_policy_desktop_grants(text, interface, program, sizeof(program));
            free(text);
            if (grants && resolve_program(config, program, resolved) && strcmp(resolved, exe) == 0) {
                closedir(dir);
                return true;
            }
        }
        closedir(dir);
    }
    snprintf(why, why_size, "no system desktop file grants %s to this program", interface);
    return false;
}

// Geometry.

static bool rect_intersects(struct shot_rect a, struct shot_rect b) {
    return a.width > 0 && a.height > 0 && b.width > 0 && b.height > 0
        && a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

static bool usable_scale(double scale) {
    return isfinite(scale) && scale > 0.0 && scale <= 8.0;
}

static bool finish_plan(struct shot_plan *out) {
    if (!usable_scale(out->scale) || out->area.width <= 0 || out->area.height <= 0) return false;
    const double w = round(out->area.width * out->scale), h = round(out->area.height * out->scale);
    if (w < 1 || h < 1 || w > SHOT_MAX_SIDE || h > SHOT_MAX_SIDE) return false;
    if (w * h * 4.0 > (double)SHOT_MAX_BYTES) return false;
    out->width = (uint32_t)w;
    out->height = (uint32_t)h;
    return out->source_count > 0;
}

bool shot_plan_area(const struct shot_screen *screens, size_t count, struct shot_rect area, bool native,
        struct shot_plan *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!screens || area.width <= 0 || area.height <= 0) return false;
    out->area = area;
    out->scale = 1.0;
    double largest = 0.0;
    for (size_t i = 0; i < count; i++) {
        if (!rect_intersects(screens[i].box, area) || !usable_scale(screens[i].scale)) continue;
        if (out->source_count == SHOT_MAX_SOURCES) return false;
        out->sources[out->source_count++] = (struct shot_source){
            .screen = i,
            .x = screens[i].box.x - area.x,
            .y = screens[i].box.y - area.y,
            .width = screens[i].box.width,
            .height = screens[i].box.height,
        };
        if (screens[i].scale > largest) largest = screens[i].scale;
    }
    if (native && largest > 0.0) out->scale = largest;
    return finish_plan(out);
}

bool shot_plan_workspace(const struct shot_screen *screens, size_t count, bool native, struct shot_plan *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    bool any = false;
    int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
    for (size_t i = 0; screens && i < count; i++) {
        const struct shot_rect b = screens[i].box;
        if (b.width <= 0 || b.height <= 0) continue;
        if (!any) {
            x1 = b.x; y1 = b.y; x2 = b.x + b.width; y2 = b.y + b.height;
            any = true;
        } else {
            if (b.x < x1) x1 = b.x;
            if (b.y < y1) y1 = b.y;
            if (b.x + b.width > x2) x2 = b.x + b.width;
            if (b.y + b.height > y2) y2 = b.y + b.height;
        }
    }
    if (!any) return false;
    return shot_plan_area(screens, count, (struct shot_rect){x1, y1, x2 - x1, y2 - y1}, native, out);
}

bool shot_plan_screen(const struct shot_screen *screens, size_t count, size_t index, bool native,
        struct shot_plan *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!screens || index >= count || !usable_scale(screens[index].scale)) return false;
    const struct shot_rect box = screens[index].box;
    if (box.width <= 0 || box.height <= 0) return false;
    out->area = box;
    out->scale = native ? screens[index].scale : 1.0;
    out->sources[0] = (struct shot_source){.screen = index, .x = 0, .y = 0, .width = box.width, .height = box.height};
    out->source_count = 1;
    return finish_plan(out);
}

bool shot_plan_window(int width, int height, double native_scale, bool native, struct shot_plan *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (width <= 0 || height <= 0) return false;
    out->area = (struct shot_rect){0, 0, width, height};
    out->scale = native && usable_scale(native_scale) ? native_scale : 1.0;
    out->sources[0] = (struct shot_source){.screen = SHOT_WINDOW, .x = 0, .y = 0, .width = width, .height = height};
    out->source_count = 1;
    return finish_plan(out);
}

size_t shot_find_screen(const struct shot_screen *screens, size_t count, const char *name) {
    for (size_t i = 0; screens && name && i < count; i++) {
        if (screens[i].name && strcmp(screens[i].name, name) == 0) return i;
    }
    return SIZE_MAX;
}

bool shot_parse_status(const char *line, const struct shot_plan *plan, uint32_t *stride, uint32_t *format) {
    if (!line || !plan || strncmp(line, "ok ", 3) != 0) return false;
    unsigned long values[4];
    const char *p = line + 3;
    for (int i = 0; i < 4; i++) {
        if (*p < '0' || *p > '9') return false;
        char *end = NULL;
        errno = 0;
        values[i] = strtoul(p, &end, 10);
        if (errno || end == p || values[i] > UINT32_MAX) return false;
        p = end;
        if (i < 3) {
            if (*p != ' ') return false;
            p++;
        }
    }
    if (strcmp(p, "\n") != 0) return false;
    if (values[0] != plan->width || values[1] != plan->height || values[2] != (unsigned long)plan->width * 4u
            || values[3] != SHOT_QIMAGE_ARGB32_PREMULTIPLIED) {
        return false;
    }
    *stride = (uint32_t)values[2];
    *format = (uint32_t)values[3];
    return true;
}
