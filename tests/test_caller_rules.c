// The rules behind the trusted prompt: who is asked, what is remembered, and who is silenced.

#include <stdio.h>
#include <string.h>

#include "caller_rules.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static struct caller_identity program(const char *exe) {
    struct caller_identity c = {.uid = 1000, .pid = 4242};
    snprintf(c.exe, sizeof(c.exe), "%s", exe);
    return c;
}

int main(void) {
    struct caller_rules *rules = caller_rules_create();
    struct caller_identity a = program("/usr/bin/a"), b = program("/usr/bin/b"), nobody = program("");

    // A program never seen before is asked.
    CHECK(caller_rules_decide(rules, &a, CALL_SHORTCUT_FOREIGN) == VERDICT_ASK);
    // A program with no readable executable (replaced on disk, unreadable) is refused without a prompt.
    CHECK(caller_rules_decide(rules, &nobody, CALL_SHORTCUT_FOREIGN) == VERDICT_DENY);

    // Allow once changes nothing stored.
    caller_rules_record(rules, &a, CALL_SHORTCUT_FOREIGN, ANSWER_ALLOW_ONCE);
    CHECK(caller_rules_decide(rules, &a, CALL_SHORTCUT_FOREIGN) == VERDICT_ASK);

    // Allow always is kept for a call that permits it, and only for that call and that program.
    caller_rules_record(rules, &a, CALL_SHORTCUT_FOREIGN, ANSWER_ALLOW_ALWAYS);
    CHECK(caller_rules_decide(rules, &a, CALL_SHORTCUT_FOREIGN) == VERDICT_ALLOW);
    CHECK(caller_rules_decide(rules, &a, CALL_INHIBIT_LONG) == VERDICT_ASK);
    CHECK(caller_rules_decide(rules, &b, CALL_SHORTCUT_FOREIGN) == VERDICT_ASK);

    // Blocking every global shortcut may be remembered, like registering one.
    CHECK(caller_call_allows_always(CALL_BLOCK_SHORTCUTS));

    // Display, lock and container calls are allow-once only: "always" is not kept.
    CHECK(!caller_call_allows_always(CALL_DISPLAY));
    CHECK(!caller_call_allows_always(CALL_ENVIRONMENT));
    caller_rules_record(rules, &a, CALL_ENVIRONMENT, ANSWER_ALLOW_ALWAYS);
    CHECK(caller_rules_decide(rules, &a, CALL_ENVIRONMENT) == VERDICT_ASK);

    // A program replaced on disk is a different program: the rule for the old file does not follow it.
    struct caller_identity replaced = program("");
    CHECK(caller_rules_decide(rules, &replaced, CALL_SHORTCUT_FOREIGN) == VERDICT_DENY);

    // Revoking removes exactly that rule.
    CHECK(caller_rules_revoke(rules, "/usr/bin/a", CALL_SHORTCUT_FOREIGN));
    CHECK(!caller_rules_revoke(rules, "/usr/bin/a", CALL_SHORTCUT_FOREIGN));
    CHECK(caller_rules_decide(rules, &a, CALL_SHORTCUT_FOREIGN) == VERDICT_ASK);

    // Refused twice: silenced for every call, and an always-rule no longer applies.
    caller_rules_record(rules, &a, CALL_SHORTCUT_FOREIGN, ANSWER_ALLOW_ALWAYS);
    caller_rules_record(rules, &a, CALL_INHIBIT_LONG, ANSWER_DENY);
    CHECK(caller_rules_decide(rules, &a, CALL_INHIBIT_LONG) == VERDICT_ASK);
    caller_rules_record(rules, &a, CALL_INHIBIT_LONG, ANSWER_DENY);
    CHECK(caller_rules_decide(rules, &a, CALL_INHIBIT_LONG) == VERDICT_SILENT_DENY);
    CHECK(caller_rules_decide(rules, &a, CALL_SHORTCUT_FOREIGN) == VERDICT_SILENT_DENY);
    CHECK(caller_rules_decide(rules, &b, CALL_INHIBIT_LONG) == VERDICT_ASK); // others are unaffected

    // The table is bounded: past the limit programs are asked every time and never remembered.
    char name[64];
    for (int i = 0; i < 400; i++) {
        snprintf(name, sizeof(name), "/usr/bin/p%d", i);
        struct caller_identity p = program(name);
        caller_rules_record(rules, &p, CALL_SHORTCUT_FOREIGN, ANSWER_ALLOW_ALWAYS);
    }
    CHECK(caller_rules_count(rules) <= 256);
    struct caller_identity late = program("/usr/bin/p399");
    CHECK(caller_rules_decide(rules, &late, CALL_SHORTCUT_FOREIGN) == VERDICT_ASK);

    caller_rules_free(rules);
    return failures ? 1 : 0;
}
