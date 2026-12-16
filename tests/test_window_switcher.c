#include <assert.h>
#include <wlr/types/wlr_buffer.h>

#include "window_switcher.h"

int main(void) {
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
    assert(!switcher_render(entries, 2, 0, 0, 2, 16, 145, 1));
    struct wlr_buffer *image = switcher_render(entries, 2, 1, 0, 2, 440, 145, 1.5);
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
