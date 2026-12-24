// Window rules read from kwinrulesrc, matched and decided as KWin does (tracker #1017, piece E, K10).

#include <stdio.h>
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

int main(void) {
    test_parse();
    test_match();
    test_evaluate();
    test_bad_regex();
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
