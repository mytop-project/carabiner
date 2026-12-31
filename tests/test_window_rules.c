// Window rules read from kwinrulesrc, matched and decided as KWin does (tracker #1017, piece E, K10).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "window_rules.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

// What KDE's Window Rules page writes: three rules, listed in [General].
static const char *kwinrulesrc =
    "[General]\ncount=3\nrules=a1b2,c3d4,e5f6\n\n"
    "[a1b2]\nDescription=Konsole at the top left\nwmclass=org.kde.konsole\nwmclassmatch=1\n"
    "position=10,20\npositionrule=3\nsize=800,600\nsizerule=2\nabove=true\naboverule=2\n\n"
    "[c3d4]\nDescription=Any Konsole\nwmclass=konsole\nwmclassmatch=2\nposition=500,500\npositionrule=2\n"
    "minimize=true\nminimizerule=3\nbelow=true\nbelowrule=1\n"
    "desktops=0f0e8d0c-1111-4222-8333-944455556666,aa11bb22-cc33-4d44-8e55-ff6677889900\ndesktopsrule=2\n\n"
    "[e5f6]\nDescription=Firefox private windows\nwmclass=firefox\nwmclassmatch=1\ntitle=Private Browsing$\n"
    "titlematch=3\nfullscreen=true\nfullscreenrule=5\nskiptaskbar=true\nskiptaskbarrule=4\ntypes=1\n"
    "screen=1\nscreenrule=2\nclosable=false\ndesktops=\ndesktopsrule=3\n";

static void test_parse(void) {
    struct window_rules rules;
    CHECK(window_rules_parse(kwinrulesrc, &rules));
    CHECK(rules.count == 3);
    if (rules.count == 3) {
        CHECK(!strcmp(rules.rules[0].id, "a1b2"));
        CHECK(!strcmp(rules.rules[0].description, "Konsole at the top left"));
        CHECK(rules.rules[0].enabled);
        CHECK(rules.rules[0].wmclass_match == WINDOW_MATCH_EXACT);
        CHECK(rules.rules[0].position.policy == WINDOW_RULE_APPLY);
        CHECK(rules.rules[0].position.x == 10 && rules.rules[0].position.y == 20);
        CHECK(rules.rules[0].size.policy == WINDOW_RULE_FORCE && rules.rules[0].size.x == 800);
        CHECK(rules.rules[0].types == WINDOW_TYPE_ALL_MASK);
        CHECK(rules.rules[2].types == WINDOW_TYPE_NORMAL_MASK);
        CHECK(rules.rules[2].title_match == WINDOW_MATCH_REGEX && rules.rules[2].title_regex != NULL);
        CHECK(rules.rules[2].screen.policy == WINDOW_RULE_FORCE && rules.rules[2].screen.value == 1);
    }
    window_rules_free(&rules);
    CHECK(rules.count == 0 && rules.rules == NULL);

    // Older files list rules by number.
    CHECK(window_rules_parse("[General]\ncount=1\n\n[1]\nwmclass=xterm\nwmclassmatch=1\nEnabled=false\n", &rules));
    CHECK(rules.count == 1 && !rules.rules[0].enabled);
    window_rules_free(&rules);
    CHECK(window_rules_parse(NULL, &rules) && rules.count == 0);
    CHECK(window_rules_parse("", &rules) && rules.count == 0);
}

static void test_match(void) {
    struct window_rules rules;
    window_rules_parse(kwinrulesrc, &rules);
    const struct window_rule_subject konsole = {
        .resource_class = "org.kde.konsole", .resource_name = "org.kde.konsole", .title = "~ : bash",
        .type_mask = WINDOW_TYPE_NORMAL_MASK,
    };
    const struct window_rule_subject private_firefox = {
        .resource_class = "firefox", .resource_name = "firefox", .title = "Mozilla Firefox Private Browsing",
        .type_mask = WINDOW_TYPE_NORMAL_MASK,
    };
    const struct window_rule_subject firefox_dialog = {
        .resource_class = "firefox", .resource_name = "firefox", .title = "Save Private Browsing",
        .type_mask = WINDOW_TYPE_DIALOG_MASK,
    };
    CHECK(window_rule_matches(&rules.rules[0], &konsole));
    CHECK(window_rule_matches(&rules.rules[1], &konsole));       // substring
    CHECK(!window_rule_matches(&rules.rules[2], &konsole));
    CHECK(window_rule_matches(&rules.rules[2], &private_firefox));
    CHECK(!window_rule_matches(&rules.rules[2], &firefox_dialog)); // only normal windows
    const struct window_rule_subject nothing = {0};
    CHECK(!window_rule_matches(&rules.rules[0], &nothing));

    // wmclasscomplete matches "name class".
    struct window_rule complete = rules.rules[0];
    complete.wmclass_regex = NULL;
    complete.wmclass_complete = true;
    snprintf(complete.wmclass, sizeof(complete.wmclass), "konsole org.kde.konsole");
    const struct window_rule_subject named = {.resource_class = "org.kde.konsole", .resource_name = "konsole"};
    CHECK(window_rule_matches(&complete, &named));
    window_rules_free(&rules);
}

