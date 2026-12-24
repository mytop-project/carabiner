// SPDX-License-Identifier: GPL-3.0-only
#define _GNU_SOURCE
#include "decoration.h"
#include "decoration_protocol.h"

#include <drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <math.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/util/edges.h>
#include <wlr/util/log.h>

extern char **environ;

enum {
    MAX_QUEUED = 1024,        // messages waiting for a stalled helper before it counts as hung
    RESTART_DELAY_MS = 500,
    RESTART_LIMIT = 3,        // restarts within RESTART_WINDOW_MS before giving up
    RESTART_WINDOW_MS = 60000,
    STARTUP_TIMEOUT_MS = 10000,
};

struct queued_message {
    struct wl_list link;
    size_t size;
    unsigned char data[];
};

struct decoration_manager {
    struct decoration_host host;
    int fd;
    pid_t pid;
    bool spawned;           // we start the helper (not a test fd)
    bool hello;             // the helper said hello since it started
    bool ready;
    bool given_up;
    uint32_t double_click_msec, drag_distance, double_click_command;
    uint32_t next_id;
    struct wl_event_source *source, *restart_timer, *startup_timer;
    struct wl_list queue;   // queued_message
    size_t queued;
    struct wl_list decorations;
    int64_t restarts[RESTART_LIMIT];
    // The one button tooltip on screen, and the window whose button it belongs to.
    struct wlr_scene_buffer *tooltip;
    struct wl_listener tooltip_destroy;
    struct decoration *tooltip_owner;
};

struct pixels {
    struct wlr_buffer base;
    void *data;
    size_t stride;
};

enum { STRIP_TOP, STRIP_BOTTOM, STRIP_LEFT, STRIP_RIGHT, STRIP_COUNT };
enum { SHADOW_PIECES = 8, RESIZE_PIECES = 4 };

struct decoration {
    struct decoration_manager *manager;
    struct wl_list link;
    void *window_data;
    uint32_t id;
    bool wanted, announced;
    struct decoration_state state;
    bool have_state;
    char title[RDP_MAX_TEXT + 1], app_id[RDP_MAX_TEXT + 1];
    bool have_borders;
    struct rdp_borders borders;
    struct wlr_scene_tree *tree, *shadow_tree, *frame_tree;
    struct wlr_scene_buffer *strips[STRIP_COUNT];
    struct wlr_scene_rect *resize[RESIZE_PIECES];
    struct wlr_scene_buffer *shadow[SHADOW_PIECES];
    bool have_frame, have_shadow;
    struct rdp_frame frame;
    struct rdp_shadow shadow_info;
    // Pointer.
    uint32_t section;
    bool hovering;
    uint32_t buttons;       // rdp_button held on the frame
    bool press_waiting;     // a press went to the helper, its result hasn't come
    double press_x, press_y;
    uint32_t press_button;
    bool grab_pending;      // pressed where a drag moves or resizes
    uint32_t grab_section;
    bool grabbing;
    int64_t last_click_ms;  // the last unhandled left press, for double clicks
    uint32_t last_click_section;
    double pointer_x, pointer_y;
    // Touch: the one finger played as the left button.
    bool touching;
    int32_t touch_id;
};

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// --- Pure helpers --------------------------------------------------------------------------------------------

uint32_t decoration_section_edges(uint32_t section) {
    switch (section) {
    case RDP_SECTION_LEFT: return WLR_EDGE_LEFT;
    case RDP_SECTION_TOP_LEFT: return WLR_EDGE_TOP | WLR_EDGE_LEFT;
    case RDP_SECTION_TOP: return WLR_EDGE_TOP;
    case RDP_SECTION_TOP_RIGHT: return WLR_EDGE_TOP | WLR_EDGE_RIGHT;
    case RDP_SECTION_RIGHT: return WLR_EDGE_RIGHT;
    case RDP_SECTION_BOTTOM_RIGHT: return WLR_EDGE_BOTTOM | WLR_EDGE_RIGHT;
    case RDP_SECTION_BOTTOM: return WLR_EDGE_BOTTOM;
    case RDP_SECTION_BOTTOM_LEFT: return WLR_EDGE_BOTTOM | WLR_EDGE_LEFT;
    default: return WLR_EDGE_NONE;
    }
}

const char *decoration_section_cursor(uint32_t section) {
    switch (section) {
    case RDP_SECTION_LEFT: return "w-resize";
    case RDP_SECTION_TOP_LEFT: return "nw-resize";
    case RDP_SECTION_TOP: return "n-resize";
    case RDP_SECTION_TOP_RIGHT: return "ne-resize";
    case RDP_SECTION_RIGHT: return "e-resize";
    case RDP_SECTION_BOTTOM_RIGHT: return "se-resize";
    case RDP_SECTION_BOTTOM: return "s-resize";
    case RDP_SECTION_BOTTOM_LEFT: return "sw-resize";
    default: return "default";
    }
}

static uint32_t rdp_button_from_linux(uint32_t button) {
    switch (button) {
    case BTN_LEFT: return RDP_BUTTON_LEFT;
    case BTN_RIGHT: return RDP_BUTTON_RIGHT;
    case BTN_MIDDLE: return RDP_BUTTON_MIDDLE;
    case BTN_SIDE: case BTN_BACK: return RDP_BUTTON_BACK;
    case BTN_EXTRA: case BTN_FORWARD: return RDP_BUTTON_FORWARD;
    default: return 0;
    }
}

static uint32_t rdp_modifiers(uint32_t modifiers) {
    uint32_t out = 0;
    if (modifiers & WLR_MODIFIER_SHIFT) out |= RDP_MODIFIER_SHIFT;
    if (modifiers & WLR_MODIFIER_CTRL) out |= RDP_MODIFIER_CONTROL;
    if (modifiers & WLR_MODIFIER_ALT) out |= RDP_MODIFIER_ALT;
    if (modifiers & WLR_MODIFIER_LOGO) out |= RDP_MODIFIER_META;
    return out;
}

// --- Pixels --------------------------------------------------------------------------------------------------

static void pixels_destroy(struct wlr_buffer *buffer) {
    struct pixels *pixels = wl_container_of(buffer, pixels, base);
    free(pixels->data);
    free(pixels);
}

static bool pixels_access(struct wlr_buffer *buffer, uint32_t flags, void **data, uint32_t *format, size_t *stride) {
    struct pixels *pixels = wl_container_of(buffer, pixels, base);
    if (flags & WLR_BUFFER_DATA_PTR_ACCESS_WRITE) return false;
    *data = pixels->data;
    *format = DRM_FORMAT_ARGB8888;
    *stride = pixels->stride;
    return true;
}

static void pixels_end_access(struct wlr_buffer *buffer) {
    (void)buffer;
}

static const struct wlr_buffer_impl pixels_impl = {
    .destroy = pixels_destroy,
    .begin_data_ptr_access = pixels_access,
    .end_data_ptr_access = pixels_end_access,
};

