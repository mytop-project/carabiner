// SPDX-License-Identifier: GPL-3.0-only
// Server-side decorations (tracker #1017, K21): carabiner's side of the rainbow-decoration helper, with this test
// playing the helper over the socket. Checks what the compositor sends, what it accepts back, how the frame is
// laid out, and the KWin input rules: the drag distance before a move or resize, the double click, the cursor.
#define _GNU_SOURCE
#include "../decoration.h"
#include "../decoration_protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

#include <wlr/types/wlr_scene.h>
#include <wlr/util/edges.h>

static int failures;
#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

static struct wl_event_loop *loop;
static int helper_fd;
static int ready_calls, extents_calls, grab_calls, request_calls, cursor_calls;
static bool last_ready;
static uint32_t last_edges;
static enum decoration_request last_request;
static char last_cursor[32];

static void on_ready(void *data, bool ready) {
    (void)data;
    ready_calls++;
    last_ready = ready;
}
static void on_extents(void *window) {
    (void)window;
    extents_calls++;
}
static void on_request(void *window, enum decoration_request request, uint32_t buttons, int x, int y, int w,
        int h) {
    (void)window, (void)buttons, (void)x, (void)y, (void)w, (void)h;
    request_calls++;
    last_request = request;
}
static void on_grab(void *window, uint32_t edges) {
    (void)window;
    grab_calls++;
    last_edges = edges;
}
static void on_cursor(void *window, const char *name) {
    (void)window;
    cursor_calls++;
    snprintf(last_cursor, sizeof(last_cursor), "%s", name);
}

static struct wlr_scene_tree *tooltip_tree;

static bool on_pointer_place(void *data, double *x, double *y, int *cursor_size, struct decoration_box *screen) {
    (void)data;
    *x = 500;
    *y = 300;
    *cursor_size = 24;
    *screen = (struct decoration_box){0, 0, 1920, 1080};
    return true;
}

static struct wlr_scene_buffer *tooltip_buffer(void) {
    struct wlr_scene_node *node;
    wl_list_for_each(node, &tooltip_tree->children, link) {
        if (node->type == WLR_SCENE_NODE_BUFFER) return wlr_scene_buffer_from_node(node);
    }
    return NULL;
}

static bool tooltip_shown(void) {
    const struct wlr_scene_buffer *buffer = tooltip_buffer();
    return buffer && buffer->node.enabled;
}

static void pump(void) {
    for (int i = 0; i < 8; i++) wl_event_loop_dispatch(loop, 0);
}

static void helper_send(const void *data, size_t size, int fd) {
    struct iovec iov = {.iov_base = (void *)data, .iov_len = size};
    char control[CMSG_SPACE(sizeof(int))] = {0};
    struct msghdr msg = {.msg_iov = &iov, .msg_iovlen = 1};
    if (fd >= 0) {
        msg.msg_control = control;
        msg.msg_controllen = sizeof(control);
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        c->cmsg_level = SOL_SOCKET;
        c->cmsg_type = SCM_RIGHTS;
        c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &fd, sizeof(int));
    }
    if (sendmsg(helper_fd, &msg, 0) < 0) {
        perror("sendmsg");
        exit(1);
    }
    pump();
}

// Next message the compositor sent, or 0 bytes.
static ssize_t helper_receive(void *out, size_t size) {
    pump();
    const ssize_t got = recv(helper_fd, out, size, MSG_DONTWAIT);
    return got < 0 ? 0 : got;
}

static uint32_t receive_type(unsigned char *buffer, size_t size, ssize_t *got_out) {
    const ssize_t got = helper_receive(buffer, size);
    if (got_out) *got_out = got;
    if (got < (ssize_t)sizeof(struct rdp_header)) return 0;
    struct rdp_header header;
    memcpy(&header, buffer, sizeof(header));
    return header.type;
}

static void drain(void) {
    unsigned char buffer[1024];
    while (helper_receive(buffer, sizeof(buffer)) > 0) {
    }
}

