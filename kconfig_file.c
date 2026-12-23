#include "kconfig_file.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define KCONFIG_MAX_FILE (256 * 1024)

static void trim(const char **start, const char **end) {
    while (*start < *end && (**start == ' ' || **start == '\t')) (*start)++;
    while (*end > *start && ((*end)[-1] == ' ' || (*end)[-1] == '\t' || (*end)[-1] == '\r')) (*end)--;
}

// Whether [start, end) is the header of `group`.
static bool is_group_line(const char *start, const char *end, const char *group) {
    trim(&start, &end);
    const size_t length = strlen(group);
    return end - start == (long)length + 2 && start[0] == '[' && end[-1] == ']'
        && strncmp(start + 1, group, length) == 0;
}

static bool is_any_group_line(const char *start, const char *end) {
    trim(&start, &end);
    return end > start && start[0] == '[';
}

// When [start, end) is a line for `key`, points value_start/value_end at its value.
static bool is_key_line(const char *start, const char *end, const char *key, const char **value_start,
        const char **value_end) {
    trim(&start, &end);
    const char *equals = memchr(start, '=', (size_t)(end - start));
    if (!equals) return false;
    const char *key_end = equals;
    trim(&start, &key_end);
    const char *bracket = memchr(start, '[', (size_t)(key_end - start));
    if (bracket) key_end = bracket;
    const size_t length = strlen(key);
    if ((size_t)(key_end - start) != length || strncmp(start, key, length) != 0) return false;
    *value_start = equals + 1;
    *value_end = end;
    trim(value_start, value_end);
    return true;
}

bool kconfig_text_value(const char *text, const char *group, const char *key, char *out, size_t size) {
    if (!text || !group || !key || !out || size == 0) return false;
    bool in_group = false;
    for (const char *line = text; *line;) {
        const char *newline = strchr(line, '\n');
        const char *end = newline ? newline : line + strlen(line);
        if (is_any_group_line(line, end)) {
            in_group = is_group_line(line, end, group);
        } else if (in_group) {
            const char *value_start, *value_end;
            if (is_key_line(line, end, key, &value_start, &value_end)) {
                const size_t length = (size_t)(value_end - value_start);
                if (length >= size) return false;
                memcpy(out, value_start, length);
                out[length] = '\0';
                return true;
            }
        }
        line = newline ? newline + 1 : end;
    }
    return false;
}

char *kconfig_text_with_value(const char *text, const char *group, const char *key, const char *value) {
    if (!group || !key || !value) return NULL;
    if (!text) text = "";
    const size_t text_length = strlen(text);
    const size_t extra = strlen(group) + strlen(key) + strlen(value) + 8;
    char *out = malloc(text_length + extra + 1);
    if (!out) return NULL;
    size_t used = 0;
    bool in_group = false, written = false;
    const char *insert_at = NULL; // end of the group's last line, when the key isn't there
    for (const char *line = text; *line;) {
        const char *newline = strchr(line, '\n');
        const char *end = newline ? newline : line + strlen(line);
        const char *next = newline ? newline + 1 : end;
        if (is_any_group_line(line, end)) {
            if (in_group && !written) break; // the group ended without the key
            in_group = is_group_line(line, end, group);
            if (in_group) insert_at = next;
        } else if (in_group && !written) {
            const char *value_start, *value_end;
            if (is_key_line(line, end, key, &value_start, &value_end)) {
                // Copy everything up to this line, then the new line, then the rest.
                used = (size_t)(line - text);
                memcpy(out, text, used);
                used += (size_t)sprintf(out + used, "%s=%s\n", key, value);
                const size_t rest = strlen(next);
                memcpy(out + used, next, rest);
                out[used + rest] = '\0';
                return out;
            }
            if (end > line) insert_at = next;
        }
        line = next;
    }
    if (insert_at) {
        used = (size_t)(insert_at - text);
        memcpy(out, text, used);
        if (used > 0 && out[used - 1] != '\n') out[used++] = '\n';
        used += (size_t)sprintf(out + used, "%s=%s\n", key, value);
        const size_t rest = strlen(insert_at);
        memcpy(out + used, insert_at, rest);
        out[used + rest] = '\0';
        return out;
    }
    memcpy(out, text, text_length);
    used = text_length;
    if (used > 0 && out[used - 1] != '\n') out[used++] = '\n';
    if (used > 0) out[used++] = '\n';
    sprintf(out + used, "[%s]\n%s=%s\n", group, key, value);
    return out;
}