// Copies width x height ARGB8888 pixels out of a sealed memfd into a buffer of our own. NULL when the fd isn't
// sealed against shrinking or is too small, so the helper can never make us read past what it gave us.
static struct pixels *pixels_from_memfd(int fd, uint32_t width, uint32_t height, uint32_t stride) {
    if (width == 0 || height == 0 || stride < width * 4u) return NULL;
    const int seals = fcntl(fd, F_GET_SEALS);
    if (seals < 0 || !(seals & F_SEAL_SHRINK)) {
        wlr_log(WLR_ERROR, "Decorations: the helper sent pixels in an fd that can shrink; ignored");
        return NULL;
    }
    struct stat st;
    const size_t needed = (size_t)stride * height;
    if (fstat(fd, &st) != 0 || st.st_size < 0 || (uint64_t)st.st_size < needed) return NULL;
    void *map = mmap(NULL, needed, PROT_READ, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) return NULL;
    struct pixels *pixels = calloc(1, sizeof(*pixels));
    void *copy = pixels ? malloc(needed) : NULL;
    if (!copy) {
        free(pixels);
        munmap(map, needed);
        return NULL;
    }
    memcpy(copy, map, needed);
    munmap(map, needed);
    pixels->data = copy;
    pixels->stride = stride;
    wlr_buffer_init(&pixels->base, &pixels_impl, (int)width, (int)height);
    return pixels;
}

static bool input_accepted_never(struct wlr_scene_buffer *buffer, double *sx, double *sy) {
    (void)buffer;
    (void)sx;
    (void)sy;
    return false;
}

// Qt 6's QTipLabel::placeTip (qtooltip.cpp): below and right of the cursor's hot spot, or beside a cursor much
// taller than the tip; flipped left or above when it would leave the display, then kept on it.
void decoration_place_tooltip(double x, double y, int cursor_size, struct decoration_box screen, int width,
        int height, int *out_x, int *out_y) {
    if (cursor_size <= 0) cursor_size = 16;  // QPlatformCursor::size()'s default
    int px = (int)floor(x), py = (int)floor(y);
    if (cursor_size > 2 * height) {
        px += cursor_size / 2;
    } else {
        px += 2;
        py += cursor_size;
    }
    const int right = screen.x + screen.width, bottom = screen.y + screen.height;
    if (px + width > right) px -= 4 + width;
    if (py + height > bottom) py -= 24 + height;
    if (py < screen.y) py = screen.y;
    if (px + width > right) px = right - width;
    if (px < screen.x) px = screen.x;
    if (py + height > bottom) py = bottom - height;
    *out_x = px;
    *out_y = py;
}

// Takes the tooltip down; owner NULL: whoever's it is.
static void hide_tooltip(struct decoration_manager *manager, const struct decoration *owner) {
    if (!manager || !manager->tooltip_owner || (owner && manager->tooltip_owner != owner)) return;
    manager->tooltip_owner = NULL;
    if (!manager->tooltip) return;
    wlr_scene_buffer_set_buffer(manager->tooltip, NULL);
    wlr_scene_node_set_enabled(&manager->tooltip->node, false);
}

static void tooltip_node_destroyed(struct wl_listener *listener, void *data) {
    (void)data;
    struct decoration_manager *manager = wl_container_of(listener, manager, tooltip_destroy);
    wl_list_remove(&manager->tooltip_destroy.link);
    manager->tooltip = NULL;
    manager->tooltip_owner = NULL;
}

// --- Sending -------------------------------------------------------------------------------------------------

static void manager_lost(struct decoration_manager *manager);

static void flush_queue(struct decoration_manager *manager) {
    while (!wl_list_empty(&manager->queue)) {
        struct queued_message *message = wl_container_of(manager->queue.next, message, link);
        const ssize_t sent = send(manager->fd, message->data, message->size, MSG_DONTWAIT | MSG_NOSIGNAL);
        if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        if (sent < 0 && errno == EINTR) continue;
        wl_list_remove(&message->link);
        free(message);
        manager->queued--;
        if (sent < 0) {
            manager_lost(manager);
            return;
        }
    }
    if (manager->source) {
        wl_event_source_fd_update(manager->source,
            WL_EVENT_READABLE | (wl_list_empty(&manager->queue) ? 0 : WL_EVENT_WRITABLE));
    }
}

static void send_message(struct decoration_manager *manager, const void *data, size_t size) {
    if (manager->fd < 0 || !manager->hello) return;
    if (wl_list_empty(&manager->queue)) {
        for (;;) {
            const ssize_t sent = send(manager->fd, data, size, MSG_DONTWAIT | MSG_NOSIGNAL);
            if (sent >= 0) return;
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            manager_lost(manager);
            return;
        }
    }
    if (manager->queued >= MAX_QUEUED) {
        wlr_log(WLR_ERROR, "Decorations: the helper stopped reading; restarting it");
        manager_lost(manager);
        return;
    }
    struct queued_message *message = malloc(sizeof(*message) + size);
    if (!message) return;
    message->size = size;
    memcpy(message->data, data, size);
    wl_list_insert(manager->queue.prev, &message->link);
    manager->queued++;
    if (manager->source) {
        wl_event_source_fd_update(manager->source, WL_EVENT_READABLE | WL_EVENT_WRITABLE);
    }
}

static void send_text(struct decoration *decoration, uint32_t type, const char *text) {
    struct rdp_text message = {.header = {.type = type, .window = decoration->id}};
    const size_t length = strnlen(text, RDP_MAX_TEXT);
    memcpy(message.text, text, length);
    send_message(decoration->manager, &message, sizeof(message.header) + length);
}

static uint32_t state_flags(const struct decoration_state *state) {
    uint32_t flags = 0;
    if (state->active) flags |= RDP_STATE_ACTIVE;
    if (state->maximized_horizontal) flags |= RDP_STATE_MAXIMIZED_HORIZONTALLY;
    if (state->maximized_vertical) flags |= RDP_STATE_MAXIMIZED_VERTICALLY;
    if (state->closeable) flags |= RDP_STATE_CLOSEABLE;
    if (state->maximizable) flags |= RDP_STATE_MAXIMIZABLE;
    if (state->minimizable) flags |= RDP_STATE_MINIMIZABLE;
    if (state->movable) flags |= RDP_STATE_MOVABLE;
    if (state->resizable) flags |= RDP_STATE_RESIZABLE;
    if (state->modal) flags |= RDP_STATE_MODAL;
    if (state->keep_above) flags |= RDP_STATE_KEEP_ABOVE;
    if (state->keep_below) flags |= RDP_STATE_KEEP_BELOW;
    return flags;
}

static uint32_t rdp_edges(uint32_t edges) {
    uint32_t out = 0;
    if (edges & WLR_EDGE_TOP) out |= RDP_EDGE_TOP;
    if (edges & WLR_EDGE_LEFT) out |= RDP_EDGE_LEFT;
    if (edges & WLR_EDGE_RIGHT) out |= RDP_EDGE_RIGHT;
    if (edges & WLR_EDGE_BOTTOM) out |= RDP_EDGE_BOTTOM;
    return out;
}

static void send_state(struct decoration *decoration) {
    if (!decoration->announced || !decoration->have_state) return;
    const struct decoration_state *state = &decoration->state;
    const float scale = state->scale > 0.0f && state->scale <= 16.0f ? state->scale : 1.0f;
    struct rdp_window_state message = {
        .header = {.type = RDP_WINDOW_STATE, .window = decoration->id},
        .flags = state_flags(state),
        .adjacent_edges = rdp_edges(state->adjacent_edges),
        .width = state->width > 0 ? state->width : 1,
        .height = state->height > 0 ? state->height : 1,
        .scale = (uint32_t)lroundf(scale * RDP_SCALE_DENOMINATOR),
    };
    send_message(decoration->manager, &message, sizeof(message));
}

// --- Showing -------------------------------------------------------------------------------------------------

static bool drawn(const struct decoration *decoration) {
    return decoration->announced && decoration->have_borders && !decoration->state.fullscreen;
}

