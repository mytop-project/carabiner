// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// The messages between carabiner and rainbow-decoration, the helper that runs KDE's window decoration plug-ins
// (KDecoration: Breeze, Aurorae) outside the compositor. One SOCK_SEQPACKET socket, one message per packet,
// both sides on the same machine and build, so the structs travel as they are. Pixels come as sealed memfds
// (F_SEAL_SHRINK) passed with SCM_RIGHTS on RDP_FRAME and RDP_SHADOW. Shared by decoration.c (C) and
// tools/rainbow-decoration.cpp (C++); the API is described in docs/decoration-helper-protocol.md.

#include <stdint.h>

#define RDP_VERSION 1u
#define RDP_MAX_TEXT 512u            // title and app id bytes, no terminator on the wire
#define RDP_MAX_ATLAS_SIDE 16384u    // pixels
#define RDP_MAX_SHADOW_SIDE 2048u    // pixels
#define RDP_MAX_TOOLTIP_SIDE 4096u  // pixels
#define RDP_MAX_BORDER 512           // logical pixels, any one border
#define RDP_SCALE_DENOMINATOR 120u   // scales travel as scale * 120 (wp-fractional-scale's unit)

enum rdp_type {
    // carabiner -> helper
    RDP_WINDOW_NEW = 1,
    RDP_WINDOW_STATE = 2,
    RDP_WINDOW_TITLE = 3,
    RDP_WINDOW_APP_ID = 4,
    RDP_WINDOW_DESTROY = 5,
    RDP_POINTER = 6,
    RDP_FRAME_DONE = 7,
    // helper -> carabiner
    RDP_HELLO = 100,
    RDP_BORDERS = 101,
    RDP_FRAME = 102,
    RDP_SHADOW = 103,
    RDP_SECTION = 104,
    RDP_PRESS_RESULT = 105,
    RDP_REQUEST = 106,
    RDP_TOOLTIP = 107,
};

struct rdp_header {
    uint32_t type;
    uint32_t window;  // carabiner's id for the window; 0 in RDP_HELLO
};

// Window state, as KDecoration's DecoratedWindow reads it.
enum rdp_state_flag {
    RDP_STATE_ACTIVE = 1u << 0,
    RDP_STATE_MAXIMIZED_HORIZONTALLY = 1u << 1,
    RDP_STATE_MAXIMIZED_VERTICALLY = 1u << 2,
    RDP_STATE_CLOSEABLE = 1u << 3,
    RDP_STATE_MAXIMIZABLE = 1u << 4,
    RDP_STATE_MINIMIZABLE = 1u << 5,
    RDP_STATE_MOVABLE = 1u << 6,
    RDP_STATE_RESIZABLE = 1u << 7,
    RDP_STATE_MODAL = 1u << 8,
    RDP_STATE_KEEP_ABOVE = 1u << 9,
    RDP_STATE_KEEP_BELOW = 1u << 10,
    RDP_STATE_ON_ALL_DESKTOPS = 1u << 11,
};

// Screen edges the window touches when tiled (Qt::Edges values).
enum rdp_edge {
    RDP_EDGE_TOP = 0x1,
    RDP_EDGE_LEFT = 0x2,
    RDP_EDGE_RIGHT = 0x4,
    RDP_EDGE_BOTTOM = 0x8,
};

struct rdp_window_state {
    struct rdp_header header;  // RDP_WINDOW_STATE
    uint32_t flags;            // rdp_state_flag
    uint32_t adjacent_edges;   // rdp_edge
    int32_t width, height;     // client area, logical pixels
    uint32_t scale;            // display scale * RDP_SCALE_DENOMINATOR
};

// RDP_WINDOW_TITLE and RDP_WINDOW_APP_ID: header then up to RDP_MAX_TEXT bytes of UTF-8.
struct rdp_text {
    struct rdp_header header;
    char text[RDP_MAX_TEXT];
};

enum rdp_pointer_kind {
    RDP_POINTER_MOTION = 1,   // hover move; the first one after a leave is the enter
    RDP_POINTER_LEAVE = 2,
    RDP_POINTER_PRESS = 3,
    RDP_POINTER_RELEASE = 4,
    RDP_POINTER_AXIS = 5,
};

enum rdp_button {  // Qt::MouseButton values
    RDP_BUTTON_LEFT = 0x1,
    RDP_BUTTON_RIGHT = 0x2,
    RDP_BUTTON_MIDDLE = 0x4,
    RDP_BUTTON_BACK = 0x8,
    RDP_BUTTON_FORWARD = 0x10,
};

enum rdp_modifier {
    RDP_MODIFIER_SHIFT = 0x1,
    RDP_MODIFIER_CONTROL = 0x2,
    RDP_MODIFIER_ALT = 0x4,
    RDP_MODIFIER_META = 0x8,
};

struct rdp_pointer {
    struct rdp_header header;  // RDP_POINTER
    uint32_t kind;             // rdp_pointer_kind
    double x, y;               // logical pixels from the frame's top-left corner
    uint32_t button;           // rdp_button: the one pressed or released
    uint32_t buttons;          // rdp_button: all held after this event
    uint32_t modifiers;        // rdp_modifier
    uint32_t time_msec;
    int32_t axis_horizontal;   // RDP_POINTER_AXIS: 0 vertical, 1 horizontal
    int32_t axis_delta;        // in 1/120 of a wheel step, Qt's angleDelta sign (positive: away from the user)
};

