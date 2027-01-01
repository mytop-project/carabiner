#pragma once

#include <stddef.h>
#include <stdint.h>

// The preedit cursor an input-method v1 client asks for, turned into text-input-v3's cursor_begin/cursor_end as
// KWin 6.8.4 does (InputMethod::setPreeditCursor, setPreeditStyling, setPreeditString, resetPendingPreedit;
// tracker #1017, piece G). Pure state, no Wayland.

// zwp_text_input_v1 preedit_style values, which input-method v1 uses.
enum {
    INPUT_METHOD_PREEDIT_STYLE_DEFAULT = 0,
    INPUT_METHOD_PREEDIT_STYLE_NONE = 1,
    INPUT_METHOD_PREEDIT_STYLE_ACTIVE = 2,
    INPUT_METHOD_PREEDIT_STYLE_INACTIVE = 3,
    INPUT_METHOD_PREEDIT_STYLE_HIGHLIGHT = 4,
    INPUT_METHOD_PREEDIT_STYLE_UNDERLINE = 5,
    INPUT_METHOD_PREEDIT_STYLE_SELECTION = 6,
    INPUT_METHOD_PREEDIT_STYLE_INCORRECT = 7,
};

#define INPUT_METHOD_PREEDIT_MAX_RANGES 32

struct input_method_preedit_range {
    uint32_t begin, end;
};

struct input_method_preedit {
    int32_t cursor;
    size_t range_count;
    struct input_method_preedit_range ranges[INPUT_METHOD_PREEDIT_MAX_RANGES];
};

void input_method_preedit_reset(struct input_method_preedit *preedit);
void input_method_preedit_set_cursor(struct input_method_preedit *preedit, int32_t index);
// Highlight and selection styles are remembered as ranges; text-input-v3 has no other styling.
void input_method_preedit_style(struct input_method_preedit *preedit, uint32_t index, uint32_t length, uint32_t style);
// For a preedit string of `length` bytes: the cursor (or selected part) to send, then resets the state, as
// KWin's setPreeditString does after every preedit string. Values are kept inside the string.
void input_method_preedit_take(struct input_method_preedit *preedit, size_t length, int32_t *begin, int32_t *end);
