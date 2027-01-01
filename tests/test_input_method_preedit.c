// The text-input-v3 preedit cursor from input-method v1's preedit_cursor and preedit_styling, as KWin 6.8.4's
// InputMethod::setPreeditString computes it (tracker #1017, piece G).

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "input_method_preedit.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

int main(void) {
    struct input_method_preedit preedit;
    int32_t begin = -1, end = -1;

    // Nothing said: KWin puts the cursor at the start of the preedit.
    input_method_preedit_reset(&preedit);
    input_method_preedit_take(&preedit, 5, &begin, &end);
    CHECK(begin == 0 && end == 0);

    // preedit_cursor, as fcitx5 sends it before every preedit string.
    input_method_preedit_set_cursor(&preedit, 3);
    input_method_preedit_take(&preedit, 5, &begin, &end);
    CHECK(begin == 3 && end == 3);
    // The state is reset after each preedit string.
    input_method_preedit_take(&preedit, 5, &begin, &end);
    CHECK(begin == 0 && end == 0);

    // A highlighted candidate starting at the cursor becomes the selection.
    input_method_preedit_set_cursor(&preedit, 2);
    input_method_preedit_style(&preedit, 2, 3, INPUT_METHOD_PREEDIT_STYLE_HIGHLIGHT);
    input_method_preedit_take(&preedit, 9, &begin, &end);
    CHECK(begin == 2 && end == 5);

    // Touching and overlapping ranges run together, in any order.
    input_method_preedit_style(&preedit, 4, 2, INPUT_METHOD_PREEDIT_STYLE_SELECTION);
    input_method_preedit_style(&preedit, 0, 4, INPUT_METHOD_PREEDIT_STYLE_HIGHLIGHT);
    input_method_preedit_style(&preedit, 5, 3, INPUT_METHOD_PREEDIT_STYLE_HIGHLIGHT);
    input_method_preedit_take(&preedit, 9, &begin, &end);
    CHECK(begin == 0 && end == 8);

    // A gap keeps the plain cursor.
    input_method_preedit_style(&preedit, 0, 2, INPUT_METHOD_PREEDIT_STYLE_HIGHLIGHT);
    input_method_preedit_style(&preedit, 3, 2, INPUT_METHOD_PREEDIT_STYLE_HIGHLIGHT);
    input_method_preedit_take(&preedit, 9, &begin, &end);
    CHECK(begin == 0 && end == 0);

    // A range not at the cursor is not a selection.
    input_method_preedit_set_cursor(&preedit, 1);
    input_method_preedit_style(&preedit, 3, 2, INPUT_METHOD_PREEDIT_STYLE_HIGHLIGHT);
    input_method_preedit_take(&preedit, 9, &begin, &end);
    CHECK(begin == 1 && end == 1);

    // Other styles are not selections.
    input_method_preedit_style(&preedit, 0, 4, INPUT_METHOD_PREEDIT_STYLE_UNDERLINE);
    input_method_preedit_style(&preedit, 0, 4, INPUT_METHOD_PREEDIT_STYLE_ACTIVE);
    input_method_preedit_take(&preedit, 9, &begin, &end);
    CHECK(begin == 0 && end == 0);

    // A negative cursor counts as none.
    input_method_preedit_set_cursor(&preedit, -4);
    input_method_preedit_take(&preedit, 9, &begin, &end);
    CHECK(begin == 0 && end == 0);

    // An empty preedit always has the cursor at 0, and clears the state.
    input_method_preedit_set_cursor(&preedit, 4);
    input_method_preedit_style(&preedit, 4, 2, INPUT_METHOD_PREEDIT_STYLE_HIGHLIGHT);
    input_method_preedit_take(&preedit, 0, &begin, &end);
    CHECK(begin == 0 && end == 0 && preedit.cursor == 0 && preedit.range_count == 0);

    // Values stay inside the string.
    input_method_preedit_set_cursor(&preedit, 40);
    input_method_preedit_take(&preedit, 6, &begin, &end);
    CHECK(begin == 6 && end == 6);
    input_method_preedit_set_cursor(&preedit, 2);
    input_method_preedit_style(&preedit, 2, UINT32_MAX, INPUT_METHOD_PREEDIT_STYLE_SELECTION);
    input_method_preedit_take(&preedit, 6, &begin, &end);
    CHECK(begin == 2 && end == 6);

    // More ranges than it keeps are dropped, not written past the end.
    for (int i = 0; i < INPUT_METHOD_PREEDIT_MAX_RANGES + 5; i++) {
        input_method_preedit_style(&preedit, (uint32_t)i, 1, INPUT_METHOD_PREEDIT_STYLE_HIGHLIGHT);
    }
    CHECK(preedit.range_count == INPUT_METHOD_PREEDIT_MAX_RANGES);
    input_method_preedit_take(&preedit, 64, &begin, &end);
    CHECK(begin == 0 && end == INPUT_METHOD_PREEDIT_MAX_RANGES);

    if (failures) {
        fprintf(stderr, "input-method-preedit: %d failure(s)\n", failures);
        return 1;
    }
    printf("input-method-preedit: ok\n");
    return 0;
}