struct decoration_extents decoration_extents(const struct decoration *decoration) {
    if (!decoration || !drawn(decoration)) return (struct decoration_extents){0};
    return (struct decoration_extents){
        .left = decoration->borders.left,
        .top = decoration->borders.top,
        .right = decoration->borders.right,
        .bottom = decoration->borders.bottom,
    };
}

static void place_rect(struct wlr_scene_rect *rect, int x, int y, int width, int height) {
    if (width <= 0 || height <= 0) {
        wlr_scene_node_set_enabled(&rect->node, false);
        return;
    }
    wlr_scene_rect_set_size(rect, width, height);
    wlr_scene_node_set_position(&rect->node, x, y);
    wlr_scene_node_set_enabled(&rect->node, true);
}

static void place_piece(struct wlr_scene_buffer *buffer, const struct rdp_rect *source, int x, int y, int width,
        int height) {
    if (width <= 0 || height <= 0 || source->width <= 0 || source->height <= 0) {
        wlr_scene_node_set_enabled(&buffer->node, false);
        return;
    }
    const struct wlr_fbox box = {source->x, source->y, source->width, source->height};
    wlr_scene_buffer_set_source_box(buffer, &box);
    wlr_scene_buffer_set_dest_size(buffer, width, height);
    wlr_scene_node_set_position(&buffer->node, x, y);
    wlr_scene_node_set_enabled(&buffer->node, true);
}

// Lays the strips, the resize-only borders and the shadow out for the current client size and borders. A frame
// drawn for an older size is stretched to the new one until the helper draws the next.
static void layout(struct decoration *decoration) {
    const bool show = drawn(decoration) && decoration->have_state;
    wlr_scene_node_set_enabled(&decoration->tree->node, show);
    if (!show) {
        hide_tooltip(decoration->manager, decoration);
        return;
    }
    const struct rdp_borders *b = &decoration->borders;
    const int client_width = decoration->state.width > 0 ? decoration->state.width : 1;
    const int client_height = decoration->state.height > 0 ? decoration->state.height : 1;
    const int width = client_width + b->left + b->right;
    const int height = client_height + b->top + b->bottom;

    if (decoration->have_frame) {
        const struct rdp_frame *f = &decoration->frame;
        place_piece(decoration->strips[STRIP_TOP], &f->top_rect, 0, 0, width, b->top);
        place_piece(decoration->strips[STRIP_BOTTOM], &f->bottom_rect, 0, height - b->bottom, width, b->bottom);
        place_piece(decoration->strips[STRIP_LEFT], &f->left_rect, 0, b->top, b->left, client_height);
        place_piece(decoration->strips[STRIP_RIGHT], &f->right_rect, width - b->right, b->top, b->right,
            client_height);
    } else {
        for (int i = 0; i < STRIP_COUNT; i++) wlr_scene_node_set_enabled(&decoration->strips[i]->node, false);
    }

    place_rect(decoration->resize[0], -b->resize_left, -b->resize_top, b->resize_left,
        height + b->resize_top + b->resize_bottom);
    place_rect(decoration->resize[1], width, -b->resize_top, b->resize_right,
        height + b->resize_top + b->resize_bottom);
    place_rect(decoration->resize[2], 0, -b->resize_top, width, b->resize_top);
    place_rect(decoration->resize[3], 0, height, width, b->resize_bottom);

    if (!decoration->have_shadow) {
        wlr_scene_node_set_enabled(&decoration->shadow_tree->node, false);
        return;
    }
    wlr_scene_node_set_enabled(&decoration->shadow_tree->node, true);
    // KDecoration3::DecorationShadow's slices: corners at their size, edges stretched along the frame.
    const struct rdp_shadow *s = &decoration->shadow_info;
    const int iw = (int)s->image_width, ih = (int)s->image_height;
    const struct rdp_rect in = s->inner;
    const int left_w = in.x, top_h = in.y;
    const int right_w = iw - in.x - in.width, bottom_h = ih - in.y - in.height;
    const int outer_x = -s->padding_left, outer_y = -s->padding_top;
    const int outer_w = width + s->padding_left + s->padding_right;
    const int outer_h = height + s->padding_top + s->padding_bottom;
    const struct rdp_rect sources[SHADOW_PIECES] = {
        {0, 0, left_w, top_h},                         // top left
        {in.x, 0, in.width, top_h},                    // top
        {in.x + in.width, 0, right_w, top_h},          // top right
        {in.x + in.width, in.y, right_w, in.height},   // right
        {in.x + in.width, in.y + in.height, right_w, bottom_h},  // bottom right
        {in.x, in.y + in.height, in.width, bottom_h},  // bottom
        {0, in.y + in.height, left_w, bottom_h},       // bottom left
        {0, in.y, left_w, in.height},                  // left
    };
    const int middle_w = outer_w - left_w - right_w, middle_h = outer_h - top_h - bottom_h;
    const struct rdp_rect places[SHADOW_PIECES] = {
        {outer_x, outer_y, left_w, top_h},
        {outer_x + left_w, outer_y, middle_w, top_h},
        {outer_x + outer_w - right_w, outer_y, right_w, top_h},
        {outer_x + outer_w - right_w, outer_y + top_h, right_w, middle_h},
        {outer_x + outer_w - right_w, outer_y + outer_h - bottom_h, right_w, bottom_h},
        {outer_x + left_w, outer_y + outer_h - bottom_h, middle_w, bottom_h},
        {outer_x, outer_y + outer_h - bottom_h, left_w, bottom_h},
        {outer_x, outer_y + top_h, left_w, middle_h},
    };
    for (int i = 0; i < SHADOW_PIECES; i++) {
        place_piece(decoration->shadow[i], &sources[i], places[i].x, places[i].y, places[i].width,
            places[i].height);
    }
}

static void notify_extents(struct decoration *decoration, struct decoration_extents before) {
    const struct decoration_extents after = decoration_extents(decoration);
    layout(decoration);
    if (memcmp(&before, &after, sizeof(before)) != 0 && decoration->manager->host.extents_changed) {
        decoration->manager->host.extents_changed(decoration->window_data);
    }
}

static void announce(struct decoration *decoration) {
    struct decoration_manager *manager = decoration->manager;
    if (decoration->announced || !decoration->wanted || !manager->ready) return;
    decoration->announced = true;
    const struct rdp_header message = {.type = RDP_WINDOW_NEW, .window = decoration->id};
    send_message(manager, &message, sizeof(message));
    send_state(decoration);
    send_text(decoration, RDP_WINDOW_TITLE, decoration->title);
    send_text(decoration, RDP_WINDOW_APP_ID, decoration->app_id);
}

static void set_section(struct decoration *decoration, uint32_t section) {
    if (section > RDP_SECTION_TITLEBAR) section = RDP_SECTION_NONE;
    if (decoration->section == section) return;
    const char *before = decoration_section_cursor(decoration->section);
    decoration->section = section;
    const char *after = decoration_section_cursor(section);
    if (decoration->hovering && strcmp(before, after) != 0 && decoration->manager->host.cursor_changed) {
        decoration->manager->host.cursor_changed(decoration->window_data, after);
    }
}

static void reset_pointer(struct decoration *decoration) {
    hide_tooltip(decoration->manager, decoration);
    decoration->touching = false;
    decoration->hovering = false;
    decoration->buttons = 0;
    decoration->press_waiting = false;
    decoration->grab_pending = false;
    decoration->grabbing = false;
    decoration->section = RDP_SECTION_NONE;
}

