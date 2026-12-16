#include <assert.h>
#include <wlr/types/wlr_buffer.h>

#include "window_switcher.h"

int main(void) {
    assert(switcher_edge_start(11, 200, 600));
    assert(!switcher_edge_start(12, 200, 600));
    assert(!switcher_edge_start(0, 80, 600));
    assert(switcher_edge_finish(72, 36, 650));
    assert(!switcher_edge_finish(71, 0, 650));
    assert(!switcher_edge_finish(100, 37, 650));
    assert(!switcher_edge_finish(100, 0, 651));
    assert(switcher_touch_row(20, 40, 440, 2) == 0);
    assert(switcher_touch_row(20, 76, 440, 2) == 1);
    assert(switcher_touch_row(20, 112, 440, 2) == 2);
    assert(switcher_touch_row(0, 76, 440, 2) == 2);
    assert(switcher_step(3, 0, false) == 1);
    assert(switcher_step(3, 2, false) == 0);
    assert(switcher_step(3, 0, true) == 2);
    assert(switcher_step(3, 3, false) == 0);
    assert(switcher_step(3, 3, true) == 2);
    assert(switcher_first_row(12, 0, 5) == 0);
    assert(switcher_first_row(12, 8, 5) == 6);
    assert(switcher_first_row(12, 11, 5) == 7);
    assert(switcher_first_row(3, 2, 5) == 0);

    const struct switcher_entry entries[] = {
        {.title = "Document"},
        {.title = "<i>Invalid UTF-8 \xff and 日本語</i>", .minimized = true}};
    assert(!switcher_render(entries, 2, 0, 0, 2, 16, 145, 1, false));
    struct wlr_buffer *image = switcher_render(entries, 2, 1, 0, 2, 440, 145, 1.5, true);
    assert(image && image->width == 660 && image->height == 218);
    void *pixels;
    uint32_t format;
    size_t stride;
    assert(wlr_buffer_begin_data_ptr_access(image, WLR_BUFFER_DATA_PTR_ACCESS_READ,
        &pixels, &format, &stride));
    assert(pixels && stride >= 660 * 4);
    wlr_buffer_end_data_ptr_access(image);
    wlr_buffer_drop(image);
    return 0;
}
