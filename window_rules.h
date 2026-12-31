// Window rules as KWin keeps them in kwinrulesrc (tracker #1017, piece E, item K10).
//
// Pure parsing, matching and evaluation; main.c applies the result to its windows. Follows KWin v6.8.4:
// rulesettings.kcfg (keys and defaults), rulebooksettings.cpp ([General] rules=), rules.h (rule and match
// kinds), rules.cpp (Rules::match, matchType, matchWMClass, matchTitle, checkSetRule, checkForceRule, and the
// first-matching-rule-decides order of WindowRules).
//
// Differences from KWin, kept on purpose: regular expressions are POSIX extended (regex.h), not PCRE; a
// Wayland window's class and name are both its app id.
#ifndef MYTOP_WINDOW_RULES_H
#define MYTOP_WINDOW_RULES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Rules::Unused .. ForceTemporarily, as stored in the file.
enum window_rule_policy {
    WINDOW_RULE_UNUSED = 0,
    WINDOW_RULE_DONT_AFFECT = 1,
    WINDOW_RULE_FORCE = 2,
    WINDOW_RULE_APPLY = 3,
    WINDOW_RULE_REMEMBER = 4,
    WINDOW_RULE_APPLY_NOW = 5,
    WINDOW_RULE_FORCE_TEMPORARILY = 6,
};

// Rules::StringMatch.
enum window_rule_match {
    WINDOW_MATCH_UNIMPORTANT = 0,
    WINDOW_MATCH_EXACT = 1,
    WINDOW_MATCH_SUBSTRING = 2,
    WINDOW_MATCH_REGEX = 3,
};

// KWin's WindowTypeMask bits used here (effect/globals.h).
#define WINDOW_TYPE_NORMAL_MASK (1u << 0)
#define WINDOW_TYPE_DIALOG_MASK (1u << 5)
#define WINDOW_TYPE_UTILITY_MASK (1u << 8)
#define WINDOW_TYPE_ALL_MASK 0xffffffffu

#define WINDOW_RULE_TEXT_MAX 256

struct window_rule_bool {
    bool value;
    enum window_rule_policy policy;
};
struct window_rule_point {
    int x, y;
    enum window_rule_policy policy;
};
struct window_rule_int {
    int value;
    enum window_rule_policy policy;
};

struct window_rule {
    char id[64];                     // the group name in kwinrulesrc
    char description[WINDOW_RULE_TEXT_MAX];
    bool enabled;
    char wmclass[WINDOW_RULE_TEXT_MAX];
    enum window_rule_match wmclass_match;
    bool wmclass_complete;           // match "name class" instead of the class alone
    char title[WINDOW_RULE_TEXT_MAX];
    enum window_rule_match title_match;
    uint32_t types;                  // WINDOW_TYPE_*_MASK; all types by default
    struct window_rule_point position, size, minsize, maxsize; // size: x is the width, y the height
    struct window_rule_int screen;
    struct window_rule_bool maximize_horizontal, maximize_vertical, minimize, fullscreen;
    struct window_rule_bool above, below, skip_taskbar, skip_pager, skip_switcher, no_border;
    struct window_rule_bool accept_focus, closeable;
    char desktops[WINDOW_RULE_TEXT_MAX]; // desktop ids, comma-separated; empty: every desktop
    enum window_rule_policy desktops_policy;
    // Compiled once on parse when the match kind is a regular expression; NULL otherwise.
    void *wmclass_regex, *title_regex;
};

struct window_rules {
    struct window_rule *rules;
    size_t count;
};

// Reads kwinrulesrc text. Rules come in the order [General] rules= lists them. NULL or empty text gives no
// rules. Returns false only when memory runs out (`out` is then empty).
bool window_rules_parse(const char *text, struct window_rules *out);
void window_rules_free(struct window_rules *rules);

struct window_rule_subject {
    const char *resource_class; // app id
    const char *resource_name;  // app id too, for a Wayland window
    const char *title;
    uint32_t type_mask;         // one WINDOW_TYPE_*_MASK bit
};

bool window_rule_matches(const struct window_rule *rule, const struct window_rule_subject *subject);

// What the rules decide for one window. Each property comes from the first matching rule that sets it
// (Rules::checkSetStop), and `force` tells whether that rule forces it.
struct window_rule_decision_bool {
    bool set, value, force;
};
struct window_rule_decision_point {
    bool set, force;
    int x, y;
};
struct window_rule_decision_int {
    bool set, force;
    int value;
};
// Desktops (Rules::applyDesktops): `ids` points into the rule (valid while the rules are), comma-separated
// desktop ids; an empty list means every desktop. Ids of desktops that no longer exist are dropped by the caller.
struct window_rule_decision_desktops {
    bool set, force;
    const char *ids;
};
struct window_rules_decision {
    struct window_rule_decision_point position, size, minsize, maxsize;
    struct window_rule_decision_desktops desktops;
    struct window_rule_decision_int screen;
    struct window_rule_decision_bool maximize_horizontal, maximize_vertical, minimize, fullscreen;
    struct window_rule_decision_bool above, below, skip_taskbar, skip_pager, skip_switcher, no_border;
    struct window_rule_decision_bool accept_focus, closeable;
};

// `initial` is true when the window first maps: Apply and Remember take effect only then (checkSetRule), while
// Force, ApplyNow and ForceTemporarily take effect at any time.
void window_rules_evaluate(const struct window_rules *rules, const struct window_rule_subject *subject, bool initial,
    struct window_rules_decision *out);

// Lifecycle (tracker #1040, item 02): what KWin writes back to kwinrulesrc as windows come and go.

// True when an enabled rule matches on the title, so a title change calls for evaluating again (Rules::matchTitle).
bool window_rules_match_titles(const struct window_rules *rules);
// True when any rule has a setting with this policy.
bool window_rules_have_policy(const struct window_rules *rules, enum window_rule_policy policy);

// What a window is like now, for Remember settings (Rules::update).
struct window_rule_state {
    bool has_position;      // false: not stored (fullscreen, maximized, or unknown)
    int x, y;
    bool has_size;
    int width, height;
    int screen;             // KWin's screen number, or -1 when unknown
    bool maximize_horizontal, maximize_vertical, minimize, fullscreen;
    bool above, below, skip_taskbar, no_border;
    const char *desktops;   // comma-separated desktop ids, or NULL when unknown
};

// Rules::update: every matching rule's Remember settings take the window's current values. Returns the new
// kwinrulesrc text (free it), or NULL when nothing changed. Other lines are kept as they are.
char *window_rules_remember(const char *text, const struct window_rules *rules,
    const struct window_rule_subject *subject, const struct window_rule_state *state);

// RuleBook::discardUsed after rules acted on a window: ApplyNow settings of matching rules become Unused (the key is
// removed, as KConfig writes a default), and with `withdrawn` (the window closed) ForceTemporarily settings too. A
// rule this leaves with no setting at all is removed, with its id, from [General]. Returns the new text (free it), or
// NULL when nothing changed.
char *window_rules_discard_used(const char *text, const struct window_rules *rules,
    const struct window_rule_subject *subject, bool withdrawn);

#endif