// Forgets everything the helper told about this window; extents go to zero.
static void withdraw(struct decoration *decoration, bool tell_helper) {
    if (!decoration->announced) return;
    const struct decoration_extents before = decoration_extents(decoration);
    if (tell_helper) {
        const struct rdp_header message = {.type = RDP_WINDOW_DESTROY, .window = decoration->id};
        send_message(decoration->manager, &message, sizeof(message));
    }
    decoration->announced = false;
    decoration->have_borders = false;
    decoration->have_frame = false;
    decoration->have_shadow = false;
    reset_pointer(decoration);
    notify_extents(decoration, before);
}

// --- Receiving -----------------------------------------------------------------------------------------------

static struct decoration *find_decoration(struct decoration_manager *manager, uint32_t id) {
    struct decoration *decoration;
    wl_list_for_each(decoration, &manager->decorations, link) {
        if (decoration->id == id) return decoration->announced ? decoration : NULL;
    }
    return NULL;
}

static bool valid_rect(const struct rdp_rect *rect, uint32_t width, uint32_t height) {
    if (rect->width == 0 || rect->height == 0) return rect->width >= 0 && rect->height >= 0;
    return rect->x >= 0 && rect->y >= 0 && rect->width > 0 && rect->height > 0
        && (int64_t)rect->x + rect->width <= (int64_t)width && (int64_t)rect->y + rect->height <= (int64_t)height;
}

static bool valid_border(int32_t value) {
    return value >= 0 && value <= RDP_MAX_BORDER;
}

static void set_ready(struct decoration_manager *manager, bool ready) {
    if (manager->ready == ready) return;
    manager->ready = ready;
    struct decoration *decoration;
    if (!ready) {
        wl_list_for_each(decoration, &manager->decorations, link) withdraw(decoration, true);
    }
    if (manager->host.ready_changed) manager->host.ready_changed(manager->host.data, ready);
    if (ready) {
        wl_list_for_each(decoration, &manager->decorations, link) announce(decoration);
    }
}

static void handle_hello(struct decoration_manager *manager, const struct rdp_hello *hello) {
    if (hello->version != RDP_VERSION) {
        wlr_log(WLR_ERROR, "Decorations: helper speaks version %u, carabiner %u", hello->version, RDP_VERSION);
        manager->given_up = true;
        manager_lost(manager);
        return;
    }
    const bool first = !manager->hello;
    manager->hello = true;
    if (manager->startup_timer) {
        wl_event_source_remove(manager->startup_timer);
        manager->startup_timer = NULL;
    }
    manager->double_click_msec = hello->double_click_msec >= 100 && hello->double_click_msec <= 5000
        ? hello->double_click_msec : 400;
    manager->drag_distance = hello->drag_distance >= 1 && hello->drag_distance <= 200 ? hello->drag_distance : 10;
    manager->double_click_command = hello->titlebar_double_click <= RDP_DOUBLE_CLICK_CLOSE
        ? hello->titlebar_double_click : RDP_DOUBLE_CLICK_MAXIMIZE;
    if (first && manager->ready && hello->ready) {
        // A restarted helper: windows kept their last frames; tell it about them again.
        struct decoration *decoration;
        wl_list_for_each(decoration, &manager->decorations, link) {
            if (decoration->announced) {
                decoration->announced = false;
                announce(decoration);
            }
        }
        return;
    }
    set_ready(manager, hello->ready != 0);
}

static void handle_borders(struct decoration *decoration, const struct rdp_borders *b) {
    if (!valid_border(b->left) || !valid_border(b->top) || !valid_border(b->right) || !valid_border(b->bottom)
            || !valid_border(b->resize_left) || !valid_border(b->resize_top) || !valid_border(b->resize_right)
            || !valid_border(b->resize_bottom)) {
        wlr_log(WLR_ERROR, "Decorations: the helper sent borders out of range; ignored");
        return;
    }
    const struct decoration_extents before = decoration_extents(decoration);
    decoration->borders = *b;
    decoration->have_borders = true;
    notify_extents(decoration, before);
}

static void frame_done(struct decoration *decoration, uint32_t serial) {
    const struct rdp_frame_done done = {.header = {.type = RDP_FRAME_DONE, .window = decoration->id},
        .serial = serial};
    send_message(decoration->manager, &done, sizeof(done));
}

static void handle_frame(struct decoration *decoration, const struct rdp_frame *frame, int fd) {
    const bool sizes_ok = frame->atlas_width > 0 && frame->atlas_height > 0
        && frame->atlas_width <= RDP_MAX_ATLAS_SIDE && frame->atlas_height <= RDP_MAX_ATLAS_SIDE
        && frame->stride >= frame->atlas_width * 4u && frame->stride <= RDP_MAX_ATLAS_SIDE * 4u
        && valid_rect(&frame->top_rect, frame->atlas_width, frame->atlas_height)
        && valid_rect(&frame->bottom_rect, frame->atlas_width, frame->atlas_height)
        && valid_rect(&frame->left_rect, frame->atlas_width, frame->atlas_height)
        && valid_rect(&frame->right_rect, frame->atlas_width, frame->atlas_height);
    struct pixels *pixels = NULL;
    if (sizes_ok && fd >= 0) {
        pixels = pixels_from_memfd(fd, frame->atlas_width, frame->atlas_height, frame->stride);
    }
    if (!pixels) {
        wlr_log(WLR_ERROR, "Decorations: the helper sent a frame that doesn't check out; ignored");
        frame_done(decoration, frame->serial);
        return;
    }
    for (int i = 0; i < STRIP_COUNT; i++) wlr_scene_buffer_set_buffer(decoration->strips[i], &pixels->base);
    wlr_buffer_drop(&pixels->base);
    decoration->frame = *frame;
    decoration->have_frame = true;
    layout(decoration);
    frame_done(decoration, frame->serial);
}

static void handle_shadow(struct decoration *decoration, const struct rdp_shadow *shadow, int fd) {
    if (!shadow->present) {
        decoration->have_shadow = false;
        for (int i = 0; i < SHADOW_PIECES; i++) wlr_scene_buffer_set_buffer(decoration->shadow[i], NULL);
        layout(decoration);
        return;
    }
    const uint32_t w = shadow->image_width, h = shadow->image_height;
    const struct rdp_rect in = shadow->inner;
    const bool ok = w > 0 && h > 0 && w <= RDP_MAX_SHADOW_SIDE && h <= RDP_MAX_SHADOW_SIDE
        && shadow->stride >= w * 4u && shadow->stride <= RDP_MAX_SHADOW_SIDE * 4u
        && in.x >= 0 && in.y >= 0 && in.width > 0 && in.height > 0
        && (int64_t)in.x + in.width <= (int64_t)w && (int64_t)in.y + in.height <= (int64_t)h
        && valid_border(shadow->padding_left) && valid_border(shadow->padding_top)
        && valid_border(shadow->padding_right) && valid_border(shadow->padding_bottom);
    struct pixels *pixels = ok && fd >= 0 ? pixels_from_memfd(fd, w, h, shadow->stride) : NULL;
    if (!pixels) {
        wlr_log(WLR_ERROR, "Decorations: the helper sent a shadow that doesn't check out; ignored");
        return;
    }
    for (int i = 0; i < SHADOW_PIECES; i++) wlr_scene_buffer_set_buffer(decoration->shadow[i], &pixels->base);
    wlr_buffer_drop(&pixels->base);
    decoration->shadow_info = *shadow;
    decoration->have_shadow = true;
    layout(decoration);
}

