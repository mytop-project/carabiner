// SPDX-License-Identifier: GPL-3.0-only
/* Launch feedback: KDE's klaunchrc, desktop file lookup and KWin's bounce maths. */
#define _GNU_SOURCE
#include "launch_feedback.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define BOUNCE_PERIOD_MS 500
#define MAX_LINE 4096
#define PI 3.14159265358979323846

void launch_feedback_config_defaults(struct launch_feedback_config *config) {
    config->pointer = true;
    config->bouncing = true;
    config->blinking = false;
    config->timeout_ms = 5000;
}

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) *--end = '\0';
    return s;
}

static bool parse_bool(const char *value, bool fallback) {
    if (!strcasecmp(value, "true") || !strcmp(value, "1") || !strcasecmp(value, "yes") || !strcasecmp(value, "on"))
        return true;
    if (!strcasecmp(value, "false") || !strcmp(value, "0") || !strcasecmp(value, "no") || !strcasecmp(value, "off"))
        return false;
    return fallback;
}

// Splits "key=value" (KConfig allows a "[$e]"-style suffix on the key; such keys are skipped).
static bool split_entry(char *line, char **key, char **value) {
    char *eq = strchr(line, '=');
    if (!eq) return false;
    *eq = '\0';
    *key = trim(line);
    *value = trim(eq + 1);
    return **key != '\0' && !strchr(*key, '[');
}

void launch_feedback_read_config(const char *path, struct launch_feedback_config *config) {
    FILE *file = path ? fopen(path, "re") : NULL;
    if (!file) return;
    char buffer[MAX_LINE];
    enum { OTHER, STYLE, BUSY } group = OTHER;
    while (fgets(buffer, sizeof(buffer), file)) {
        char *line = trim(buffer);
        if (*line == '#' || *line == '\0') continue;
        if (*line == '[') {
            group = !strcmp(line, "[FeedbackStyle]") ? STYLE : !strcmp(line, "[BusyCursorSettings]") ? BUSY : OTHER;
            continue;
        }
        char *key, *value;
        if (!split_entry(line, &key, &value)) continue;
        if (group == STYLE && !strcmp(key, "BusyCursor")) {
            config->pointer = parse_bool(value, config->pointer);
        } else if (group == BUSY && !strcmp(key, "Bouncing")) {
            config->bouncing = parse_bool(value, config->bouncing);
        } else if (group == BUSY && !strcmp(key, "Blinking")) {
            config->blinking = parse_bool(value, config->blinking);
        } else if (group == BUSY && !strcmp(key, "Timeout")) {
            char *end;
            long seconds = strtol(value, &end, 10);
            if (end != value && *end == '\0' && seconds >= 1 && seconds <= 600) {
                config->timeout_ms = (int)seconds * 1000;
            }
        }
    }
    fclose(file);
}

bool launch_feedback_config_path(char *out, size_t size) {
    const char *config_home = getenv("XDG_CONFIG_HOME");
    int n;
    if (config_home && config_home[0] == '/') {
        n = snprintf(out, size, "%s/klaunchrc", config_home);
    } else {
        const char *home = getenv("HOME");
        if (!home || home[0] != '/') return false;
        n = snprintf(out, size, "%s/.config/klaunchrc", home);
    }
    return n > 0 && (size_t)n < size;
}

bool launch_feedback_valid_app_id(const char *app_id) {
    if (!app_id || !*app_id || app_id[0] == '.') return false;
    size_t length = 0;
    for (const char *c = app_id; *c; c++, length++) {
        if (length >= 200) return false;
        if (!isalnum((unsigned char)*c) && *c != '.' && *c != '_' && *c != '-' && *c != '+') return false;
    }
    return true;
}

// An icon is a theme name or an absolute path without "..". Anything else is dropped (system-run is used).
static bool valid_icon(const char *icon) {
    if (!*icon || strlen(icon) >= LAUNCH_FEEDBACK_ICON_NAME_MAX) return false;
    if (icon[0] == '/') return !strstr(icon, "/..") && !strchr(icon, '\n');
    for (const char *c = icon; *c; c++) {
        if (!isalnum((unsigned char)*c) && *c != '.' && *c != '_' && *c != '-' && *c != '+') return false;
    }
    return icon[0] != '.';
}

enum desktop_file_result { DESKTOP_FILE_ABSENT, DESKTOP_FILE_HIDDEN, DESKTOP_FILE_FOUND };

static enum desktop_file_result read_desktop_file(const char *path, struct launch_app *app) {
    FILE *file = fopen(path, "re");
    if (!file) return DESKTOP_FILE_ABSENT;
    *app = (struct launch_app){.notify = true};
    char buffer[MAX_LINE];
    bool in_entry = false, seen_entry = false, hidden = false;
    int kde_notify = -1, notify = -1;
    while (fgets(buffer, sizeof(buffer), file)) {
        char *line = trim(buffer);
        if (*line == '#' || *line == '\0') continue;
        if (*line == '[') {
            in_entry = !strcmp(line, "[Desktop Entry]");
            seen_entry |= in_entry;
            continue;
        }
        char *key, *value;
        if (!in_entry || !split_entry(line, &key, &value)) continue;
        if (!strcmp(key, "Icon")) {
            if (valid_icon(value)) {
                snprintf(app->icon, sizeof(app->icon), "%s", value);
            }
        } else if (!strcmp(key, "StartupNotify")) {
            notify = parse_bool(value, true);
        } else if (!strcmp(key, "X-KDE-StartupNotify")) {
            kde_notify = parse_bool(value, true);
        } else if (!strcmp(key, "Hidden")) {
            hidden = parse_bool(value, false);
        }
    }
    fclose(file);
    if (!seen_entry || hidden) {
        *app = (struct launch_app){0};
        return seen_entry && hidden ? DESKTOP_FILE_HIDDEN : DESKTOP_FILE_ABSENT;
    }
    // KWin: X-KDE-StartupNotify wins, then StartupNotify, then true.
    app->notify = kde_notify >= 0 ? kde_notify : notify >= 0 ? notify : true;
    app->found = true;
    return DESKTOP_FILE_FOUND;
}

