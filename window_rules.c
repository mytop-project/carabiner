#include "window_rules.h"

#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "kconfig_file.h"

#define WINDOW_RULES_MAX 256

static bool text(const char *file, const char *group, const char *key, char *out, size_t size) {
    return kconfig_text_value(file, group, key, out, size);
}

static bool read_bool_value(const char *file, const char *group, const char *key, bool fallback) {
    char value[32];
    if (!text(file, group, key, value, sizeof(value))) return fallback;
    if (!strcasecmp(value, "true") || !strcasecmp(value, "on") || !strcasecmp(value, "yes") || !strcmp(value, "1")) {
        return true;
    }
    if (!strcasecmp(value, "false") || !strcasecmp(value, "off") || !strcasecmp(value, "no") || !strcmp(value, "0")) {
        return false;
    }
    return fallback;
}

static long read_long(const char *file, const char *group, const char *key, long fallback) {
    char value[32];
    if (!text(file, group, key, value, sizeof(value))) return fallback;
    char *end = NULL;
    const long number = strtol(value, &end, 10);
    return end != value && !*end ? number : fallback;
}

static enum window_rule_policy read_policy(const char *file, const char *group, const char *key) {
    const long value = read_long(file, group, key, WINDOW_RULE_UNUSED);
    return value >= WINDOW_RULE_UNUSED && value <= WINDOW_RULE_FORCE_TEMPORARILY
        ? (enum window_rule_policy)value : WINDOW_RULE_UNUSED;
}

static enum window_rule_match read_match(const char *file, const char *group, const char *key) {
    const long value = read_long(file, group, key, WINDOW_MATCH_UNIMPORTANT);
    return value >= WINDOW_MATCH_UNIMPORTANT && value <= WINDOW_MATCH_REGEX
        ? (enum window_rule_match)value : WINDOW_MATCH_UNIMPORTANT;
}

static void read_bool_rule(const char *file, const char *group, const char *key, struct window_rule_bool *out) {
    char rule_key[64];
    snprintf(rule_key, sizeof(rule_key), "%srule", key);
    out->policy = read_policy(file, group, rule_key);
    out->value = read_bool_value(file, group, key, false);
}

// A KConfig Point or Size: "x,y".
static void read_point_rule(const char *file, const char *group, const char *key, struct window_rule_point *out) {
    char rule_key[64], value[64];
    snprintf(rule_key, sizeof(rule_key), "%srule", key);
    out->policy = read_policy(file, group, rule_key);
    int x, y;
    char tail;
    if (text(file, group, key, value, sizeof(value)) && sscanf(value, "%d,%d%c", &x, &y, &tail) == 2) {
        out->x = x;
        out->y = y;
    } else {
        // KWin treats a missing or broken value as no setting.
        out->policy = WINDOW_RULE_UNUSED;
    }
}

static void *compile(const char *pattern) {
    regex_t *regex = calloc(1, sizeof(*regex));
    if (!regex) return NULL;
    if (regcomp(regex, pattern, REG_EXTENDED | REG_NOSUB) != 0) {
        free(regex);
        return NULL;
    }
    return regex;
}

static void parse_rule(const char *file, const char *group, struct window_rule *rule) {
    memset(rule, 0, sizeof(*rule));
    snprintf(rule->id, sizeof(rule->id), "%s", group);
    if (!text(file, group, "Description", rule->description, sizeof(rule->description))) {
        text(file, group, "description", rule->description, sizeof(rule->description));
    }
    rule->enabled = read_bool_value(file, group, "Enabled", true);
    text(file, group, "wmclass", rule->wmclass, sizeof(rule->wmclass));
    rule->wmclass_match = read_match(file, group, "wmclassmatch");
    rule->wmclass_complete = read_bool_value(file, group, "wmclasscomplete", false);
    text(file, group, "title", rule->title, sizeof(rule->title));
    rule->title_match = read_match(file, group, "titlematch");
    rule->types = (uint32_t)read_long(file, group, "types", (long)WINDOW_TYPE_ALL_MASK);
    read_point_rule(file, group, "position", &rule->position);
    read_point_rule(file, group, "size", &rule->size);
    read_point_rule(file, group, "minsize", &rule->minsize);
    read_point_rule(file, group, "maxsize", &rule->maxsize);
    rule->screen.policy = read_policy(file, group, "screenrule");
    rule->screen.value = (int)read_long(file, group, "screen", 0);
    read_bool_rule(file, group, "maximizehoriz", &rule->maximize_horizontal);
    read_bool_rule(file, group, "maximizevert", &rule->maximize_vertical);
    read_bool_rule(file, group, "minimize", &rule->minimize);
    read_bool_rule(file, group, "fullscreen", &rule->fullscreen);
    read_bool_rule(file, group, "above", &rule->above);
    read_bool_rule(file, group, "below", &rule->below);
    read_bool_rule(file, group, "skiptaskbar", &rule->skip_taskbar);
    read_bool_rule(file, group, "skippager", &rule->skip_pager);
    read_bool_rule(file, group, "skipswitcher", &rule->skip_switcher);
    read_bool_rule(file, group, "noborder", &rule->no_border);
    read_bool_rule(file, group, "acceptfocus", &rule->accept_focus);
    read_bool_rule(file, group, "closeable", &rule->closeable);
    text(file, group, "desktops", rule->desktops, sizeof(rule->desktops));
    rule->desktops_policy = read_policy(file, group, "desktopsrule");
    if (rule->wmclass_match == WINDOW_MATCH_REGEX) rule->wmclass_regex = compile(rule->wmclass);
    if (rule->title_match == WINDOW_MATCH_REGEX) rule->title_regex = compile(rule->title);
}