static void handle_tooltip(struct decoration *decoration, const struct rdp_tooltip *tip, int fd) {
    struct decoration_manager *manager = decoration->manager;
    if (!tip->present) {
        hide_tooltip(manager, decoration);
        return;
    }
    // Only for the frame under the pointer: a tooltip that crossed the pointer leaving or pressing is dropped.
    if (!decoration->hovering || decoration->buttons || !drawn(decoration) || !manager->host.tooltip_tree
            || !manager->host.pointer_place) {
        return;
    }
    const uint32_t w = tip->image_width, h = tip->image_height;
    const bool ok = w > 0 && h > 0 && w <= RDP_MAX_TOOLTIP_SIDE && h <= RDP_MAX_TOOLTIP_SIDE
        && tip->stride >= w * 4u && tip->stride <= RDP_MAX_TOOLTIP_SIDE * 4u
        && tip->scale >= RDP_SCALE_DENOMINATOR / 4 && tip->scale <= RDP_SCALE_DENOMINATOR * 16;
    struct pixels *pixels = ok && fd >= 0 ? pixels_from_memfd(fd, w, h, tip->stride) : NULL;
    if (!pixels) {
        wlr_log(WLR_ERROR, "Decorations: the helper sent a tooltip that doesn't check out; ignored");
        return;
    }
    double px, py;
    int cursor_size = 0;
    struct decoration_box screen = {0};
    if (!manager->host.pointer_place(manager->host.data, &px, &py, &cursor_size, &screen)) {
        wlr_buffer_drop(&pixels->base);
        return;
    }
    if (!manager->tooltip) {
        manager->tooltip = wlr_scene_buffer_create(manager->host.tooltip_tree, NULL);
        if (!manager->tooltip) {
            wlr_buffer_drop(&pixels->base);
            return;
        }
        manager->tooltip->point_accepts_input = input_accepted_never;
        manager->tooltip_destroy.notify = tooltip_node_destroyed;
        wl_signal_add(&manager->tooltip->node.events.destroy, &manager->tooltip_destroy);
    }
    const int width = (int)ceil((double)w * RDP_SCALE_DENOMINATOR / tip->scale - 1e-6);
    const int height = (int)ceil((double)h * RDP_SCALE_DENOMINATOR / tip->scale - 1e-6);
    int x, y;
    decoration_place_tooltip(px, py, cursor_size, screen, width > 0 ? width : 1, height > 0 ? height : 1, &x, &y);
    wlr_scene_buffer_set_buffer(manager->tooltip, &pixels->base);
    wlr_buffer_drop(&pixels->base);
    wlr_scene_buffer_set_dest_size(manager->tooltip, width > 0 ? width : 1, height > 0 ? height : 1);
    wlr_scene_node_set_position(&manager->tooltip->node, x, y);
    wlr_scene_node_raise_to_top(&manager->tooltip->node);
    wlr_scene_node_set_enabled(&manager->tooltip->node, true);
    manager->tooltip_owner = decoration;
}

static void maybe_begin_grab(struct decoration *decoration, double x, double y) {
    if (!decoration->grab_pending) return;
    const double dx = x - decoration->press_x, dy = y - decoration->press_y;
    // QPoint::manhattanLength, as Window::processDecorationMove.
    if (fabs(dx) + fabs(dy) < decoration->manager->drag_distance) return;
    decoration->grab_pending = false;
    decoration->grabbing = true;
    decoration->last_click_ms = 0;  // a drag is no first click
    const uint32_t edges = decoration->grab_section == RDP_SECTION_TITLEBAR
        ? WLR_EDGE_NONE : decoration_section_edges(decoration->grab_section);
    if (decoration->manager->host.begin_grab) {
        decoration->manager->host.begin_grab(decoration->window_data, edges);
    }
}

static void request(struct decoration *decoration, enum decoration_request kind, uint32_t buttons,
        const struct rdp_rect *rect) {
    if (decoration->manager->host.request) {
        decoration->manager->host.request(decoration->window_data, kind, buttons,
            rect ? rect->x : 0, rect ? rect->y : 0, rect ? rect->width : 0, rect ? rect->height : 0);
    }
}

// Window::processDecorationButtonPress for a press the decoration didn't take.
static void handle_press_result(struct decoration *decoration, const struct rdp_press_result *result) {
    if (!decoration->press_waiting || result->button != decoration->press_button) return;
    decoration->press_waiting = false;
    if (result->accepted) return;
    const uint32_t section = result->section <= RDP_SECTION_TITLEBAR ? result->section : RDP_SECTION_NONE;
    struct decoration_manager *manager = decoration->manager;
    if (result->button == RDP_BUTTON_LEFT) {
        const int64_t now = now_ms();
        if (decoration->last_click_ms && now - decoration->last_click_ms <= manager->double_click_msec
                && decoration->last_click_section == section) {
            decoration->last_click_ms = 0;
            if (manager->host.double_click) {
                manager->host.double_click(decoration->window_data, section);
            } else if (section == RDP_SECTION_TITLEBAR) {
                switch (manager->double_click_command) {
                case RDP_DOUBLE_CLICK_MAXIMIZE:
                    request(decoration, DECORATION_REQUEST_TOGGLE_MAXIMIZE, RDP_BUTTON_LEFT, NULL);
                    break;
                case RDP_DOUBLE_CLICK_MINIMIZE:
                    request(decoration, DECORATION_REQUEST_MINIMIZE, 0, NULL);
                    break;
                case RDP_DOUBLE_CLICK_CLOSE:
                    request(decoration, DECORATION_REQUEST_CLOSE, 0, NULL);
                    break;
                default:
                    break;
                }
            }
            return;
        }
        decoration->last_click_ms = now;
        decoration->last_click_section = section;
    }
    const uint32_t index = result->button == RDP_BUTTON_LEFT ? 0 : result->button == RDP_BUTTON_MIDDLE ? 1
        : result->button == RDP_BUTTON_RIGHT ? 2 : 3;
    if (manager->host.press_command && index < 3) {
        // Window::processDecorationButtonPress: the titlebar command, then for the left button KWin's delayed
        // move or resize, unless the command took the press for itself.
        const bool consumed = manager->host.press_command(decoration->window_data, index);
        if (consumed || index != 0) return;
    }
    if (result->button == RDP_BUTTON_LEFT) {
        if (decoration->buttons & RDP_BUTTON_LEFT) {
            if (section == RDP_SECTION_TITLEBAR || decoration_section_edges(section)) {
                decoration->grab_pending = true;
                decoration->grab_section = section;
                maybe_begin_grab(decoration, decoration->pointer_x, decoration->pointer_y);
            }
        }
    } else if (!manager->host.press_command && result->button == RDP_BUTTON_RIGHT
            && section == RDP_SECTION_TITLEBAR) {
        // KWin's default for the right button on a titlebar: the window operations menu.
        const struct rdp_rect at = {(int)decoration->press_x, (int)decoration->press_y, 0, 0};
        request(decoration, DECORATION_REQUEST_SHOW_WINDOW_MENU, RDP_BUTTON_RIGHT, &at);
    }
}

static void handle_request(struct decoration *decoration, const struct rdp_request *message) {
    if (message->kind < RDP_REQUEST_CLOSE || message->kind > RDP_REQUEST_SHOW_APPLICATION_MENU) return;
    // The two enums are numbered alike.
    request(decoration, (enum decoration_request)message->kind, message->buttons, &message->rect);
}