bool launch_feedback_read_desktop_file(const char *path, struct launch_app *app) {
    return read_desktop_file(path, app) == DESKTOP_FILE_FOUND;
}

static enum desktop_file_result try_dir(const char *dir, size_t dir_length, const char *app_id,
        struct launch_app *app) {
    if (dir_length == 0 || dir[0] != '/') return DESKTOP_FILE_ABSENT;
    char path[1024];
    int n = snprintf(path, sizeof(path), "%.*s/applications/%s.desktop", (int)dir_length, dir, app_id);
    if (n <= 0 || (size_t)n >= sizeof(path)) return DESKTOP_FILE_ABSENT;
    return read_desktop_file(path, app);
}

bool launch_feedback_find_app(const char *app_id, const char *data_home, const char *data_dirs,
        struct launch_app *app) {
    *app = (struct launch_app){0};
    if (!launch_feedback_valid_app_id(app_id)) return false;
    // A higher-priority Hidden=true desktop entry masks every lower-priority
    // copy of that id. It is not the same as a missing entry.
    if (data_home) {
        enum desktop_file_result result = try_dir(data_home, strlen(data_home), app_id, app);
        if (result != DESKTOP_FILE_ABSENT) return result == DESKTOP_FILE_FOUND;
    }
    const char *dirs = data_dirs && *data_dirs ? data_dirs : "/usr/local/share:/usr/share";
    for (const char *start = dirs; *start;) {
        const char *end = strchr(start, ':');
        size_t length = end ? (size_t)(end - start) : strlen(start);
        enum desktop_file_result result = try_dir(start, length, app_id, app);
        if (result != DESKTOP_FILE_ABSENT) return result == DESKTOP_FILE_FOUND;
        if (!end) break;
        start = end + 1;
    }
    *app = (struct launch_app){0};
    return false;
}

int launch_feedback_icon_size(int cursor_size) {
    int size = (int)(cursor_size / 1.5);
    return size > 0 ? size : 16;
}

int launch_feedback_offset(int cursor_size) {
    if (cursor_size <= 16) return 8 + 7;
    if (cursor_size <= 32) return 16 + 7;
    if (cursor_size <= 48) return 24 + 7;
    return 32 + 7;
}

void launch_feedback_frame_at(int cursor_size, bool bouncing, uint32_t elapsed_ms,
        struct launch_feedback_frame *frame) {
    const int size = launch_feedback_icon_size(cursor_size);
    const int offset = launch_feedback_offset(cursor_size);
    *frame = (struct launch_feedback_frame){.dx = offset, .dy = offset, .width = size, .height = size};
    if (!bouncing) return;
    const double progress = (double)(elapsed_ms % BOUNCE_PERIOD_MS) / BOUNCE_PERIOD_MS;
    // KWin: the icon rises up to 16 px above and falls to 8 px below its resting place, once per 500 ms,
    // and is squashed by up to 12/64 when it is low and stretched when it is high.
    const int bounce = (int)lround(sin((progress + 1.0) * PI) * 24.0 + 8.0);
    const double c = cos((progress - 0.25) * PI);
    const double squeeze = c * c * 24.0 - 12.0;
    const int width = (int)lround(size * (64.0 + squeeze) / 64.0);
    const int height = (int)lround(size * (64.0 - squeeze) / 64.0);
    frame->width = width > 0 ? width : 1;
    frame->height = height > 0 ? height : 1;
    // Squash around the bottom centre, so the icon looks as if it lands.
    frame->dx = offset + (size - frame->width) / 2;
    frame->dy = offset + bounce + (size - frame->height);
}

void launch_feedback_clamp(int cursor_size, int pointer_x, int pointer_y, int box_x, int box_y, int box_width,
        int box_height, struct launch_feedback_frame *frame) {
    const int margin = launch_feedback_offset(cursor_size) / 4;
    int left = pointer_x + frame->dx, top = pointer_y + frame->dy;
    const int right_limit = box_x + box_width - margin, bottom_limit = box_y + box_height - margin;
    if (left + frame->width > right_limit) left = right_limit - frame->width;
    if (left < box_x + margin) left = box_x + margin;
    if (top + frame->height > bottom_limit) top = bottom_limit - frame->height;
    if (top < box_y + margin) top = box_y + margin;
    frame->dx = left - pointer_x;
    frame->dy = top - pointer_y;
}

int launch_feedback_pipe(int fds[2]) {
    if (pipe2(fds, O_CLOEXEC) != 0) return -1;
    const int flags = fcntl(fds[0], F_GETFL);
    if (flags < 0 || fcntl(fds[0], F_SETFL, flags | O_NONBLOCK) < 0) {
        const int error = errno;
        close(fds[0]);
        close(fds[1]);
        errno = error;
        return -1;
    }
    return 0;
}
