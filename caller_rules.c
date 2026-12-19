#include "caller_rules.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ENTRIES 256
#define SILENCE_AFTER 2

struct entry {
    char exe[256];
    bool always[CALL_COUNT]; // a stored always-rule per call
    int refused;             // refusals this session, across all calls
};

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
    if (entry->always[call]) return VERDICT_ALLOW;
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
