// The trusted prompt (tracker issue 1004, step 2c): the compositor asks the person whether a program may make a
// privileged call. This module keeps the queue of questions, decides what is on screen, takes the answer and draws
// the prompt. It does not read input devices or show anything itself: main.c puts the drawing on its own scene layer
// and feeds it keys and clicks from the physical seat only.
//
// Rules, as confirmed in the issue:
//  - one prompt on screen at a time; at most one waiting question per program and call, so a program cannot queue up
//    a stream of prompts; a duplicate, or a question past PROMPT_MAX_WAITING, is refused at once;
//  - when a question reaches the front the allow rules are asked again, so a program that was silenced or allowed
//    meanwhile never shows a second prompt;
//  - no answer within PROMPT_TIMEOUT_MS is a refusal, and counts as one; focus starts on Deny;
//  - the program is named by its executable path as the system reports it, never by a name it supplies;
//  - "Allow always" is offered only for calls whose rules allow it.
#ifndef MYTOP_TRUSTED_PROMPT_H
#define MYTOP_TRUSTED_PROMPT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "caller_identity.h"
#include "caller_rules.h"

#define PROMPT_TIMEOUT_MS 30000
#define PROMPT_MAX_WAITING 16
#define PROMPT_DETAIL_MAX 160

// Called exactly once per accepted question with the outcome. It may run inside trusted_prompt_submit (refused at
// once), trusted_prompt_answer, trusted_prompt_tick, trusted_prompt_refuse_all or trusted_prompt_destroy.
typedef void (*prompt_done_fn)(void *token, bool allowed);

struct prompt_request {
    struct caller_identity caller;
    enum caller_call call;
    char detail[PROMPT_DETAIL_MAX]; // words the compositor writes about this call, for example which shortcut
    prompt_done_fn done;
    void *token;
};

enum prompt_button { PROMPT_DENY, PROMPT_ALLOW_ONCE, PROMPT_ALLOW_ALWAYS, PROMPT_BUTTON_COUNT };

struct trusted_prompt;

// `rules` is not owned and must outlive the prompt.
struct trusted_prompt *trusted_prompt_create(struct caller_rules *rules);
// Refuses everything on screen and waiting, then frees.
void trusted_prompt_destroy(struct trusted_prompt *prompt);

// Queues a question the rules answered with VERDICT_ASK. Returns true when it is on screen or waiting; false when it
// was refused at once (duplicate, queue full, or no usable identity), in which case `done` has already run.
bool trusted_prompt_submit(struct trusted_prompt *prompt, const struct prompt_request *request, uint64_t now_ms);

// The question on screen, or NULL.
const struct prompt_request *trusted_prompt_current(const struct trusted_prompt *prompt);
size_t trusted_prompt_waiting(const struct trusted_prompt *prompt);

// The buttons of the question on screen, in order: Deny, Allow once, and Allow always when the call allows it.
size_t trusted_prompt_button_count(const struct trusted_prompt *prompt);
enum prompt_button trusted_prompt_button(const struct trusted_prompt *prompt, size_t index);
size_t trusted_prompt_focus(const struct trusted_prompt *prompt);
// Moves focus by `step` buttons, wrapping around. No-op without a question on screen.
void trusted_prompt_move_focus(struct trusted_prompt *prompt, int step);

// The person's answer to the question on screen: records it in the rules, reports it, and shows the next question.
void trusted_prompt_answer(struct trusted_prompt *prompt, enum prompt_button button, uint64_t now_ms);
// Refuses the question on screen once its time is up. True when what is on screen changed.
bool trusted_prompt_tick(struct trusted_prompt *prompt, uint64_t now_ms);
// Whole seconds left for the question on screen (0 without one).
int trusted_prompt_seconds_left(const struct trusted_prompt *prompt, uint64_t now_ms);
// Refuses everything without recording an answer (the session locked, or the compositor is going away).
void trusted_prompt_refuse_all(struct trusted_prompt *prompt);

// Plain words for what a call would do, used in the prompt and in logs.
const char *trusted_prompt_call_text(enum caller_call call);

// Where things go in a prompt of `width` logical pixels with `button_count` buttons.
struct prompt_box {
    int x, y, width, height;
};
struct prompt_layout {
    int width, height;
    size_t button_count;
    struct prompt_box buttons[PROMPT_BUTTON_COUNT];
};
bool trusted_prompt_layout(size_t button_count, int width, struct prompt_layout *out);
// The button under a point in prompt coordinates, or -1.
int trusted_prompt_hit(const struct prompt_layout *layout, double x, double y);

struct wlr_buffer;
// Draws the question on screen. NULL without a question or for a bad size or scale.
struct wlr_buffer *trusted_prompt_render(const struct trusted_prompt *prompt, const struct prompt_layout *layout,
    uint64_t now_ms, double scale);

#endif
