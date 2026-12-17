#include "battery_guard.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void battery_guard_default_config(struct battery_guard_config *config) {
    config->low_level = BATTERY_GUARD_DEFAULT_LOW;
    config->critical_level = BATTERY_GUARD_DEFAULT_CRITICAL;
    config->action = BATTERY_ACTION_AUTO;
}

void battery_guard_parse_config(const char *text, struct battery_guard_config *config) {
    bool in_group = false;
    const char *line = text;
    while (line && *line) {
        const char *end = strchr(line, '\n');
        size_t length = end ? (size_t)(end - line) : strlen(line);
        char buffer[256];
        if (length >= sizeof(buffer)) length = sizeof(buffer) - 1;
        memcpy(buffer, line, length);
        buffer[length] = '\0';
        if (buffer[0] == '[') {
            in_group = !strcmp(buffer, "[BatteryManagement]");
        } else if (in_group) {
            char *equals = strchr(buffer, '=');
            if (equals) {
                *equals = '\0';
                char *endp = NULL;
                long value = strtol(equals + 1, &endp, 10);
                if (endp != equals + 1 && value >= 0 && value <= 1000) {
                    if (!strcmp(buffer, "BatteryLowLevel") && value <= 100) config->low_level = (int)value;
                    else if (!strcmp(buffer, "BatteryCriticalLevel") && value <= 100) config->critical_level = (int)value;
                    else if (!strcmp(buffer, "BatteryCriticalAction")) config->action = (int)value;
                }
            }
        }
        line = end ? end + 1 : NULL;
    }
    if (config->critical_level > config->low_level) {
        config->critical_level = config->low_level;
    }
}

static bool read_word(const char *directory, const char *file, char *out, size_t size) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s", directory, file);
    FILE *handle = fopen(path, "r");
    if (!handle) return false;
    const bool ok = fgets(out, (int)size, handle) != NULL;
    fclose(handle);
    if (ok) out[strcspn(out, "\n")] = '\0';
    return ok;
}

struct battery_reading battery_guard_read(const char *root) {
    struct battery_reading reading = {.percent = 100};
    DIR *directory = opendir(root);
    if (!directory) return reading;
    bool mains_online = false, any_discharging = false;
    struct dirent *entry;
    while ((entry = readdir(directory))) {
        if (entry->d_name[0] == '.') continue;
        char supply[PATH_MAX], word[64];
        snprintf(supply, sizeof(supply), "%s/%s", root, entry->d_name);
        if (!read_word(supply, "type", word, sizeof(word))) continue;
        if (!strcmp(word, "Mains") || !strcmp(word, "USB")) {
            if (read_word(supply, "online", word, sizeof(word)) && word[0] == '1') mains_online = true;
            continue;
        }
        if (strcmp(word, "Battery")) continue;
        // Batteries of peripherals (mice, headsets) say Device; they are not ours.
        if (read_word(supply, "scope", word, sizeof(word)) && !strcmp(word, "Device")) continue;
        char capacity[16];
        if (!read_word(supply, "capacity", capacity, sizeof(capacity))) continue;
        const int percent = atoi(capacity);
        if (!reading.present || percent < reading.percent) reading.percent = percent;
        reading.present = true;
        if (read_word(supply, "status", word, sizeof(word)) && !strcmp(word, "Discharging")) any_discharging = true;
    }
    closedir(directory);
    reading.discharging = reading.present && any_discharging && !mains_online;
    return reading;
}

enum battery_guard_event battery_guard_step(struct battery_guard_state *state,
        const struct battery_guard_config *config, struct battery_reading reading, int64_t now) {
    if (!reading.present || !reading.discharging || reading.percent > config->low_level) {
        // Charging, on mains, or recovered: warn again next time.
        if (!reading.present || !reading.discharging || reading.percent > config->low_level + 3) {
            *state = (struct battery_guard_state){0};
        }
        return BATTERY_EVENT_NONE;
    }
    if (reading.percent <= config->critical_level) {
        if (!state->critical_shown) {
            state->critical_shown = true;
            state->low_shown = true;
            state->critical_since = now;
            return BATTERY_EVENT_CRITICAL;
        }
        if (now - state->critical_since >= BATTERY_GUARD_GRACE_SECONDS) {
            state->critical_since = now;   // do not repeat the action every tick
            return BATTERY_EVENT_ACT;
        }
        return BATTERY_EVENT_NONE;
    }
    state->critical_shown = false;
    if (!state->low_shown) {
        state->low_shown = true;
        return BATTERY_EVENT_LOW;
    }
    return BATTERY_EVENT_NONE;
}
