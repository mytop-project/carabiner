#include "caller_rules.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_ENTRIES 256
#define SILENCE_AFTER 2

#define FILE_ID_MAX 96

struct entry {
    char exe[256];
    bool always[CALL_COUNT];             // a stored always-rule per call
    char file_id[CALL_COUNT][FILE_ID_MAX]; // which file the person approved, for each always-rule
    int refused;                         // refusals this session, across all calls
};

// Identifies the file on disk: device, inode, size and change time. An update or any rewrite changes it. Empty when
// the file cannot be read, in which case nothing about it can be kept across sessions.
static void file_id_of(const char *exe, char out[FILE_ID_MAX]) {
    struct stat st;
    out[0] = '\0';
    if (!exe || exe[0] != '/' || stat(exe, &st) != 0) return;
    snprintf(out, FILE_ID_MAX, "%llx:%llx:%llx:%lld.%09ld", (unsigned long long)st.st_dev,
        (unsigned long long)st.st_ino, (unsigned long long)st.st_size, (long long)st.st_ctim.tv_sec,
        (long)st.st_ctim.tv_nsec);
}

struct caller_rules {
    struct entry entries[MAX_ENTRIES];
    size_t count;
};

struct caller_rules *caller_rules_create(void) {
    return calloc(1, sizeof(struct caller_rules));
}

void caller_rules_free(struct caller_rules *rules) {
    free(rules);
}

bool caller_call_allows_always(enum caller_call call) {
    return call == CALL_SHORTCUT_FOREIGN || call == CALL_INHIBIT_LONG || call == CALL_BLOCK_SHORTCUTS;
}

static struct entry *find(struct caller_rules *rules, const char *exe) {
    for (size_t i = 0; i < rules->count; i++) {
        if (strcmp(rules->entries[i].exe, exe) == 0) return &rules->entries[i];
    }
    return NULL;
}

static bool usable(const struct caller_identity *caller, enum caller_call call) {
    return caller && caller->exe[0] != '\0' && (int)call >= 0 && (int)call < CALL_COUNT;
}

enum caller_verdict caller_rules_decide(struct caller_rules *rules, const struct caller_identity *caller,
        enum caller_call call) {
    if (!usable(caller, call)) return VERDICT_DENY; // no identity: nothing to name in a prompt, nothing to remember
    const struct entry *entry = find(rules, caller->exe);
    if (!entry) return VERDICT_ASK;
    if (entry->refused >= SILENCE_AFTER) return VERDICT_SILENT_DENY;
    if (entry->always[call]) {
        // The rule covers the file the person approved; a program replaced on disk since is asked again.
        char now[FILE_ID_MAX];
        file_id_of(caller->exe, now);
        if (strcmp(now, entry->file_id[call]) == 0) return VERDICT_ALLOW;
    }
    return VERDICT_ASK;
}

void caller_rules_record(struct caller_rules *rules, const struct caller_identity *caller, enum caller_call call,
        enum caller_answer answer) {
    if (!usable(caller, call)) return;
    struct entry *entry = find(rules, caller->exe);
    if (!entry) {
        if (rules->count >= MAX_ENTRIES) return; // full: later programs are asked every time, never remembered
        entry = &rules->entries[rules->count++];
        memset(entry, 0, sizeof(*entry));
        snprintf(entry->exe, sizeof(entry->exe), "%s", caller->exe);
    }
    if (answer == ANSWER_DENY) {
        entry->refused++;
    } else if (answer == ANSWER_ALLOW_ALWAYS && caller_call_allows_always(call)) {
        entry->always[call] = true;
        file_id_of(caller->exe, entry->file_id[call]);
    }
    // Allow-once changes nothing stored: the next call asks again.
}

bool caller_rules_revoke(struct caller_rules *rules, const char *exe, enum caller_call call) {
    struct entry *entry = find(rules, exe);
    if (!entry || (int)call < 0 || (int)call >= CALL_COUNT || !entry->always[call]) return false;
    entry->always[call] = false;
    return true;
}

size_t caller_rules_count(const struct caller_rules *rules) {
    return rules->count;
}

static const char *const call_names[CALL_COUNT] = {
    [CALL_SHORTCUT_FOREIGN] = "shortcut-foreign",
    [CALL_INHIBIT_LONG] = "inhibit-long",
    [CALL_ENVIRONMENT] = "environment",
    [CALL_DISPLAY] = "display",
    [CALL_BLOCK_SHORTCUTS] = "block-shortcuts",
};