static void handle_message(struct decoration_manager *manager, const unsigned char *data, size_t size, int fd) {
    if (size < sizeof(struct rdp_header)) return;
    struct rdp_header header;
    memcpy(&header, data, sizeof(header));
    union {
        struct rdp_hello hello;
        struct rdp_borders borders;
        struct rdp_frame frame;
        struct rdp_shadow shadow;
        struct rdp_section_message section;
        struct rdp_press_result press;
        struct rdp_request request;
        struct rdp_tooltip tooltip;
    } m;
#define TAKE(member) \
    do { \
        if (size != sizeof(m.member)) goto bad; \
        memcpy(&m.member, data, sizeof(m.member)); \
    } while (0)
    if (header.type == RDP_HELLO) {
        TAKE(hello);
        handle_hello(manager, &m.hello);
        return;
    }
    if (!manager->hello) goto bad;
    struct decoration *decoration = find_decoration(manager, header.window);
    // Messages for windows that are already gone are normal: they crossed our DESTROY.
    switch (header.type) {
    case RDP_BORDERS:
        TAKE(borders);
        if (decoration) handle_borders(decoration, &m.borders);
        return;
    case RDP_FRAME:
        TAKE(frame);
        if (decoration) handle_frame(decoration, &m.frame, fd);
        return;
    case RDP_SHADOW:
        TAKE(shadow);
        if (decoration) handle_shadow(decoration, &m.shadow, fd);
        return;
    case RDP_SECTION:
        TAKE(section);
        if (decoration) set_section(decoration, m.section.section);
        return;
    case RDP_PRESS_RESULT:
        TAKE(press);
        if (decoration) handle_press_result(decoration, &m.press);
        return;
    case RDP_REQUEST:
        TAKE(request);
        if (decoration) handle_request(decoration, &m.request);
        return;
    case RDP_TOOLTIP:
        TAKE(tooltip);
        if (decoration) handle_tooltip(decoration, &m.tooltip, fd);
        return;
    default:
        break;
    }
#undef TAKE
bad:
    wlr_log(WLR_ERROR, "Decorations: the helper sent a message carabiner doesn't understand (type %u, %zu bytes)",
        header.type, size);
}

static int helper_event(int fd, uint32_t mask, void *data) {
    struct decoration_manager *manager = data;
    if (mask & WL_EVENT_WRITABLE) {
        flush_queue(manager);
        if (manager->fd < 0) return 0;
    }
    if (mask & WL_EVENT_READABLE) {
        for (int count = 0; count < 64; count++) {
            _Alignas(struct rdp_frame) unsigned char buffer[sizeof(struct rdp_text) + 64];
            char control[CMSG_SPACE(sizeof(int) * 4)];
            struct iovec iov = {.iov_base = buffer, .iov_len = sizeof(buffer)};
            struct msghdr msg = {.msg_iov = &iov, .msg_iovlen = 1, .msg_control = control,
                .msg_controllen = sizeof(control)};
            const ssize_t got = recvmsg(fd, &msg, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
            if (got < 0 && errno == EINTR) continue;
            if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            if (got <= 0) {
                manager_lost(manager);
                return 0;
            }
            int fds[4];
            int fd_count = 0;
            for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
                if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
                    const size_t n = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
                    for (size_t i = 0; i < n && fd_count < 4; i++) {
                        memcpy(&fds[fd_count++], CMSG_DATA(c) + i * sizeof(int), sizeof(int));
                    }
                }
            }
            if (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) {
                for (int i = 0; i < fd_count; i++) close(fds[i]);
                wlr_log(WLR_ERROR, "Decorations: the helper sent an oversized message; ignored");
                continue;
            }
            handle_message(manager, buffer, (size_t)got, fd_count > 0 ? fds[0] : -1);
            for (int i = 0; i < fd_count; i++) close(fds[i]);
            if (manager->fd < 0) return 0;
        }
    }
    if (mask & (WL_EVENT_HANGUP | WL_EVENT_ERROR)) {
        manager_lost(manager);
    }
    return 0;
}

// --- The helper process --------------------------------------------------------------------------------------

static bool start_helper(struct decoration_manager *manager);

static int restart_helper(void *data) {
    struct decoration_manager *manager = data;
    if (manager->fd < 0 && !start_helper(manager)) {
        manager->given_up = true;
        set_ready(manager, false);
    }
    return 0;
}

static int startup_timed_out(void *data) {
    struct decoration_manager *manager = data;
    wlr_log(WLR_ERROR, "Decorations: the helper didn't start within %d ms", STARTUP_TIMEOUT_MS);
    if (manager->startup_timer) {
        wl_event_source_remove(manager->startup_timer);
        manager->startup_timer = NULL;
    }
    manager_lost(manager);
    return 0;
}

static void close_connection(struct decoration_manager *manager) {
    if (manager->source) wl_event_source_remove(manager->source);
    if (manager->startup_timer) wl_event_source_remove(manager->startup_timer);
    manager->source = manager->startup_timer = NULL;
    if (manager->fd >= 0) close(manager->fd);
    manager->fd = -1;
    if (manager->pid > 0) kill(manager->pid, SIGKILL);
    manager->pid = 0;
    manager->hello = false;
    while (!wl_list_empty(&manager->queue)) {
        struct queued_message *message = wl_container_of(manager->queue.next, message, link);
        wl_list_remove(&message->link);
        free(message);
    }
    manager->queued = 0;
}

static void manager_lost(struct decoration_manager *manager) {
    if (manager->fd < 0) return;
    close_connection(manager);
    // Windows keep their last frames while a new helper starts; presses in flight are dropped.
    struct decoration *decoration;
    wl_list_for_each(decoration, &manager->decorations, link) reset_pointer(decoration);
    if (!manager->spawned || manager->given_up) {
        set_ready(manager, false);
        return;
    }
    const int64_t now = now_ms();
    int recent = 0;
    for (int i = 0; i < RESTART_LIMIT; i++) {
        if (manager->restarts[i] && now - manager->restarts[i] < RESTART_WINDOW_MS) recent++;
    }
    if (recent >= RESTART_LIMIT) {
        wlr_log(WLR_ERROR, "Decorations: the helper keeps stopping; clients draw their own decorations now");
        manager->given_up = true;
        set_ready(manager, false);
        return;
    }
    memmove(&manager->restarts[1], &manager->restarts[0], sizeof(manager->restarts[0]) * (RESTART_LIMIT - 1));
    manager->restarts[0] = now;
    wlr_log(WLR_INFO, "Decorations: the helper stopped; starting it again");
    if (!manager->restart_timer) {
        manager->restart_timer = wl_event_loop_add_timer(manager->host.loop, restart_helper, manager);
    }
    if (manager->restart_timer) {
        wl_event_source_timer_update(manager->restart_timer, RESTART_DELAY_MS);
    } else {
        manager->given_up = true;
        set_ready(manager, false);
    }
}

static bool attach_fd(struct decoration_manager *manager, int fd) {
    manager->fd = fd;
    manager->source = wl_event_loop_add_fd(manager->host.loop, fd, WL_EVENT_READABLE, helper_event, manager);
    return manager->source != NULL;
}