static void test_evaluate(void) {
    struct window_rules rules;
    window_rules_parse(kwinrulesrc, &rules);
    const struct window_rule_subject konsole = {
        .resource_class = "org.kde.konsole", .resource_name = "org.kde.konsole", .title = "",
        .type_mask = WINDOW_TYPE_NORMAL_MASK,
    };
    struct window_rules_decision d;
    window_rules_evaluate(&rules, &konsole, true, &d);
    // The first rule decides position (Apply) even though the second forces another one.
    CHECK(d.position.set && !d.position.force && d.position.x == 10 && d.position.y == 20);
    CHECK(d.size.set && d.size.force && d.size.x == 800 && d.size.y == 600);
    CHECK(d.above.set && d.above.value && d.above.force);
    CHECK(d.minimize.set && d.minimize.value && !d.minimize.force);
    CHECK(!d.below.set); // DontAffect: decided, with no effect
    CHECK(!d.fullscreen.set && !d.screen.set);
    // Desktops: the second rule forces two desktops by id.
    CHECK(d.desktops.set && d.desktops.force
        && !strcmp(d.desktops.ids, "0f0e8d0c-1111-4222-8333-944455556666,aa11bb22-cc33-4d44-8e55-ff6677889900"));

    // Later evaluations: Apply no longer takes effect; Force still does, and the first rule still decides
    // position, so the second rule's forced position does not come through.
    window_rules_evaluate(&rules, &konsole, false, &d);
    CHECK(!d.position.set);
    CHECK(d.size.set && d.size.force);
    CHECK(!d.minimize.set);

    const struct window_rule_subject private_firefox = {
        .resource_class = "firefox", .resource_name = "firefox", .title = "x Private Browsing",
        .type_mask = WINDOW_TYPE_NORMAL_MASK,
    };
    window_rules_evaluate(&rules, &private_firefox, false, &d);
    CHECK(d.fullscreen.set && d.fullscreen.value && !d.fullscreen.force); // ApplyNow: any time
    CHECK(!d.skip_taskbar.set);                                          // Remember: only when it first maps
    CHECK(d.screen.set && d.screen.force && d.screen.value == 1);
    CHECK(!d.desktops.set); // Apply: only when it first maps
    window_rules_evaluate(&rules, &private_firefox, true, &d);
    CHECK(d.desktops.set && !d.desktops.force && d.desktops.ids[0] == '\0'); // empty list: every desktop
    CHECK(d.skip_taskbar.set && d.skip_taskbar.value);
    window_rules_free(&rules);
}

static void test_bad_regex(void) {
    struct window_rules rules;
    window_rules_parse("[General]\nrules=x\n[x]\ntitle=(unclosed\ntitlematch=3\n", &rules);
    CHECK(rules.count == 1 && rules.rules[0].title_regex == NULL);
    const struct window_rule_subject s = {.title = "(unclosed"};
    CHECK(!window_rule_matches(&rules.rules[0], &s));
    window_rules_free(&rules);
}

// Lifecycle (tracker #1040, item 02): Remember written back, ApplyNow used once, ForceTemporarily ending with its
// window, and the file read again giving the remembered values at the next map.
static const char *lifecycle_rc =
    "# kept as it is\n"
    "[General]\ncount=4\nrules=keep,apply,temp,mixed\n\n"
    "[keep]\nDescription=Remember the editor\nwmclass=org.example.editor\nwmclassmatch=1\n"
    "position=10,10\npositionrule=4\nsize=640,480\nsizerule=4\nabove=false\naboverule=4\n"
    "opacityactive=90\nopacityactiverule=2\n\n"
    "[apply]\nDescription=Apply now\nwmclass=org.example.editor\nwmclassmatch=1\nsize=300,200\nsizerule=5\n\n"
    "[temp]\nDescription=Temporary\nwmclass=org.example.viewer\nwmclassmatch=1\nsize=320,240\nsizerule=6\n\n"
    "[mixed]\nDescription=Temporary plus a lasting setting\nwmclass=org.example.viewer\nwmclassmatch=1\n"
    "below=true\nbelowrule=6\nskiptaskbar=true\nskiptaskbarrule=2\n";

