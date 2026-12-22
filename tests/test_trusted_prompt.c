// The trusted prompt's queue, answers, timeout, layout and drawing (tracker issue 1004, step 2c).

#include <stdio.h>
#include <string.h>
#include <wlr/types/wlr_buffer.h>

#include "trusted_prompt.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

struct outcome {
    int calls;
    bool allowed;
};

static void done(void *token, bool allowed) {
    struct outcome *outcome = token;
    outcome->calls++;
    outcome->allowed = allowed;
}

static struct prompt_request question(const char *exe, enum caller_call call, struct outcome *outcome) {
    struct prompt_request r = {.call = call, .done = done, .token = outcome};
    r.caller.uid = 1000;
    r.caller.pid = 4242;
    snprintf(r.caller.exe, sizeof(r.caller.exe), "%s", exe);
    return r;
}

int main(void) {
    struct caller_rules *rules = caller_rules_create();
    struct trusted_prompt *prompt = trusted_prompt_create(rules);
    CHECK(prompt && !trusted_prompt_current(prompt));

    // A question goes on screen at once, focus on Deny, three buttons for a call that allows "always".
    struct outcome a = {0};
    struct prompt_request qa = question("/usr/bin/a", CALL_BLOCK_SHORTCUTS, &a);
    CHECK(trusted_prompt_submit(prompt, &qa, 1000));
    CHECK(trusted_prompt_current(prompt) && strcmp(trusted_prompt_current(prompt)->caller.exe, "/usr/bin/a") == 0);
    CHECK(trusted_prompt_button_count(prompt) == 3);
    CHECK(trusted_prompt_focus(prompt) == 0 && trusted_prompt_button(prompt, 0) == PROMPT_DENY);
    CHECK(trusted_prompt_seconds_left(prompt, 1000) == 30);
    CHECK(a.calls == 0);

    // A duplicate of the question on screen is refused at once and does not queue.
    struct outcome dup = {0};
    struct prompt_request qdup = question("/usr/bin/a", CALL_BLOCK_SHORTCUTS, &dup);
    CHECK(!trusted_prompt_submit(prompt, &qdup, 1100));
    CHECK(dup.calls == 1 && !dup.allowed && trusted_prompt_waiting(prompt) == 0);

    // A second program waits behind the first; a display call offers no "always".
    struct outcome b = {0};
    struct prompt_request qb = question("/usr/bin/b", CALL_DISPLAY, &b);
    CHECK(trusted_prompt_submit(prompt, &qb, 1200));
    CHECK(trusted_prompt_waiting(prompt) == 1);

    // Focus wraps both ways.
    trusted_prompt_move_focus(prompt, -1);
    CHECK(trusted_prompt_focus(prompt) == 2);
    trusted_prompt_move_focus(prompt, 1);
    CHECK(trusted_prompt_focus(prompt) == 0);

    // "Allow always" is reported as allowed, remembered, and the next question comes up with two buttons.
    trusted_prompt_answer(prompt, PROMPT_ALLOW_ALWAYS, 5000);
    CHECK(a.calls == 1 && a.allowed);
    CHECK(caller_rules_decide(rules, &qa.caller, CALL_BLOCK_SHORTCUTS) == VERDICT_ALLOW);
    CHECK(trusted_prompt_current(prompt) && trusted_prompt_current(prompt)->call == CALL_DISPLAY);
    CHECK(trusted_prompt_button_count(prompt) == 2);
    CHECK(trusted_prompt_seconds_left(prompt, 5000) == 30);

    // "Allow always" on a call that allows only once counts as once.
    trusted_prompt_answer(prompt, PROMPT_ALLOW_ALWAYS, 6000);
    CHECK(b.calls == 1 && b.allowed);
    CHECK(caller_rules_decide(rules, &qb.caller, CALL_DISPLAY) == VERDICT_ASK);
    CHECK(!trusted_prompt_current(prompt));

    // No answer for 30 s is a refusal; ticks before that change nothing.
    struct outcome c = {0};
    struct prompt_request qc = question("/usr/bin/c", CALL_SHORTCUT_FOREIGN, &c);
    CHECK(trusted_prompt_submit(prompt, &qc, 10000));
    CHECK(!trusted_prompt_tick(prompt, 39999));
    CHECK(trusted_prompt_seconds_left(prompt, 39999) == 1);
    CHECK(trusted_prompt_tick(prompt, 40000));
    CHECK(c.calls == 1 && !c.allowed && !trusted_prompt_current(prompt));

    // A second refusal silences the program: its next waiting question is answered from the rules, never shown.
    struct outcome c2 = {0}, c3 = {0}, d = {0};
    struct prompt_request qc2 = question("/usr/bin/c", CALL_SHORTCUT_FOREIGN, &c2);
    struct prompt_request qc3 = question("/usr/bin/c", CALL_INHIBIT_LONG, &c3);
    struct prompt_request qd = question("/usr/bin/d", CALL_INHIBIT_LONG, &d);
    CHECK(trusted_prompt_submit(prompt, &qc2, 50000));
    CHECK(trusted_prompt_submit(prompt, &qc3, 50000));
    CHECK(trusted_prompt_submit(prompt, &qd, 50000));
    trusted_prompt_answer(prompt, PROMPT_DENY, 51000);
    CHECK(c2.calls == 1 && !c2.allowed);
    CHECK(c3.calls == 1 && !c3.allowed);
    CHECK(trusted_prompt_current(prompt) && strcmp(trusted_prompt_current(prompt)->caller.exe, "/usr/bin/d") == 0);

    // A program allowed always meanwhile is answered without a prompt when its turn comes.
    struct outcome a2 = {0};
    struct prompt_request qa2 = question("/usr/bin/a", CALL_BLOCK_SHORTCUTS, &a2);
    CHECK(trusted_prompt_submit(prompt, &qa2, 52000));
    trusted_prompt_answer(prompt, PROMPT_ALLOW_ONCE, 53000);
    CHECK(d.calls == 1 && d.allowed);
    CHECK(a2.calls == 1 && a2.allowed && !trusted_prompt_current(prompt));

    // No identity: refused at once.
    struct outcome none = {0};
    struct prompt_request qnone = question("", CALL_SHORTCUT_FOREIGN, &none);
    CHECK(!trusted_prompt_submit(prompt, &qnone, 60000));
    CHECK(none.calls == 1 && !none.allowed);

    // The queue is bounded.
    struct outcome many[PROMPT_MAX_WAITING + 2];
    memset(many, 0, sizeof(many));
    char exe[64];
    for (int i = 0; i < PROMPT_MAX_WAITING + 2; i++) {
        snprintf(exe, sizeof(exe), "/usr/bin/many%d", i);
        struct prompt_request q = question(exe, CALL_SHORTCUT_FOREIGN, &many[i]);
        trusted_prompt_submit(prompt, &q, 70000);
    }
    // One on screen, PROMPT_MAX_WAITING waiting, the last one refused at once.
    CHECK(trusted_prompt_current(prompt) && trusted_prompt_waiting(prompt) == PROMPT_MAX_WAITING);
    CHECK(many[PROMPT_MAX_WAITING + 1].calls == 1 && !many[PROMPT_MAX_WAITING + 1].allowed);

    // Layout and hit testing.
    struct prompt_layout layout;
    CHECK(!trusted_prompt_layout(1, 480, &layout));
    CHECK(!trusted_prompt_layout(3, 200, &layout));
    CHECK(trusted_prompt_layout(3, 480, &layout));
    CHECK(layout.button_count == 3 && layout.height > layout.buttons[0].y + layout.buttons[0].height);
    CHECK(trusted_prompt_hit(&layout, layout.buttons[0].x + 1, layout.buttons[0].y + 1) == 0);
    CHECK(trusted_prompt_hit(&layout, layout.buttons[2].x + layout.buttons[2].width - 1, layout.buttons[2].y + 1) == 2);
    CHECK(trusted_prompt_hit(&layout, 1, 1) == -1);

    // Drawing: right size at a fractional scale, nothing for a wrong button count or scale.
    struct wlr_buffer *image = trusted_prompt_render(prompt, &layout, 70000, 1.5);
    CHECK(image && image->width == 720 && image->height == (int)(layout.height * 1.5 + 0.5));
    if (image) {
        void *pixels;
        uint32_t format;
        size_t stride;
        CHECK(wlr_buffer_begin_data_ptr_access(image, WLR_BUFFER_DATA_PTR_ACCESS_READ, &pixels, &format, &stride));
        wlr_buffer_end_data_ptr_access(image);
        wlr_buffer_drop(image);
    }
    struct prompt_layout two;
    CHECK(trusted_prompt_layout(2, 480, &two));
    CHECK(!trusted_prompt_render(prompt, &two, 70000, 1));
    CHECK(!trusted_prompt_render(prompt, &layout, 70000, 4));

    // Locking refuses everything without recording it as the person's answer.
    trusted_prompt_refuse_all(prompt);
    CHECK(!trusted_prompt_current(prompt) && trusted_prompt_waiting(prompt) == 0);
    int refused = 0;
    for (int i = 0; i < PROMPT_MAX_WAITING + 1; i++) refused += many[i].calls == 1 && !many[i].allowed;
    CHECK(refused == PROMPT_MAX_WAITING + 1);
    struct caller_identity first = {.uid = 1000, .pid = 1};
    snprintf(first.exe, sizeof(first.exe), "/usr/bin/many0");
    CHECK(caller_rules_decide(rules, &first, CALL_SHORTCUT_FOREIGN) == VERDICT_ASK);

    // Destroying refuses what is left.
    struct outcome last = {0};
    struct prompt_request qlast = question("/usr/bin/last", CALL_ENVIRONMENT, &last);
    CHECK(trusted_prompt_submit(prompt, &qlast, 80000));
    trusted_prompt_destroy(prompt);
    CHECK(last.calls == 1 && !last.allowed);
    caller_rules_free(rules);

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