static bool start_helper(struct decoration_manager *manager) {
    const char *path = manager->host.helper_path;
    if (!path || access(path, X_OK) != 0) return false;
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0) return false;
    char fd_arg[16];
    snprintf(fd_arg, sizeof(fd_arg), "%d", 3);
    char *argv[] = {(char *)path, "--fd", fd_arg, NULL};
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, pair[1], 3);  // dup2 clears close-on-exec
    posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    sigset_t none;
    sigemptyset(&none);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK);
    pid_t pid = 0;
    const int result = posix_spawn(&pid, path, &files, &attr, argv, environ);
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&attr);
    close(pair[1]);
    if (result != 0) {
        close(pair[0]);
        wlr_log(WLR_ERROR, "Decorations: could not start %s: %s", path, strerror(result));
        return false;
    }
    if (manager->host.track_child) manager->host.track_child(manager->host.data, pid);
    manager->pid = pid;
    if (!attach_fd(manager, pair[0])) {
        close_connection(manager);
        return false;
    }
    manager->startup_timer = wl_event_loop_add_timer(manager->host.loop, startup_timed_out, manager);
    if (manager->startup_timer) wl_event_source_timer_update(manager->startup_timer, STARTUP_TIMEOUT_MS);
    return true;
}

static struct decoration_manager *manager_new(const struct decoration_host *host) {
    struct decoration_manager *manager = calloc(1, sizeof(*manager));
    if (!manager) return NULL;
    manager->host = *host;
    manager->fd = -1;
    manager->double_click_msec = 400;
    manager->drag_distance = 10;
    manager->double_click_command = RDP_DOUBLE_CLICK_MAXIMIZE;
    wl_list_init(&manager->queue);
    wl_list_init(&manager->decorations);
    return manager;
}

struct decoration_manager *decoration_manager_create(const struct decoration_host *host) {
    struct decoration_manager *manager = manager_new(host);
    if (!manager) return NULL;
    manager->spawned = true;
    if (!start_helper(manager)) {
        // No helper installed (or it can't start): every client draws its own decorations, as before.
        manager->given_up = true;
    }
    return manager;
}

struct decoration_manager *decoration_manager_create_for_fd(const struct decoration_host *host, int fd) {
    struct decoration_manager *manager = manager_new(host);
    if (!manager) {
        close(fd);
        return NULL;
    }
    if (!attach_fd(manager, fd)) {
        close(fd);
        free(manager);
        return NULL;
    }
    return manager;
}

void decoration_manager_destroy(struct decoration_manager *manager) {
    if (!manager) return;
    struct decoration *decoration, *next;
    wl_list_for_each_safe(decoration, next, &manager->decorations, link) {
        wl_list_remove(&decoration->link);
        wl_list_init(&decoration->link);
        decoration->manager = NULL;
    }
    close_connection(manager);
    if (manager->restart_timer) wl_event_source_remove(manager->restart_timer);
    if (manager->tooltip) {
        wl_list_remove(&manager->tooltip_destroy.link);
        wlr_scene_node_destroy(&manager->tooltip->node);
    }
    free(manager);
}

bool decoration_manager_ready(const struct decoration_manager *manager) {
    return manager && manager->ready;
}

// --- Per window ----------------------------------------------------------------------------------------------

struct decoration *decoration_create(struct decoration_manager *manager, struct wlr_scene_tree *window_tree,
        void *window_data) {
    if (!manager) return NULL;
    struct decoration *decoration = calloc(1, sizeof(*decoration));
    if (!decoration) return NULL;
    decoration->manager = manager;
    decoration->window_data = window_data;
    decoration->id = ++manager->next_id ? manager->next_id : ++manager->next_id;
    decoration->tree = wlr_scene_tree_create(window_tree);
    if (!decoration->tree) goto fail;
    wlr_scene_node_lower_to_bottom(&decoration->tree->node);
    decoration->shadow_tree = wlr_scene_tree_create(decoration->tree);
    decoration->frame_tree = wlr_scene_tree_create(decoration->tree);
    if (!decoration->shadow_tree || !decoration->frame_tree) goto fail;
    for (int i = 0; i < SHADOW_PIECES; i++) {
        decoration->shadow[i] = wlr_scene_buffer_create(decoration->shadow_tree, NULL);
        if (!decoration->shadow[i]) goto fail;
        decoration->shadow[i]->point_accepts_input = input_accepted_never;
    }
    static const float transparent[4] = {0, 0, 0, 0};
    for (int i = 0; i < RESIZE_PIECES; i++) {
        decoration->resize[i] = wlr_scene_rect_create(decoration->frame_tree, 1, 1, transparent);
        if (!decoration->resize[i]) goto fail;
        wlr_scene_node_set_enabled(&decoration->resize[i]->node, false);
    }
    for (int i = 0; i < STRIP_COUNT; i++) {
        decoration->strips[i] = wlr_scene_buffer_create(decoration->frame_tree, NULL);
        if (!decoration->strips[i]) goto fail;
    }
    wlr_scene_node_set_enabled(&decoration->tree->node, false);
    wl_list_insert(&manager->decorations, &decoration->link);
    return decoration;
fail:
    if (decoration->tree) wlr_scene_node_destroy(&decoration->tree->node);
    free(decoration);
    return NULL;
}

void decoration_destroy(struct decoration *decoration) {
    if (!decoration) return;
    if (decoration->manager && decoration->announced) {
        const struct rdp_header message = {.type = RDP_WINDOW_DESTROY, .window = decoration->id};
        send_message(decoration->manager, &message, sizeof(message));
    }
    hide_tooltip(decoration->manager, decoration);
    wl_list_remove(&decoration->link);
    wlr_scene_node_destroy(&decoration->tree->node);
    free(decoration);
}

void decoration_set_wanted(struct decoration *decoration, bool wanted) {
    if (!decoration || decoration->wanted == wanted) return;
    decoration->wanted = wanted;
    if (!decoration->manager) return;
    if (wanted) {
        announce(decoration);
    } else {
        withdraw(decoration, true);
    }
}

bool decoration_wanted(const struct decoration *decoration) {
    return decoration && decoration->wanted;
}

static bool same_state(const struct decoration_state *a, const struct decoration_state *b) {
    return a->width == b->width && a->height == b->height && a->scale == b->scale && a->active == b->active
        && a->maximized_horizontal == b->maximized_horizontal && a->maximized_vertical == b->maximized_vertical
        && a->fullscreen == b->fullscreen && a->closeable == b->closeable
        && a->maximizable == b->maximizable && a->minimizable == b->minimizable && a->movable == b->movable
        && a->resizable == b->resizable && a->modal == b->modal && a->adjacent_edges == b->adjacent_edges
        && a->keep_above == b->keep_above && a->keep_below == b->keep_below;
}

void decoration_set_state(struct decoration *decoration, const struct decoration_state *state) {
    if (!decoration) return;
    if (decoration->have_state && same_state(&decoration->state, state)) return;
    const struct decoration_extents before = decoration_extents(decoration);
    decoration->state = *state;
    decoration->have_state = true;
    if (decoration->manager) send_state(decoration);
    notify_extents(decoration, before);
}

void decoration_set_title(struct decoration *decoration, const char *title) {
    if (!decoration) return;
    char next[RDP_MAX_TEXT + 1] = {0};
    if (title) strncpy(next, title, RDP_MAX_TEXT);
    if (strcmp(next, decoration->title) == 0) return;
    memcpy(decoration->title, next, sizeof(next));
    if (decoration->manager && decoration->announced) send_text(decoration, RDP_WINDOW_TITLE, decoration->title);
}