bool kconfig_config_path(const char *name, char *out, size_t size) {
    const char *root = getenv("XDG_CONFIG_HOME");
    int written;
    if (root && root[0] == '/') {
        written = snprintf(out, size, "%s/%s", root, name);
    } else {
        const char *home = getenv("HOME");
        if (!home || home[0] != '/') return false;
        written = snprintf(out, size, "%s/.config/%s", home, name);
    }
    return written > 0 && (size_t)written < size;
}

static char *read_all(const char *path) {
    FILE *file = fopen(path, "r");
    if (!file) return NULL;
    char *text = calloc(1, KCONFIG_MAX_FILE + 1);
    if (text) {
        const size_t got = fread(text, 1, KCONFIG_MAX_FILE, file);
        text[got] = '\0';
    }
    fclose(file);
    return text;
}

bool kconfig_file_value(const char *path, const char *group, const char *key, char *out, size_t size) {
    char *text = read_all(path);
    const bool found = text && kconfig_text_value(text, group, key, out, size);
    free(text);
    return found;
}

char *kconfig_text_without_value(const char *text, const char *group, const char *key) {
    if (!group || !key) return NULL;
    if (!text) text = "";
    char *out = malloc(strlen(text) + 1);
    if (!out) return NULL;
    size_t used = 0;
    bool in_group = false;
    for (const char *line = text; *line;) {
        const char *newline = strchr(line, '\n');
        const char *end = newline ? newline : line + strlen(line);
        const char *next = newline ? newline + 1 : end;
        const char *value_start, *value_end;
        if (is_any_group_line(line, end)) {
            in_group = is_group_line(line, end, group);
        } else if (in_group && is_key_line(line, end, key, &value_start, &value_end)) {
            line = next;
            continue;
        }
        memcpy(out + used, line, (size_t)(next - line));
        used += (size_t)(next - line);
        line = next;
    }
    out[used] = '\0';
    return out;
}

char *kconfig_file_read(const char *path) {
    struct stat existing;
    if (!path || stat(path, &existing) != 0 || existing.st_size > KCONFIG_MAX_FILE) return NULL;
    return read_all(path);
}

bool kconfig_file_write(const char *path, const char *text) {
    if (!path || !text || strlen(text) > KCONFIG_MAX_FILE) return false;
    struct stat existing;
    const bool exists = stat(path, &existing) == 0;
    char temp[4096];
    if (snprintf(temp, sizeof(temp), "%s.XXXXXX", path) >= (int)sizeof(temp)) return false;
    const int fd = mkstemp(temp);
    if (fd < 0) return false;
    fchmod(fd, exists ? (existing.st_mode & 07777) : 0600);
    const size_t length = strlen(text);
    bool ok = write(fd, text, length) == (ssize_t)length;
    ok = fsync(fd) == 0 && ok;
    ok = close(fd) == 0 && ok;
    if (!ok || rename(temp, path) != 0) {
        unlink(temp);
        return false;
    }
    return true;
}

bool kconfig_file_set_value(const char *path, const char *group, const char *key, const char *value) {
    if (!path || strchr(value, '\n') || strchr(key, '=') || strchr(key, '\n')) return false;
    struct stat existing;
    const bool exists = stat(path, &existing) == 0;
    if (exists && existing.st_size > KCONFIG_MAX_FILE) return false;
    char *text = exists ? read_all(path) : NULL;
    if (exists && !text) return false;
    char *updated = kconfig_text_with_value(text, group, key, value);
    free(text);
    if (!updated) return false;
    const bool ok = kconfig_file_write(path, updated);
    free(updated);
    return ok;
}