static void hello(uint32_t ready) {
    const struct rdp_hello message = {.header = {.type = RDP_HELLO}, .version = RDP_VERSION, .ready = ready,
        .double_click_msec = 400, .drag_distance = 10, .titlebar_double_click = RDP_DOUBLE_CLICK_MAXIMIZE};
    helper_send(&message, sizeof(message), -1);
}

static int memfd_with(uint32_t bytes, bool seal) {
    int fd = memfd_create("test-pixels", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0 || ftruncate(fd, bytes) != 0) {
        perror("memfd");
        exit(1);
    }
    if (seal && fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK) != 0) {
        perror("seal");
        exit(1);
    }
    return fd;
}

static void test_helpers(void) {
    CHECK(decoration_section_edges(RDP_SECTION_TITLEBAR) == WLR_EDGE_NONE);
    CHECK(decoration_section_edges(RDP_SECTION_TOP_LEFT) == (WLR_EDGE_TOP | WLR_EDGE_LEFT));
    CHECK(decoration_section_edges(RDP_SECTION_BOTTOM_RIGHT) == (WLR_EDGE_BOTTOM | WLR_EDGE_RIGHT));
    CHECK(strcmp(decoration_section_cursor(RDP_SECTION_RIGHT), "e-resize") == 0);
    CHECK(strcmp(decoration_section_cursor(RDP_SECTION_TITLEBAR), "default") == 0);
    CHECK(strcmp(decoration_section_cursor(99), "default") == 0);

    // Tooltips sit below and right of the cursor, flip at the display's edges, go beside a huge cursor.
    const struct decoration_box screen = {0, 0, 1920, 1080};
    int x, y;
    decoration_place_tooltip(500, 300, 24, screen, 100, 30, &x, &y);
    CHECK(x == 502 && y == 324);
    decoration_place_tooltip(1900, 1070, 24, screen, 100, 30, &x, &y);
    CHECK(x == 1798 && y == 1040);
    decoration_place_tooltip(500, 300, 96, screen, 100, 30, &x, &y);
    CHECK(x == 548 && y == 300);
}