void decoration_set_app_id(struct decoration *decoration, const char *app_id) {
    if (!decoration) return;
    char next[RDP_MAX_TEXT + 1] = {0};
    if (app_id) strncpy(next, app_id, RDP_MAX_TEXT);
    if (strcmp(next, decoration->app_id) == 0) return;
    memcpy(decoration->app_id, next, sizeof(next));
    if (decoration->manager && decoration->announced) {
        send_text(decoration, RDP_WINDOW_APP_ID, decoration->app_id);
    }
}

bool decoration_owns_node(const struct decoration *decoration, const struct wlr_scene_node *node) {
    if (!decoration || !node) return false;
    for (const struct wlr_scene_tree *tree = node->parent; tree; tree = tree->node.parent) {
        if (tree == decoration->frame_tree) return true;
        if (tree == decoration->tree) return false;
    }
    return false;
}

static void send_pointer(struct decoration *decoration, uint32_t kind, uint32_t button, uint32_t modifiers,
        uint32_t time_msec, int horizontal, int delta) {
    if (!decoration->manager || !decoration->announced) return;
    const struct rdp_pointer message = {
        .header = {.type = RDP_POINTER, .window = decoration->id},
        .kind = kind,
        .x = decoration->pointer_x,
        .y = decoration->pointer_y,
        .button = button,
        .buttons = decoration->buttons,
        .modifiers = modifiers,
        .time_msec = time_msec,
        .axis_horizontal = horizontal,
        .axis_delta = delta,
    };
    send_message(decoration->manager, &message, sizeof(message));
}

void decoration_pointer_motion(struct decoration *decoration, double x, double y, uint32_t time_msec) {
    if (!decoration) return;
    const bool entered = !decoration->hovering;
    decoration->hovering = true;
    decoration->pointer_x = x;
    decoration->pointer_y = y;
    if (decoration->grabbing) return;
    send_pointer(decoration, RDP_POINTER_MOTION, 0, 0, time_msec, 0, 0);
    if (entered && decoration->manager && decoration->manager->host.cursor_changed) {
        decoration->manager->host.cursor_changed(decoration->window_data,
            decoration_section_cursor(decoration->section));
    }
    maybe_begin_grab(decoration, x, y);
}

void decoration_pointer_leave(struct decoration *decoration) {
    if (!decoration || !decoration->hovering) return;
    decoration->hovering = false;
    hide_tooltip(decoration->manager, decoration);
    // A held button keeps the decoration's press going, as Qt's implicit grab does.
    if (!decoration->buttons) {
        send_pointer(decoration, RDP_POINTER_LEAVE, 0, 0, 0, 0, 0);
        decoration->section = RDP_SECTION_NONE;
    }
}

void decoration_pointer_button(struct decoration *decoration, uint32_t button, bool pressed, uint32_t time_msec,
        uint32_t modifiers) {
    if (!decoration) return;
    const uint32_t qt_button = rdp_button_from_linux(button);
    if (!qt_button) return;
    if (pressed) {
        hide_tooltip(decoration->manager, decoration);  // a press takes a tooltip down, as in Qt
        decoration->buttons |= qt_button;
        decoration->press_waiting = true;
        decoration->press_button = qt_button;
        decoration->press_x = decoration->pointer_x;
        decoration->press_y = decoration->pointer_y;
        send_pointer(decoration, RDP_POINTER_PRESS, qt_button, rdp_modifiers(modifiers), time_msec, 0, 0);
        return;
    }
    if (!(decoration->buttons & qt_button)) return;
    decoration->buttons &= ~qt_button;
    if (qt_button == RDP_BUTTON_LEFT) {
        decoration->grab_pending = false;
        decoration->grabbing = false;
    }
    send_pointer(decoration, RDP_POINTER_RELEASE, qt_button, rdp_modifiers(modifiers), time_msec, 0, 0);
    if (!decoration->hovering && !decoration->buttons) {
        send_pointer(decoration, RDP_POINTER_LEAVE, 0, 0, 0, 0, 0);
        decoration->section = RDP_SECTION_NONE;
    }
}

void decoration_pointer_axis(struct decoration *decoration, bool horizontal, double delta, uint32_t time_msec) {
    if (!decoration) return;
    // wlroots: 15 per step, positive down; Qt: 120 per step, positive up.
    const double qt = -delta * 8.0;
    const int value = qt > INT32_MAX ? INT32_MAX : qt < INT32_MIN ? INT32_MIN : (int)lround(qt);
    if (value == 0) return;
    send_pointer(decoration, RDP_POINTER_AXIS, 0, 0, time_msec, horizontal ? 1 : 0, value);
}

void decoration_pointer_cancel(struct decoration *decoration) {
    if (!decoration) return;
    static const uint32_t order[] = {RDP_BUTTON_LEFT, RDP_BUTTON_RIGHT, RDP_BUTTON_MIDDLE, RDP_BUTTON_BACK,
        RDP_BUTTON_FORWARD};
    for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
        if (!(decoration->buttons & order[i])) continue;
        decoration->buttons &= ~order[i];
        send_pointer(decoration, RDP_POINTER_RELEASE, order[i], 0, 0, 0, 0);
    }
    decoration->press_waiting = false;
    decoration->grab_pending = false;
    decoration->grabbing = false;
    if (!decoration->hovering) {
        send_pointer(decoration, RDP_POINTER_LEAVE, 0, 0, 0, 0, 0);
        decoration->section = RDP_SECTION_NONE;
    }
}

void decoration_grab_ended(struct decoration *decoration) {
    if (!decoration) return;
    if (decoration->buttons & RDP_BUTTON_LEFT) {
        decoration_pointer_button(decoration, BTN_LEFT, false, 0, 0);
    }
    decoration->grabbing = false;
    decoration->grab_pending = false;
}

const char *decoration_cursor(const struct decoration *decoration) {
    return decoration ? decoration_section_cursor(decoration->section) : "default";
}

// --- Touch -----------------------------------------------------------------------------------------------------

bool decoration_touching(const struct decoration *decoration) {
    return decoration && decoration->touching;
}

bool decoration_touch_down(struct decoration *decoration, int32_t id, double x, double y, uint32_t time_msec,
        uint32_t modifiers) {
    if (!decoration) return false;
    if (decoration->touching) return true;  // another finger while one is down: swallowed, as in KWin
    if (!drawn(decoration)) return false;
    decoration->touching = true;
    decoration->touch_id = id;
    decoration_pointer_motion(decoration, x, y, time_msec);
    decoration_pointer_button(decoration, BTN_LEFT, true, time_msec, modifiers);
    return true;
}

bool decoration_touch_motion(struct decoration *decoration, int32_t id, double x, double y, uint32_t time_msec) {
    if (!decoration || !decoration->touching) return false;
    if (id != decoration->touch_id) return true;
    decoration_pointer_motion(decoration, x, y, time_msec);
    return true;
}

bool decoration_touch_up(struct decoration *decoration, int32_t id, uint32_t time_msec, uint32_t modifiers) {
    if (!decoration || !decoration->touching) return false;
    if (id != decoration->touch_id) return true;
    decoration->touching = false;
    decoration_pointer_button(decoration, BTN_LEFT, false, time_msec, modifiers);
    decoration_pointer_leave(decoration);
    return true;
}

void decoration_touch_cancel(struct decoration *decoration) {
    if (!decoration || !decoration->touching) return;
    decoration->touching = false;
    // Released away from every button, so a cancelled finger clicks nothing.
    decoration->pointer_x = decoration->pointer_y = -10000;
    decoration_pointer_cancel(decoration);
    decoration_pointer_leave(decoration);
}

