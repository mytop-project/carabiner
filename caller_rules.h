// The allow rules behind the trusted prompt (tracker issue 1004, step 2c). This module only decides: it does not draw
// anything and does not read the bus. Given who is calling (caller_identity.h) and which kind of call it is, it says
// allow, deny, or ask the person. The prompt surface in the compositor asks, then records the answer here.
//
// Rules, as proposed in the issue:
//  - a program is its executable path; a program whose file was replaced has no identity and is refused without a prompt;
//  - "allow always" is kept only for calls that are not destructive; display, lock and container calls are allow-once;
//  - a program refused twice in a session is silenced: its calls fail at once and never prompt again, so it cannot
//    wear the person down into clicking Allow.
#ifndef MYTOP_CALLER_RULES_H
#define MYTOP_CALLER_RULES_H

#include <stdbool.h>
#include <stddef.h>

#include "caller_identity.h"

enum caller_call {
    CALL_SHORTCUT_FOREIGN, // registering a global shortcut outside the program's own component
    CALL_INHIBIT_LONG,     // idle or sleep inhibition beyond the time limit
    CALL_ENVIRONMENT,      // asking a container or environment to start or share a resource
    CALL_DISPLAY,          // a display change
    CALL_BLOCK_SHORTCUTS,  // switching global shortcuts off for everyone
    CALL_COUNT
};

enum caller_answer { ANSWER_DENY, ANSWER_ALLOW_ONCE, ANSWER_ALLOW_ALWAYS };

enum caller_verdict {
    VERDICT_ALLOW,       // a stored always-rule covers it
    VERDICT_ASK,         // show the prompt
    VERDICT_DENY,        // refuse now, no prompt (unknown program, or a rule says no)
    VERDICT_SILENT_DENY  // refused twice already: refuse without a prompt and without noise
};

struct caller_rules;

struct caller_rules *caller_rules_create(void);
void caller_rules_free(struct caller_rules *rules);

// False for calls that may only ever be allowed once.
bool caller_call_allows_always(enum caller_call call);

enum caller_verdict caller_rules_decide(struct caller_rules *rules, const struct caller_identity *caller,
    enum caller_call call);

// Records the person's answer. An "always" answer for a call that does not allow it is kept as allow-once, and the
// number of refusals for a program counts toward its silence.
void caller_rules_record(struct caller_rules *rules, const struct caller_identity *caller, enum caller_call call,
    enum caller_answer answer);

// Forgets one always-rule (the person revoked it in Settings). Returns true when one was removed.
bool caller_rules_revoke(struct caller_rules *rules, const char *exe, enum caller_call call);

size_t caller_rules_count(const struct caller_rules *rules);

// Stable names for calls, used in the saved file and on the bus: "shortcut-foreign", "inhibit-long", "environment",
// "display", "block-shortcuts".
const char *caller_call_name(enum caller_call call);
bool caller_call_from_name(const char *name, enum caller_call *out);

// Visits every always-rule.
typedef void (*caller_rules_fn)(void *data, const char *exe, enum caller_call call);
void caller_rules_foreach_always(const struct caller_rules *rules, caller_rules_fn fn, void *data);

// Keeping always-rules across sessions. Each rule is saved with the identity of the file the person approved
// (device, inode, size, change time) and loaded only while that file is unchanged, so an updated or replaced program
// is asked again. Only calls that allow "always" are ever saved or loaded. The file sits in the compositor's state
// directory, which any program of the same user can still write; that is why only non-destructive calls can be kept.
// Save writes a new file and renames it into place, creating the directory (0700) if needed.
bool caller_rules_save(const struct caller_rules *rules, const char *path);
// Returns the number of rules loaded.
size_t caller_rules_load(struct caller_rules *rules, const char *path);

#endif
