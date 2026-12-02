#include "output_config.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wlr/util/log.h>

struct output_position {
    char *name;
    int x, y;
    struct output_position *next;
};

struct output_config {
    struct output_position *positions;
};

static FILE *open_config(const char *name) {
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
    free(path);
    if (fd < 0) {
        return NULL;
    }
    struct stat info;
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode)) {
        FILE *file = fdopen(fd, "r");
        if (file) {
            return file;
        }
    }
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

static struct output_position *find_position(const struct output_config *config, const char *name) {
    for (struct output_position *p = config->positions; p; p = p->next) {
        if (strcmp(p->name, name) == 0) {
            return p;
        }
    }
    return NULL;
}

static bool save_position(struct output_config *config, const char *name, int x, int y) {
    struct output_position *position = find_position(config, name);
    if (!position) {
        position = calloc(1, sizeof(*position));
        if (!position) {
            return false;
        }
        position->name = strdup(name);
        if (!position->name) {
            free(position);
            return false;
        }
        position->next = config->positions;
        config->positions = position;
    }
    position->x = x;
    position->y = y;
    return true;
}

struct output_config *output_config_load(void) {
    FILE *file = open_config("output-layout");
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
        const char *x_value = strtok_r(NULL, whitespace, &remainder);
        const char *y_value = strtok_r(NULL, whitespace, &remainder);
        int x, y;
        if (!parse_position(x_value, &x) || !parse_position(y_value, &y)
                || strtok_r(NULL, whitespace, &remainder)) {
            wlr_log(WLR_ERROR, "Ignoring Mytop output-layout line %zu: expected CONNECTOR X Y", line_number);
            continue;
        }
        if (!save_position(config, name, x, y)) {
            wlr_log(WLR_ERROR, "Could not store the Mytop output-layout entry on line %zu", line_number);
            break;
        }
    }
    free(line);
    fclose(file);
    return config;
}

void output_config_destroy(struct output_config *config) {
    if (!config) {
        return;
    }
    while (config->positions) {
        struct output_position *position = config->positions;
        config->positions = position->next;
        free(position->name);
        free(position);
    }
    free(config);
}

bool output_config_position(const struct output_config *config, const char *name, int *x, int *y) {
    const struct output_position *position = config ? find_position(config, name) : NULL;
    if (!position) {
        return false;
    }
    *x = position->x;
    *y = position->y;
    return true;
}

const char *output_config_primary(char *storage, size_t capacity) {
    const char *override = getenv("MYTOP_NATIVE_PRIMARY_OUTPUT");
    if (override && *override) {
        return override;
    }
    FILE *file = open_config("primary-output");
    if (!file) {
        return NULL;
    }
    bool valid = fgets(storage, capacity, file) && (strchr(storage, '\n') || feof(file));
    fclose(file);
    if (!valid) {
        return NULL;
    }
    storage[strcspn(storage, "\r\n")] = '\0';
    return *storage ? storage : NULL;
}