bool window_rules_parse(const char *file, struct window_rules *out) {
    out->rules = NULL;
    out->count = 0;
    if (!file || !*file) return true;
    char list[8192];
    char groups[WINDOW_RULES_MAX][64];
    size_t count = 0;
    if (text(file, "General", "rules", list, sizeof(list)) && list[0]) {
        // [General] rules=<id>,<id>,... (a KConfig string list; ids are UUIDs or plain numbers).
        char *save = NULL;
        for (char *id = strtok_r(list, ",", &save); id && count < WINDOW_RULES_MAX; id = strtok_r(NULL, ",", &save)) {
            while (*id == ' ') id++;
            if (!*id) continue;
            snprintf(groups[count++], sizeof(groups[0]), "%s", id);
        }
    } else {
        // Older files: [General] count=N with groups "1".."N".
        const long legacy = read_long(file, "General", "count", 0);
        for (long i = 1; i <= legacy && count < WINDOW_RULES_MAX; i++) {
            snprintf(groups[count++], sizeof(groups[0]), "%ld", i);
        }
    }
    if (count == 0) return true;
    out->rules = calloc(count, sizeof(*out->rules));
    if (!out->rules) return false;
    for (size_t i = 0; i < count; i++) {
        parse_rule(file, groups[i], &out->rules[out->count++]);
    }
    return true;
}

void window_rules_free(struct window_rules *rules) {
    for (size_t i = 0; i < rules->count; i++) {
        if (rules->rules[i].wmclass_regex) {
            regfree(rules->rules[i].wmclass_regex);
            free(rules->rules[i].wmclass_regex);
        }
        if (rules->rules[i].title_regex) {
            regfree(rules->rules[i].title_regex);
            free(rules->rules[i].title_regex);
        }
    }
    free(rules->rules);
    rules->rules = NULL;
    rules->count = 0;
}

static bool match_string(enum window_rule_match kind, const char *pattern, const void *regex, const char *value) {
    if (kind == WINDOW_MATCH_UNIMPORTANT) return true;
    if (!value) value = "";
    switch (kind) {
    case WINDOW_MATCH_EXACT:
        return !strcmp(pattern, value);
    case WINDOW_MATCH_SUBSTRING:
        return strstr(value, pattern) != NULL;
    case WINDOW_MATCH_REGEX:
        // A pattern that does not compile matches nothing (QRegularExpression's invalid pattern never matches).
        return regex && regexec(regex, value, 0, NULL, 0) == 0;
    default:
        return true;
    }
}

bool window_rule_matches(const struct window_rule *rule, const struct window_rule_subject *subject) {
    if (!rule->enabled) return false;
    // Rules::matchType: an unknown type matches as Normal.
    if (rule->types != WINDOW_TYPE_ALL_MASK) {
        const uint32_t type = subject->type_mask ? subject->type_mask : WINDOW_TYPE_NORMAL_MASK;
        if (!(type & rule->types)) return false;
    }
    if (rule->wmclass_match != WINDOW_MATCH_UNIMPORTANT) {
        const char *class = subject->resource_class ? subject->resource_class : "";
        const char *name = subject->resource_name ? subject->resource_name : "";
        char complete[2 * WINDOW_RULE_TEXT_MAX + 2];
        const char *value = class;
        if (rule->wmclass_complete) {
            snprintf(complete, sizeof(complete), "%s %s", name, class);
            value = complete;
        }
        if (!match_string(rule->wmclass_match, rule->wmclass, rule->wmclass_regex, value)) return false;
    }
    return match_string(rule->title_match, rule->title, rule->title_regex, subject->title);
}

