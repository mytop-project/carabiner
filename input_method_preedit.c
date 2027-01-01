#include "input_method_preedit.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

void input_method_preedit_reset(struct input_method_preedit *preedit) {
    memset(preedit, 0, sizeof(*preedit));
}

void input_method_preedit_set_cursor(struct input_method_preedit *preedit, int32_t index) {
    preedit->cursor = index;
}

void input_method_preedit_style(struct input_method_preedit *preedit, uint32_t index, uint32_t length,
        uint32_t style) {
    if (style != INPUT_METHOD_PREEDIT_STYLE_HIGHLIGHT && style != INPUT_METHOD_PREEDIT_STYLE_SELECTION) return;
    if (preedit->range_count == INPUT_METHOD_PREEDIT_MAX_RANGES) return;
    const uint32_t end = length > UINT32_MAX - index ? UINT32_MAX : index + length;
    preedit->ranges[preedit->range_count++] = (struct input_method_preedit_range){index, end};
}

static int range_order(const void *a, const void *b) {
    const struct input_method_preedit_range *x = a, *y = b;
    if (x->begin != y->begin) return x->begin < y->begin ? -1 : 1;
    if (x->end != y->end) return x->end < y->end ? -1 : 1;
    return 0;
}

static int32_t clamp(uint32_t value, size_t length) {
    const size_t limit = length > INT32_MAX ? INT32_MAX : length;
    return (int32_t)(value > limit ? limit : value);
}

void input_method_preedit_take(struct input_method_preedit *preedit, size_t length, int32_t *begin, int32_t *end) {
    uint32_t cursor = 0, cursor_end = 0;
    if (length > 0) {
        if (preedit->cursor > 0) cursor = cursor_end = (uint32_t)preedit->cursor;
        // A run of highlighted or selected ranges starting at the cursor becomes the selection.
        if (preedit->range_count > 0) {
            qsort(preedit->ranges, preedit->range_count, sizeof(preedit->ranges[0]), range_order);
            if (preedit->ranges[0].begin == cursor) {
                uint32_t run_end = preedit->ranges[0].end;
                bool gap = false;
                for (size_t i = 1; i < preedit->range_count; i++) {
                    if (run_end >= preedit->ranges[i].begin) {
                        if (preedit->ranges[i].end > run_end) run_end = preedit->ranges[i].end;
                    } else {
                        gap = true;
                        break;
                    }
                }
                if (!gap) cursor_end = run_end;
            }
        }
    }
    *begin = clamp(cursor, length);
    *end = clamp(cursor_end, length);
    input_method_preedit_reset(preedit);
}