// The helper drew a frame and may reuse the memfd now.
struct rdp_frame_done {
    struct rdp_header header;  // RDP_FRAME_DONE
    uint32_t serial;
};

enum rdp_double_click_command {  // kwinrc [Windows] TitlebarDoubleClickCommand
    RDP_DOUBLE_CLICK_NOTHING = 0,
    RDP_DOUBLE_CLICK_MAXIMIZE = 1,
    RDP_DOUBLE_CLICK_MINIMIZE = 2,
    RDP_DOUBLE_CLICK_CLOSE = 3,
};

// Sent once the plug-in is loaded (or failed), and again when the settings change.
struct rdp_hello {
    struct rdp_header header;  // RDP_HELLO, window 0
    uint32_t version;          // RDP_VERSION
    uint32_t ready;            // 1: a decoration plug-in is loaded; 0: clients draw their own
    uint32_t double_click_msec;
    uint32_t drag_distance;    // logical pixels
    uint32_t titlebar_double_click;  // rdp_double_click_command
};

struct rdp_rect {
    int32_t x, y, width, height;
};

struct rdp_borders {
    struct rdp_header header;  // RDP_BORDERS
    int32_t left, top, right, bottom;  // logical pixels around the client area
    int32_t resize_left, resize_top, resize_right, resize_bottom;  // input-only, outside the borders
    struct rdp_rect titlebar;  // logical, frame coordinates
};

// The four frame strips in one atlas, in the memfd that comes with the message.
struct rdp_frame {
    struct rdp_header header;  // RDP_FRAME
    uint32_t serial;
    uint32_t scale;            // the atlas is drawn at this scale (* RDP_SCALE_DENOMINATOR)
    int32_t width, height;     // logical frame size the strips were drawn for
    int32_t left, top, right, bottom;  // borders they were drawn with
    uint32_t atlas_width, atlas_height, stride;  // pixels, pixels, bytes; ARGB8888 premultiplied
    struct rdp_rect top_rect, bottom_rect, left_rect, right_rect;  // pixel rects in the atlas
};

// The decoration's shadow (KDecoration3::DecorationShadow), drawn as nine slices around the frame.
struct rdp_shadow {
    struct rdp_header header;  // RDP_SHADOW
    uint32_t present;          // 0: no shadow, no fd
    uint32_t image_width, image_height, stride;  // ARGB8888 premultiplied, logical == pixels
    int32_t padding_left, padding_top, padding_right, padding_bottom;  // how far it reaches past the frame
    struct rdp_rect inner;     // the image's centre slice
};

enum rdp_section {  // Qt::WindowFrameSection values
    RDP_SECTION_NONE = 0,
    RDP_SECTION_LEFT = 1,
    RDP_SECTION_TOP_LEFT = 2,
    RDP_SECTION_TOP = 3,
    RDP_SECTION_TOP_RIGHT = 4,
    RDP_SECTION_RIGHT = 5,
    RDP_SECTION_BOTTOM_RIGHT = 6,
    RDP_SECTION_BOTTOM = 7,
    RDP_SECTION_BOTTOM_LEFT = 8,
    RDP_SECTION_TITLEBAR = 9,
};

struct rdp_section_message {
    struct rdp_header header;  // RDP_SECTION
    uint32_t section;          // rdp_section under the pointer
};

// Whether the decoration took a press (a button did), and the section it was on.
struct rdp_press_result {
    struct rdp_header header;  // RDP_PRESS_RESULT
    uint32_t button;           // rdp_button
    uint32_t accepted;
    uint32_t section;
};

enum rdp_request_kind {  // KDecoration3::DecoratedWindowPrivate::request*
    RDP_REQUEST_CLOSE = 1,
    RDP_REQUEST_MINIMIZE = 2,
    RDP_REQUEST_TOGGLE_MAXIMIZE = 3,
    RDP_REQUEST_CONTEXT_HELP = 4,
    RDP_REQUEST_TOGGLE_ON_ALL_DESKTOPS = 5,
    RDP_REQUEST_TOGGLE_SHADE = 6,
    RDP_REQUEST_TOGGLE_KEEP_ABOVE = 7,
    RDP_REQUEST_TOGGLE_KEEP_BELOW = 8,
    RDP_REQUEST_SHOW_WINDOW_MENU = 9,
    RDP_REQUEST_TOGGLE_EXCLUDE_FROM_CAPTURE = 10,
    RDP_REQUEST_SHOW_APPLICATION_MENU = 11,
};

struct rdp_request {
    struct rdp_header header;  // RDP_REQUEST
    uint32_t kind;             // rdp_request_kind
    uint32_t buttons;          // TOGGLE_MAXIMIZE: the buttons that clicked
    struct rdp_rect rect;      // SHOW_*_MENU: the button's rect, frame coordinates
};

// A button's tooltip, drawn by the helper the way KWin shows one (QToolTip::showText at the cursor, after
// KWin's wake-up delay; DecoratedWindowImpl::requestShowToolTip). Carabiner places it by the cursor and drops
// it when the pointer leaves the frame or presses.
struct rdp_tooltip {
    struct rdp_header header;  // RDP_TOOLTIP
    uint32_t present;          // 0: hide, no fd
    uint32_t scale;            // drawn at this scale (* RDP_SCALE_DENOMINATOR); logical size = pixels / scale
    uint32_t image_width, image_height, stride;  // ARGB8888 premultiplied
};