// Rules::checkSetRule and checkForceRule.
static bool takes_effect(enum window_rule_policy policy, bool initial) {
    if (policy <= WINDOW_RULE_DONT_AFFECT) return false;
    return policy == WINDOW_RULE_FORCE || policy == WINDOW_RULE_APPLY_NOW || policy == WINDOW_RULE_FORCE_TEMPORARILY
        || initial;
}

static bool forces(enum window_rule_policy policy) {
    return policy == WINDOW_RULE_FORCE || policy == WINDOW_RULE_FORCE_TEMPORARILY;
}

// The first matching rule with any setting for a property decides it; DontAffect also stops the search.
static void decide_bool(const struct window_rule_bool *rule, bool initial, struct window_rule_decision_bool *out,
        bool *stopped) {
    if (*stopped || rule->policy == WINDOW_RULE_UNUSED) return;
    *stopped = true;
    if (takes_effect(rule->policy, initial)) {
        out->set = true;
        out->value = rule->value;
        out->force = forces(rule->policy);
    }
}

static void decide_point(const struct window_rule_point *rule, bool initial, struct window_rule_decision_point *out,
        bool *stopped) {
    if (*stopped || rule->policy == WINDOW_RULE_UNUSED) return;
    *stopped = true;
    if (takes_effect(rule->policy, initial)) {
        out->set = true;
        out->x = rule->x;
        out->y = rule->y;
        out->force = forces(rule->policy);
    }
}

void window_rules_evaluate(const struct window_rules *rules, const struct window_rule_subject *subject, bool initial,
        struct window_rules_decision *out) {
    memset(out, 0, sizeof(*out));
    struct {
        bool position, size, minsize, maxsize, screen, maximize_horizontal, maximize_vertical, minimize, fullscreen,
            above, below, skip_taskbar, skip_pager, skip_switcher, no_border, accept_focus, closeable, desktops;
    } stopped = {0};
    for (size_t i = 0; i < rules->count; i++) {
        const struct window_rule *rule = &rules->rules[i];
        if (!window_rule_matches(rule, subject)) continue;
        decide_point(&rule->position, initial, &out->position, &stopped.position);
        decide_point(&rule->size, initial, &out->size, &stopped.size);
        decide_point(&rule->minsize, initial, &out->minsize, &stopped.minsize);
        decide_point(&rule->maxsize, initial, &out->maxsize, &stopped.maxsize);
        if (!stopped.screen && rule->screen.policy != WINDOW_RULE_UNUSED) {
            stopped.screen = true;
            if (takes_effect(rule->screen.policy, initial)) {
                out->screen = (struct window_rule_decision_int){
                    .set = true, .force = forces(rule->screen.policy), .value = rule->screen.value,
                };
            }
        }
        decide_bool(&rule->maximize_horizontal, initial, &out->maximize_horizontal, &stopped.maximize_horizontal);
        decide_bool(&rule->maximize_vertical, initial, &out->maximize_vertical, &stopped.maximize_vertical);
        decide_bool(&rule->minimize, initial, &out->minimize, &stopped.minimize);
        decide_bool(&rule->fullscreen, initial, &out->fullscreen, &stopped.fullscreen);
        decide_bool(&rule->above, initial, &out->above, &stopped.above);
        decide_bool(&rule->below, initial, &out->below, &stopped.below);
        decide_bool(&rule->skip_taskbar, initial, &out->skip_taskbar, &stopped.skip_taskbar);
        decide_bool(&rule->skip_pager, initial, &out->skip_pager, &stopped.skip_pager);
        decide_bool(&rule->skip_switcher, initial, &out->skip_switcher, &stopped.skip_switcher);
        decide_bool(&rule->no_border, initial, &out->no_border, &stopped.no_border);
        decide_bool(&rule->accept_focus, initial, &out->accept_focus, &stopped.accept_focus);
        decide_bool(&rule->closeable, initial, &out->closeable, &stopped.closeable);
        if (!stopped.desktops && rule->desktops_policy != WINDOW_RULE_UNUSED) {
            stopped.desktops = true;
            if (takes_effect(rule->desktops_policy, initial)) {
                out->desktops = (struct window_rule_decision_desktops){
                    .set = true, .force = forces(rule->desktops_policy), .ids = rule->desktops,
                };
            }
        }
    }
}
