#include <math.h>
#include "output_config.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wlr/util/log.h>

struct output_entry {
    char *name;
    struct output_settings settings;
    struct output_entry *next;
};

struct output_config {
    struct output_entry *entries;
};

bool mytop_config_write(const char *name, const char *text) {
    const char *root = getenv("XDG_CONFIG_HOME");
    const char *subdir = "/mytop";
    if (!root || *root != '/') {
        root = getenv("HOME");
        subdir = "/.config/mytop";
    }
    if (!root || *root != '/') {
        return false;
    }
    char dir[PATH_MAX], path[PATH_MAX], temporary[PATH_MAX];
    if (snprintf(dir, sizeof(dir), "%s%s", root, subdir) >= (int)sizeof(dir)
            || snprintf(path, sizeof(path), "%s/%s", dir, name) >= (int)sizeof(path)
            || snprintf(temporary, sizeof(temporary), "%s/.%s.tmp", dir, name) >= (int)sizeof(temporary)) {
        return false;
    }
    if (mkdir(dir, 0700) < 0 && errno != EEXIST) {
        wlr_log_errno(WLR_ERROR, "Cannot create %s", dir);
        return false;
    }
    FILE *file = fopen(temporary, "w");
    if (!file) {
        wlr_log_errno(WLR_ERROR, "Cannot write %s", temporary);
        return false;
    }
    const bool ok = fputs(text, file) >= 0 && fflush(file) == 0;
    if (fclose(file) != 0 || !ok || rename(temporary, path) < 0) {
        wlr_log_errno(WLR_ERROR, "Cannot save %s", path);
        unlink(temporary);
        return false;
    }
    return true;
}

FILE *mytop_config_open(const char *name) {
    const char *root = getenv("XDG_CONFIG_HOME");
    const char *subdir = "/mytop/";
    if (!root || *root != '/') {
        root = getenv("HOME");
        subdir = "/.config/mytop/";
    }
    if (!root || *root != '/') {
        return NULL;
    }
    size_t path_size = strlen(root) + strlen(subdir) + strlen(name) + 1;
    char *path = malloc(path_size);
    if (!path) {
        return NULL;
    }
    snprintf(path, path_size, "%s%s%s", root, subdir, name);
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        if (errno != ENOENT) {
            wlr_log_errno(WLR_ERROR, "Cannot open Mytop display configuration %s", path);
        }
        free(path);
        return NULL;
    }
    struct stat info;
    if (fstat(fd, &info) < 0) {
        wlr_log_errno(WLR_ERROR, "Cannot inspect Mytop display configuration %s", path);
    } else if (!S_ISREG(info.st_mode)) {
        wlr_log(WLR_ERROR, "Mytop display configuration is not a regular file: %s", path);
    } else {
        FILE *file = fdopen(fd, "r");
        if (file) {
            free(path);
            return file;
        }
        wlr_log_errno(WLR_ERROR, "Cannot read Mytop display configuration %s", path);
    }
    free(path);
    close(fd);
    return NULL;
}

static bool parse_position(const char *value, int *position) {
    if (!value) {
        return false;
    }
    char *end;
    errno = 0;
    long parsed = strtol(value, &end, 10);
    if (errno || end == value || *end || parsed < -32768 || parsed > 32768) {
        return false;
    }
    *position = (int)parsed;
    return true;
}

static struct output_entry *find_entry(const struct output_config *config, const char *name) {
    for (struct output_entry *p = config->entries; p; p = p->next) {
        if (strcmp(p->name, name) == 0) {
            return p;
        }
    }
    return NULL;
}

static bool parse_scale(const char *value, float *scale) {
    char *end;
    errno = 0;
    float parsed = strtof(value, &end);
    if (errno || end == value || *end || !(parsed >= 1.0f && parsed <= 4.0f)) {
        return false;
    }
    *scale = parsed;
    return true;
}

static bool parse_transform(const char *value, enum wl_output_transform *transform) {
    if (strcmp(value, "0") == 0) {
        *transform = WL_OUTPUT_TRANSFORM_NORMAL;
    } else if (strcmp(value, "90") == 0) {
        *transform = WL_OUTPUT_TRANSFORM_90;
    } else if (strcmp(value, "180") == 0) {
        *transform = WL_OUTPUT_TRANSFORM_180;
    } else if (strcmp(value, "270") == 0) {
        *transform = WL_OUTPUT_TRANSFORM_270;
    } else {
        return false;
    }
    return true;
}

static bool parse_mode(const char *value, struct output_settings *settings) {
    int *fields[] = {&settings->mode_width, &settings->mode_height, &settings->mode_refresh};
    const char delimiters[] = {'x', '@', '\0'};
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
        if (*value < '0' || *value > '9') {
            return false;
        }
        char *end;
        errno = 0;
        long parsed = strtol(value, &end, 10);
        if (errno || *end != delimiters[i] || parsed <= 0 || parsed > INT_MAX) {
            return false;
        }
        *fields[i] = (int)parsed;
        if (*end) {
            value = end + 1;
        }
    }
    return true;
}