static void test_remember(void) {
    struct window_rules rules;
    CHECK(window_rules_parse(lifecycle_rc, &rules));
    const struct window_rule_subject editor = {.resource_class = "org.example.editor",
        .resource_name = "org.example.editor", .title = "notes", .type_mask = WINDOW_TYPE_NORMAL_MASK};
    struct window_rule_state state = {.has_position = true, .x = 120, .y = 80, .has_size = true, .width = 700,
        .height = 500, .screen = -1, .above = true};
    char *text = window_rules_remember(lifecycle_rc, &rules, &editor, &state);
    CHECK(text != NULL);
    if (text) {
        CHECK(strstr(text, "position=120,80\n") && strstr(text, "size=700,500\n") && strstr(text, "above=true\n"));
        CHECK(strstr(text, "positionrule=4\n") && strstr(text, "opacityactiverule=2\n"));
        CHECK(strstr(text, "# kept as it is\n") == text);
        CHECK(strstr(text, "[apply]\n") && strstr(text, "size=300,200\nsizerule=5\n")); // not a Remember rule
        // Nothing new to store: no change.
        CHECK(window_rules_remember(text, &rules, &editor, &state) == NULL);
        // Persistence and reload: the file read again opens the next editor window where the last one was.
        struct window_rules again;
        CHECK(window_rules_parse(text, &again));
        struct window_rules_decision d;
        window_rules_evaluate(&again, &editor, true, &d);
        CHECK(d.position.set && d.position.x == 120 && d.position.y == 80);
        CHECK(d.size.set && d.size.x == 700 && d.size.y == 500); // the first rule setting size decides
        CHECK(d.above.set && d.above.value);
        window_rules_free(&again);
        free(text);
    }
    // Maximized or fullscreen: position and size are not stored; keep-above, which is, changes.
    state = (struct window_rule_state){.screen = -1, .maximize_horizontal = true, .maximize_vertical = true,
        .above = true};
    text = window_rules_remember(lifecycle_rc, &rules, &editor, &state);
    CHECK(text && strstr(text, "position=10,10\n") && strstr(text, "size=640,480\n") && strstr(text, "above=true\n"));
    free(text);
    // A window no rule matches changes nothing.
    const struct window_rule_subject other = {.resource_class = "org.example.other", .title = ""};
    state = (struct window_rule_state){.has_position = true, .x = 1, .y = 1, .screen = -1};
    CHECK(window_rules_remember(lifecycle_rc, &rules, &other, &state) == NULL);
    window_rules_free(&rules);
}

static void test_discard_used(void) {
    struct window_rules rules;
    CHECK(window_rules_parse(lifecycle_rc, &rules));
    const struct window_rule_subject editor = {.resource_class = "org.example.editor", .title = ""};
    const struct window_rule_subject viewer = {.resource_class = "org.example.viewer", .title = ""};

    // ApplyNow acted on the editor: its setting becomes Unused, and the rule, now empty, leaves the file.
    char *text = window_rules_discard_used(lifecycle_rc, &rules, &editor, false);
    CHECK(text != NULL);
    if (text) {
        CHECK(!strstr(text, "[apply]") && !strstr(text, "sizerule=5"));
        CHECK(strstr(text, "rules=keep,temp,mixed\n") && strstr(text, "count=3\n"));
        CHECK(strstr(text, "[keep]\n") && strstr(text, "opacityactiverule=2\n"));
        struct window_rules again;
        CHECK(window_rules_parse(text, &again));
        CHECK(again.count == 3);
        struct window_rules_decision d;
        window_rules_evaluate(&again, &editor, false, &d);
        CHECK(!d.size.set); // used once, never again
        window_rules_free(&again);
        free(text);
    }

    // ForceTemporarily lasts while the viewer is open...
    CHECK(window_rules_discard_used(lifecycle_rc, &rules, &viewer, false) == NULL);
    // ...and ends when it closes: [temp] goes; [mixed] keeps its lasting skip-taskbar setting.
    text = window_rules_discard_used(lifecycle_rc, &rules, &viewer, true);
    CHECK(text != NULL);
    if (text) {
        CHECK(!strstr(text, "[temp]") && !strstr(text, "sizerule=6"));
        CHECK(strstr(text, "[mixed]\n") && !strstr(text, "belowrule=6") && strstr(text, "skiptaskbarrule=2\n"));
        CHECK(strstr(text, "rules=keep,apply,mixed\n") && strstr(text, "count=3\n"));
        free(text);
    }
    CHECK(window_rules_have_policy(&rules, WINDOW_RULE_APPLY_NOW));
    CHECK(window_rules_have_policy(&rules, WINDOW_RULE_FORCE_TEMPORARILY));
    CHECK(!window_rules_have_policy(&rules, WINDOW_RULE_APPLY));
    CHECK(!window_rules_match_titles(&rules));
    window_rules_free(&rules);

    // A legacy numbered file is rewritten with the list form when a rule leaves.
    const char *legacy = "[General]\ncount=2\n[1]\nwmclass=a\nwmclassmatch=1\nsize=1,1\nsizerule=5\n"
        "[2]\nwmclass=b\nwmclassmatch=1\nabove=true\naboverule=2\n";
    CHECK(window_rules_parse(legacy, &rules));
    const struct window_rule_subject a = {.resource_class = "a"};
    text = window_rules_discard_used(legacy, &rules, &a, false);
    CHECK(text && !strstr(text, "[1]") && strstr(text, "rules=2\n") && strstr(text, "count=1\n"));
    struct window_rules again;
    if (text) {
        CHECK(window_rules_parse(text, &again));
        CHECK(again.count == 1 && !strcmp(again.rules[0].id, "2"));
        window_rules_free(&again);
    }
    free(text);
    window_rules_free(&rules);
}

int main(void) {
    test_parse();
    test_match();
    test_evaluate();
    test_bad_regex();
    test_remember();
    test_discard_used();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