int main(void) {
    test_helpers();
    loop = wl_event_loop_create();
    struct wlr_scene *scene = wlr_scene_create();
    struct wlr_scene_tree *window_tree = wlr_scene_tree_create(&scene->tree);
    tooltip_tree = wlr_scene_tree_create(&scene->tree);
    int pair[2];
    if (!loop || !scene || !window_tree || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0) {
        return 1;
    }
    helper_fd = pair[1];
    const struct decoration_host host = {
        .loop = loop,
        .ready_changed = on_ready,
        .extents_changed = on_extents,
        .request = on_request,
        .begin_grab = on_grab,
        .cursor_changed = on_cursor,
        .tooltip_tree = tooltip_tree,
        .pointer_place = on_pointer_place,
    };
    struct decoration_manager *manager = decoration_manager_create_for_fd(&host, pair[0]);
    CHECK(manager && !decoration_manager_ready(manager));

    int window_data = 0;
    struct decoration *decoration = decoration_create(manager, window_tree, &window_data);
    CHECK(decoration != NULL);
    const struct decoration_state state = {.width = 400, .height = 300, .scale = 1.0f, .active = true,
        .closeable = true, .maximizable = true, .minimizable = true, .movable = true, .resizable = true};
    decoration_set_state(decoration, &state);
    decoration_set_title(decoration, "Settings");
    decoration_set_app_id(decoration, "systemsettings");
    decoration_set_wanted(decoration, true);

    // Nothing goes to the helper before it says hello and has a plug-in.
    unsigned char buffer[1024];
    CHECK(helper_receive(buffer, sizeof(buffer)) == 0);
    hello(1);
    CHECK(ready_calls == 1 && last_ready);
    CHECK(decoration_manager_ready(manager));
    ssize_t got;
    CHECK(receive_type(buffer, sizeof(buffer), NULL) == RDP_WINDOW_NEW);
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_WINDOW_STATE);
    struct rdp_window_state sent_state;
    CHECK(got == sizeof(sent_state));
    memcpy(&sent_state, buffer, sizeof(sent_state));
    CHECK(sent_state.width == 400 && sent_state.height == 300 && sent_state.scale == RDP_SCALE_DENOMINATOR);
    CHECK((sent_state.flags & RDP_STATE_ACTIVE) && (sent_state.flags & RDP_STATE_CLOSEABLE));
    CHECK(!(sent_state.flags & RDP_STATE_MAXIMIZED_HORIZONTALLY));
    const uint32_t id = sent_state.header.window;
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_WINDOW_TITLE);
    CHECK(got == (ssize_t)(sizeof(struct rdp_header) + strlen("Settings")));
    CHECK(memcmp(buffer + sizeof(struct rdp_header), "Settings", strlen("Settings")) == 0);
    CHECK(receive_type(buffer, sizeof(buffer), NULL) == RDP_WINDOW_APP_ID);

    // No borders yet: nothing drawn, no extents.
    struct decoration_extents extents = decoration_extents(decoration);
    CHECK(extents.left == 0 && extents.top == 0);

    // Borders out of range are refused.
    struct rdp_borders borders = {.header = {.type = RDP_BORDERS, .window = id}, .left = -1, .top = 30};
    helper_send(&borders, sizeof(borders), -1);
    CHECK(extents_calls == 0);
    borders = (struct rdp_borders){.header = {.type = RDP_BORDERS, .window = id}, .left = 4, .top = 30,
        .right = 4, .bottom = 4, .titlebar = {4, 0, 400, 30}};
    helper_send(&borders, sizeof(borders), -1);
    CHECK(extents_calls == 1);
    extents = decoration_extents(decoration);
    CHECK(extents.left == 4 && extents.top == 30 && extents.right == 4 && extents.bottom == 4);

    // A frame: frame 408 x 334; atlas rows: top 408x30, bottom 408x4, then left 4x300 and right 4x300 side by side.
    struct rdp_frame frame = {
        .header = {.type = RDP_FRAME, .window = id}, .serial = 7, .scale = RDP_SCALE_DENOMINATOR,
        .width = 408, .height = 334, .left = 4, .top = 30, .right = 4, .bottom = 4,
        .atlas_width = 408, .atlas_height = 334, .stride = 408 * 4,
        .top_rect = {0, 0, 408, 30}, .bottom_rect = {0, 30, 408, 4},
        .left_rect = {0, 34, 4, 300}, .right_rect = {4, 34, 4, 300},
    };
    // An fd that can shrink is refused, but the frame is still acknowledged.
    int fd = memfd_with(408 * 4 * 334, false);
    helper_send(&frame, sizeof(frame), fd);
    close(fd);
    CHECK(receive_type(buffer, sizeof(buffer), NULL) == RDP_FRAME_DONE);
    struct wlr_scene_node *child;
    int enabled_buffers = 0;
    // A too-small sealed fd is refused too.
    fd = memfd_with(16, true);
    helper_send(&frame, sizeof(frame), fd);
    close(fd);
    CHECK(receive_type(buffer, sizeof(buffer), NULL) == RDP_FRAME_DONE);
    fd = memfd_with(408 * 4 * 334, true);
    helper_send(&frame, sizeof(frame), fd);
    close(fd);
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_FRAME_DONE);
    struct rdp_frame_done done;
    memcpy(&done, buffer, sizeof(done));
    CHECK(done.serial == 7);
    // The decoration tree is the window tree's first child; its second child holds the frame.
    struct wlr_scene_tree *deco_tree = NULL;
    wl_list_for_each(child, &window_tree->children, link) {
        deco_tree = wlr_scene_tree_from_node(child);
        break;
    }
    CHECK(deco_tree && deco_tree->node.enabled);
    struct wlr_scene_tree *frame_tree = NULL;
    int index = 0;
    wl_list_for_each(child, &deco_tree->children, link) {
        if (index++ == 1) frame_tree = wlr_scene_tree_from_node(child);
    }
    CHECK(frame_tree != NULL);
    struct wlr_scene_buffer *top = NULL, *right = NULL;
    if (frame_tree) {
        wl_list_for_each(child, &frame_tree->children, link) {
            if (child->type != WLR_SCENE_NODE_BUFFER || !child->enabled) continue;
            struct wlr_scene_buffer *b = wlr_scene_buffer_from_node(child);
            enabled_buffers++;
            if (child->x == 0 && child->y == 0) top = b;
            if (child->x == 404 && child->y == 30) right = b;
            CHECK(decoration_owns_node(decoration, child));
        }
    }
    CHECK(enabled_buffers == 4);
    CHECK(top && top->dst_width == 408 && top->dst_height == 30);
    CHECK(right && right->dst_width == 4 && right->dst_height == 300);
    CHECK(!decoration_owns_node(decoration, &window_tree->node));

    // The client grows: the strips follow before the next frame comes.
    struct decoration_state bigger = state;
    bigger.width = 500;
    decoration_set_state(decoration, &bigger);
    CHECK(receive_type(buffer, sizeof(buffer), NULL) == RDP_WINDOW_STATE);
    CHECK(top && top->dst_width == 508);
    CHECK(extents_calls == 1);  // the borders didn't change

    // Pointer on the titlebar: motion and press go to the decoration.
    decoration_pointer_motion(decoration, 100, 10, 1000);
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_POINTER);
    struct rdp_pointer pointer;
    memcpy(&pointer, buffer, sizeof(pointer));
    CHECK(pointer.kind == RDP_POINTER_MOTION && pointer.x == 100 && pointer.y == 10);
    CHECK(cursor_calls == 1 && strcmp(last_cursor, "default") == 0);
    decoration_pointer_button(decoration, BTN_LEFT, true, 1001, 0);
    CHECK(receive_type(buffer, sizeof(buffer), NULL) == RDP_POINTER);
    memcpy(&pointer, buffer, sizeof(pointer));
    CHECK(pointer.kind == RDP_POINTER_PRESS && pointer.button == RDP_BUTTON_LEFT && pointer.buttons == RDP_BUTTON_LEFT);
    struct rdp_press_result result = {.header = {.type = RDP_PRESS_RESULT, .window = id},
        .button = RDP_BUTTON_LEFT, .accepted = 0, .section = RDP_SECTION_TITLEBAR};
    helper_send(&result, sizeof(result), -1);
    // Under the drag distance (10, Manhattan): no move yet.
    decoration_pointer_motion(decoration, 104, 14, 1002);
    CHECK(grab_calls == 0);
    decoration_pointer_motion(decoration, 108, 14, 1003);
    CHECK(grab_calls == 1 && last_edges == WLR_EDGE_NONE);
    decoration_grab_ended(decoration);
    drain();

    // A press a button took does nothing more.
    decoration_pointer_button(decoration, BTN_LEFT, true, 3000, 0);
    result.accepted = 1;
    helper_send(&result, sizeof(result), -1);
    decoration_pointer_motion(decoration, 160, 14, 3001);
    CHECK(grab_calls == 1);
    decoration_pointer_button(decoration, BTN_LEFT, false, 3002, 0);
    drain();

    // A button's tooltip goes by the cursor, as Qt places one, and goes away when the pointer leaves.
    struct rdp_tooltip tip = {.header = {.type = RDP_TOOLTIP, .window = id}, .present = 1,
        .scale = RDP_SCALE_DENOMINATOR * 2, .image_width = 120, .image_height = 40, .stride = 480};
    helper_send(&tip, sizeof(tip), memfd_with(480 * 40, false));
    CHECK(!tooltip_shown());  // pixels in an fd that can shrink are refused
    helper_send(&tip, sizeof(tip), memfd_with(480 * 40, true));
    struct wlr_scene_buffer *shown = tooltip_buffer();
    CHECK(tooltip_shown() && shown->dst_width == 60 && shown->dst_height == 20);
    CHECK(shown && shown->node.x == 502 && shown->node.y == 324);
    struct rdp_tooltip hide_tip = {.header = {.type = RDP_TOOLTIP, .window = id}};
    helper_send(&hide_tip, sizeof(hide_tip), -1);
    CHECK(!tooltip_shown());
    helper_send(&tip, sizeof(tip), memfd_with(480 * 40, true));
    CHECK(tooltip_shown());
    decoration_pointer_leave(decoration);
    CHECK(!tooltip_shown());
    helper_send(&tip, sizeof(tip), memfd_with(480 * 40, true));  // crossed the leave: dropped
    CHECK(!tooltip_shown());
    decoration_pointer_motion(decoration, 160, 14, 3003);
    helper_send(&tip, sizeof(tip), memfd_with(480 * 40, true));
    CHECK(tooltip_shown());
    decoration_pointer_button(decoration, BTN_LEFT, true, 3004, 0);
    CHECK(!tooltip_shown());  // a press takes it down
    helper_send(&result, sizeof(result), -1);
    decoration_pointer_button(decoration, BTN_LEFT, false, 3005, 0);
    drain();

    // Double click on the titlebar: maximise (TitlebarDoubleClickCommand).
    result.accepted = 0;
    decoration_pointer_button(decoration, BTN_LEFT, true, 4000, 0);
    helper_send(&result, sizeof(result), -1);
    decoration_pointer_button(decoration, BTN_LEFT, false, 4001, 0);
    decoration_pointer_button(decoration, BTN_LEFT, true, 4002, 0);
    helper_send(&result, sizeof(result), -1);
    CHECK(request_calls == 1 && last_request == DECORATION_REQUEST_TOGGLE_MAXIMIZE);
    decoration_pointer_button(decoration, BTN_LEFT, false, 4003, 0);
    drain();

    // The right edge: the cursor changes and a drag resizes.
    const struct rdp_section_message section = {.header = {.type = RDP_SECTION, .window = id},
        .section = RDP_SECTION_RIGHT};
    decoration_pointer_motion(decoration, 506, 100, 5000);
    helper_send(&section, sizeof(section), -1);
    CHECK(strcmp(last_cursor, "e-resize") == 0);
    CHECK(strcmp(decoration_cursor(decoration), "e-resize") == 0);
    decoration_pointer_button(decoration, BTN_LEFT, true, 6000, 0);
    result.section = RDP_SECTION_RIGHT;
    helper_send(&result, sizeof(result), -1);
    decoration_pointer_motion(decoration, 530, 100, 6001);
    CHECK(grab_calls == 2 && last_edges == WLR_EDGE_RIGHT);
    decoration_grab_ended(decoration);
    drain();

    // Requests from buttons pass through; unknown ones don't.
    struct rdp_request req = {.header = {.type = RDP_REQUEST, .window = id}, .kind = RDP_REQUEST_CLOSE};
    helper_send(&req, sizeof(req), -1);
    CHECK(request_calls == 2 && last_request == DECORATION_REQUEST_CLOSE);
    req.kind = 999;
    helper_send(&req, sizeof(req), -1);
    CHECK(request_calls == 2);
    // A message of the wrong size is ignored.
    helper_send(&req, sizeof(req) - 4, -1);
    CHECK(request_calls == 2);

    // Touch: the first finger is the left button; others are swallowed; a drag moves; lifting leaves.
    drain();
    const int grabs_before = grab_calls;
    CHECK(decoration_touch_down(decoration, 7, 200, 12, 7000, 0));
    CHECK(decoration_touching(decoration));
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_POINTER);
    memcpy(&pointer, buffer, sizeof(pointer));
    CHECK(pointer.kind == RDP_POINTER_MOTION && pointer.x == 200 && pointer.y == 12);
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_POINTER);
    memcpy(&pointer, buffer, sizeof(pointer));
    CHECK(pointer.kind == RDP_POINTER_PRESS && pointer.button == RDP_BUTTON_LEFT);
    result.button = RDP_BUTTON_LEFT;
    result.accepted = 0;
    result.section = RDP_SECTION_TITLEBAR;
    helper_send(&result, sizeof(result), -1);
    CHECK(decoration_touch_down(decoration, 8, 300, 12, 7001, 0));  // second finger: swallowed
    CHECK(helper_receive(buffer, sizeof(buffer)) == 0);
    CHECK(decoration_touch_motion(decoration, 8, 320, 12, 7002));   // its motion too
    CHECK(helper_receive(buffer, sizeof(buffer)) == 0);
    CHECK(decoration_touch_motion(decoration, 7, 230, 12, 7003));
    CHECK(grab_calls == grabs_before + 1 && last_edges == WLR_EDGE_NONE);
    decoration_grab_ended(decoration);
    drain();
    CHECK(decoration_touch_up(decoration, 7, 7004, 0));
    CHECK(!decoration_touching(decoration));
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_POINTER);
    memcpy(&pointer, buffer, sizeof(pointer));
    CHECK(pointer.kind == RDP_POINTER_RELEASE);
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_POINTER);
    memcpy(&pointer, buffer, sizeof(pointer));
    CHECK(pointer.kind == RDP_POINTER_LEAVE);
    CHECK(!decoration_touch_up(decoration, 8, 7005, 0));  // nothing held any more: not ours
    // A cancelled finger releases away from the buttons.
    CHECK(decoration_touch_down(decoration, 9, 200, 12, 7100, 0));
    drain();
    decoration_touch_cancel(decoration);
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_POINTER);
    memcpy(&pointer, buffer, sizeof(pointer));
    CHECK(pointer.kind == RDP_POINTER_RELEASE && pointer.x < 0);
    drain();

    // A one-way maximize reaches the helper as one axis only.
    struct decoration_state vertical = bigger;
    vertical.maximized_vertical = true;
    decoration_set_state(decoration, &vertical);
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_WINDOW_STATE);
    memcpy(&sent_state, buffer, sizeof(sent_state));
    CHECK((sent_state.flags & RDP_STATE_MAXIMIZED_VERTICALLY) && !(sent_state.flags & RDP_STATE_MAXIMIZED_HORIZONTALLY));
    decoration_set_state(decoration, &bigger);
    drain();

    // Fullscreen hides the frame and gives the space back.
    struct decoration_state fullscreen = bigger;
    fullscreen.fullscreen = true;
    decoration_set_state(decoration, &fullscreen);
    CHECK(extents_calls == 2 && decoration_extents(decoration).top == 0);
    CHECK(!deco_tree->node.enabled);
    decoration_set_state(decoration, &bigger);
    CHECK(extents_calls == 3 && decoration_extents(decoration).top == 30);
    drain();

    // The client asks to draw its own: the helper forgets the window.
    decoration_set_wanted(decoration, false);
    CHECK(receive_type(buffer, sizeof(buffer), NULL) == RDP_WINDOW_DESTROY);
    CHECK(decoration_extents(decoration).top == 0);
    decoration_set_wanted(decoration, true);
    CHECK(receive_type(buffer, sizeof(buffer), &got) == RDP_WINDOW_NEW);
    drain();
    helper_send(&borders, sizeof(borders), -1);
    CHECK(decoration_extents(decoration).top == 30);

    // The plug-in goes away (NoPlugin set): back to client-side.
    hello(0);
    CHECK(ready_calls == 2 && !last_ready && decoration_extents(decoration).top == 0);

    // The helper closing its end counts as gone.
    hello(1);
    drain();
    close(helper_fd);
    pump();
    CHECK(!decoration_manager_ready(manager));

    decoration_destroy(decoration);
    decoration_manager_destroy(manager);
    wlr_scene_node_destroy(&scene->tree.node);
    wl_event_loop_destroy(loop);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