static bool parse_settings(struct output_settings *settings, const char *whitespace, char **remainder) {
    const char *x = strtok_r(NULL, whitespace, remainder);
    if (x && strcmp(x, "disabled") == 0) {
        settings->disabled = true;
        return strtok_r(NULL, whitespace, remainder) == NULL;
    }
    const char *y = strtok_r(NULL, whitespace, remainder);
    if (!parse_position(x, &settings->x) || !parse_position(y, &settings->y)) {
        return false;
    }
    const char *option;
    while ((option = strtok_r(NULL, whitespace, remainder))) {
        if (strncmp(option, "scale=", 6) == 0 && !settings->scale) {
            if (!parse_scale(option + 6, &settings->scale)) {
                return false;
            }
        } else if (strncmp(option, "mode=", 5) == 0 && !settings->mode_width) {
            if (!parse_mode(option + 5, settings)) {
                return false;
            }
        } else if (strncmp(option, "rotation=", 9) == 0 && !settings->has_transform) {
            if (!parse_transform(option + 9, &settings->transform)) {
                return false;
            }
            settings->has_transform = true;
        } else if (strncmp(option, "priority=", 9) == 0 && !settings->priority) {
            if (!parse_position(option + 9, &settings->priority) || settings->priority < 1) {
                return false;
            }
        } else {
            return false;
        }
    }
    return true;
}

static bool save_settings(struct output_config *config, const char *name, const struct output_settings *settings) {
    struct output_entry *entry = find_entry(config, name);
    if (!entry) {
        entry = calloc(1, sizeof(*entry));
        if (!entry) {
            return false;
        }
        entry->name = strdup(name);
        if (!entry->name) {
            free(entry);
            return false;
        }
        entry->next = config->entries;
        config->entries = entry;
    }
    entry->settings = *settings;
    return true;
}

struct output_config *output_config_load(void) {
    FILE *file = mytop_config_open("output-layout");
    if (!file) {
        return NULL;
    }
    struct output_config *config = calloc(1, sizeof(*config));
    if (!config) {
        fclose(file);
        return NULL;
    }
    size_t capacity = 0, line_number = 0;
    char *line = NULL;
    const char *whitespace = " \t\r\n";
    while (getline(&line, &capacity, file) >= 0) {
        ++line_number;
        char *comment = strchr(line, '#');
        if (comment) {
            *comment = '\0';
        }
        char *remainder;
        const char *name = strtok_r(line, whitespace, &remainder);
        if (!name) {
            continue;
        }
        struct output_settings settings = {0};
        if (!parse_settings(&settings, whitespace, &remainder)) {
            wlr_log(WLR_ERROR, "Ignoring Mytop output-layout line %zu: expected CONNECTOR disabled or CONNECTOR X Y [scale=NUM] [rotation=DEGREES] [mode=WIDTHxHEIGHT@MILLIHZ] [priority=NUM]",
                line_number);
            continue;
        }
        if (find_entry(config, name)) {
            wlr_log(WLR_INFO, "Mytop output-layout line %zu replaces an earlier entry for %s",
                line_number, name);
        }
        if (!save_settings(config, name, &settings)) {
            wlr_log(WLR_ERROR, "Could not store the Mytop output-layout entry on line %zu", line_number);
            break;
        }
    }
    if (ferror(file)) {
        wlr_log_errno(WLR_ERROR, "Cannot finish reading Mytop output-layout");
    }
    free(line);
    fclose(file);
    return config;
}

void output_config_destroy(struct output_config *config) {
    if (!config) {
        return;
    }
    while (config->entries) {
        struct output_entry *entry = config->entries;
        config->entries = entry->next;
        free(entry->name);
        free(entry);
    }
    free(config);
}

const struct output_settings *output_config_lookup(const struct output_config *config, const char *name) {
    const struct output_entry *entry = config ? find_entry(config, name) : NULL;
    return entry ? &entry->settings : NULL;
}

const char *output_config_primary(char *storage, size_t capacity) {
    const char *override = getenv("MYTOP_NATIVE_PRIMARY_OUTPUT");
    if (override && *override) {
        const char *name = override + strspn(override, " \t");
        size_t length = strcspn(name, " \t\r\n");
        if (length && length < capacity && !name[length + strspn(name + length, " \t")]) {
            memcpy(storage, name, length);
            storage[length] = '\0';
            return storage;
        }
        wlr_log(WLR_ERROR, "Ignoring MYTOP_NATIVE_PRIMARY_OUTPUT: expected one connector name");
    }
    FILE *file = mytop_config_open("primary-output");
    if (!file) {
        return NULL;
    }
    bool found = false;
    bool valid = true;
    size_t line_capacity = 0;
    char *line = NULL;
    while (getline(&line, &line_capacity, file) >= 0) {
        line[strcspn(line, "#\r\n")] = '\0';
        const char *name = line + strspn(line, " \t");
        if (!*name) {
            continue;
        }
        size_t length = strcspn(name, " \t");
        if (found || length >= capacity || name[length + strspn(name + length, " \t")]) {
            wlr_log(WLR_ERROR, "Ignoring Mytop primary-output: expected one connector name");
            valid = false;
            break;
        }
        memcpy(storage, name, length);
        storage[length] = '\0';
        found = true;
    }
    if (ferror(file)) {
        wlr_log_errno(WLR_ERROR, "Cannot read Mytop primary-output");
        valid = false;
    }
    free(line);
    fclose(file);
    return valid && found ? storage : NULL;
}

float mytop_recommended_scale(int width_mm, int height_mm, int width_px, int height_px, bool internal) {
    if (width_mm < 20 || height_mm < 20 || width_px <= 0 || height_px <= 0) {
        return 1.0f;
    }
    // Some firmware reports a placeholder size such as 16:9 or 16:10 in centimetres.
    const double diagonal_mm = sqrt((double)width_mm * width_mm + (double)height_mm * height_mm);
    const double diagonal_px = sqrt((double)width_px * width_px + (double)height_px * height_px);
    const double dpi = diagonal_px / (diagonal_mm / 25.4);
    if (!internal && dpi <= 150.0) {
        return 1.0f;
    }
    double scale = floor(dpi / 96.0 * 4.0 + 0.5) / 4.0;
    return (float)(scale < 1.0 ? 1.0 : scale > 3.0 ? 3.0 : scale);
}