const char *caller_call_name(enum caller_call call) {
    return (int)call >= 0 && call < CALL_COUNT ? call_names[call] : "";
}

bool caller_call_from_name(const char *name, enum caller_call *out) {
    for (int i = 0; name && i < CALL_COUNT; i++) {
        if (strcmp(name, call_names[i]) == 0) {
            *out = (enum caller_call)i;
            return true;
        }
    }
    return false;
}

void caller_rules_foreach_always(const struct caller_rules *rules, caller_rules_fn fn, void *data) {
    for (size_t i = 0; i < rules->count; i++) {
        for (int c = 0; c < CALL_COUNT; c++) {
            if (rules->entries[i].always[c]) fn(data, rules->entries[i].exe, (enum caller_call)c);
        }
    }
}

#define FILE_HEADER "# carabiner caller rules v1\n"

static bool plain_text(const char *value) {
    return value && !strpbrk(value, "\t\n\r");
}

bool caller_rules_save(const struct caller_rules *rules, const char *path) {
    if (!rules || !path || !*path) return false;
    char dir[4096];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        // Create the directory and its parents, private to this user.
        for (char *p = dir + 1; *p; p++) {
            if (*p != '/') continue;
            *p = '\0';
            if (mkdir(dir, 0700) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
        if (mkdir(dir, 0700) != 0 && errno != EEXIST) return false;
    }
    char temp[4200];
    snprintf(temp, sizeof(temp), "%s.new", path);
    FILE *file = fopen(temp, "w");
    if (!file) return false;
    bool ok = fputs(FILE_HEADER, file) >= 0;
    for (size_t i = 0; ok && i < rules->count; i++) {
        const struct entry *entry = &rules->entries[i];
        if (!plain_text(entry->exe) || entry->exe[0] != '/') continue;
        for (int c = 0; ok && c < CALL_COUNT; c++) {
            if (!entry->always[c] || !entry->file_id[c][0] || !caller_call_allows_always((enum caller_call)c)) continue;
            ok = fprintf(file, "always\t%s\t%s\t%s\n", call_names[c], entry->file_id[c], entry->exe) > 0;
        }
    }
    ok = fflush(file) == 0 && fsync(fileno(file)) == 0 && ok;
    ok = fclose(file) == 0 && ok;
    if (!ok || rename(temp, path) != 0) {
        unlink(temp);
        return false;
    }
    return true;
}

size_t caller_rules_load(struct caller_rules *rules, const char *path) {
    if (!rules || !path) return 0;
    FILE *file = fopen(path, "r");
    if (!file) return 0;
    char line[1024];
    size_t loaded = 0;
    if (!fgets(line, sizeof(line), file) || strcmp(line, FILE_HEADER) != 0) {
        fclose(file);
        return 0;
    }
    while (fgets(line, sizeof(line), file)) {
        char *end = strchr(line, '\n');
        if (!end) break; // cut off: stop rather than guess
        *end = '\0';
        char *kind = strtok(line, "\t"), *name = strtok(NULL, "\t"), *id = strtok(NULL, "\t"),
             *exe = strtok(NULL, "");
        enum caller_call call;
        if (!kind || strcmp(kind, "always") != 0 || !caller_call_from_name(name, &call)
                || !caller_call_allows_always(call) || !id || !exe || exe[0] != '/' || strlen(exe) >= 256
                || strlen(id) >= FILE_ID_MAX) continue;
        // Only a rule for the very file that was approved survives; an updated or replaced program is asked again.
        char now[FILE_ID_MAX];
        file_id_of(exe, now);
        if (!now[0] || strcmp(now, id) != 0) continue;
        struct entry *entry = find(rules, exe);
        if (!entry) {
            if (rules->count >= MAX_ENTRIES) break;
            entry = &rules->entries[rules->count++];
            memset(entry, 0, sizeof(*entry));
            snprintf(entry->exe, sizeof(entry->exe), "%s", exe);
        }
        entry->always[call] = true;
        snprintf(entry->file_id[call], FILE_ID_MAX, "%s", id);
        loaded++;
    }
    fclose(file);
    return loaded;
}
