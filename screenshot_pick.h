// The interactive pick behind ScreenShot2's CaptureInteractive (tracker #1040, item 01; KWin 6.8
// screenshotdbusinterface2.cpp and the window selector in workspace.cpp's startInteractiveWindowSelection).
//
// The person picks one window (kind 0) or one screen (kind 1) by clicking it; Escape or a right click cancels. This
// module is only the selection model: it holds the screens, what is highlighted, which button presses count and the
// timeout, and decides the outcome. It has no Wayland, no bus and no pixels, so all of it is unit-tested. main.c feeds
// it the seat's own pointer, touch and keys (never a client's) and draws the banner and the highlight.
//
// Rules, as in the design on tracker #1040:
//  - like KWin, a click is acted on when its button is released and no other button is still down;
//  - a button that was already down when the pick started counts for nothing: only a press that began during the pick
//    can pick or cancel, so a click that was meant for the asking program cannot pick by accident;
//  - a click where there is nothing to pick (no window, or between screens) leaves the pick up;
//  - no pick within SHOT_PICK_TIMEOUT_MS is a cancel.
#ifndef MYTOP_SCREENSHOT_PICK_H
#define MYTOP_SCREENSHOT_PICK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "screenshot_policy.h"

#define SHOT_PICK_TIMEOUT_MS 30000
#define SHOT_PICK_NAME_MAX 64

enum shot_pick_kind { SHOT_PICK_WINDOW = 0, SHOT_PICK_SCREEN = 1 };

enum shot_pick_state { SHOT_PICK_IDLE, SHOT_PICK_ACTIVE, SHOT_PICK_PICKED, SHOT_PICK_CANCELLED };

enum shot_pick_button { SHOT_PICK_BUTTON_LEFT = 0, SHOT_PICK_BUTTON_RIGHT = 1, SHOT_PICK_BUTTON_MIDDLE = 2,
    SHOT_PICK_BUTTON_OTHER = 3 };

enum shot_pick_key { SHOT_PICK_KEY_ACCEPT, SHOT_PICK_KEY_CANCEL, SHOT_PICK_KEY_OTHER };

// What is under a point: the window the host found there (topmost pickable, or NULL) and its box.
struct shot_pick_point {
    double x, y;
    void *window;
    struct shot_rect window_box;
};

// A highlighted or picked thing. For a window, `window` is the host's token and `screen` is SIZE_MAX; for a screen,
// `window` is NULL and `screen` indexes the screens given to shot_pick_begin.
struct shot_pick_target {
    bool any;
    void *window;
    size_t screen;
    struct shot_rect box;
};

struct shot_pick {
    enum shot_pick_kind kind;
    enum shot_pick_state state;
    struct shot_screen screens[SHOT_MAX_SOURCES];
    char names[SHOT_MAX_SOURCES][SHOT_PICK_NAME_MAX];
    size_t screen_count;
    uint64_t started_ms;
    uint32_t held_at_start;   // bits of enum shot_pick_button down when the pick began
    uint32_t down;            // bits down now
    uint32_t pressed_during;  // bits whose press began during the pick
    struct shot_pick_target hover;
    struct shot_pick_target result;
};

// Starts a pick. Screens are copied (names too). `held` is the bit mask of buttons already down. False, and the state
// CANCELLED, when the kind is unknown or there is no screen.
bool shot_pick_begin(struct shot_pick *pick, enum shot_pick_kind kind, const struct shot_screen *screens,
    size_t count, uint32_t held, uint64_t now_ms);

// The pointer moved. True when the highlighted target changed.
bool shot_pick_hover(struct shot_pick *pick, const struct shot_pick_point *point);

// A button went down or up at `point`. Returns the state afterwards.
enum shot_pick_state shot_pick_button(struct shot_pick *pick, enum shot_pick_button button, bool pressed,
    const struct shot_pick_point *point);

// A key was pressed (Return, Enter and Space accept what is under `point`; Escape cancels).
enum shot_pick_state shot_pick_key(struct shot_pick *pick, enum shot_pick_key key, const struct shot_pick_point *point);

// Cancels when the time is up. Returns the state afterwards.
enum shot_pick_state shot_pick_tick(struct shot_pick *pick, uint64_t now_ms);

// Cancels an active pick (lock, caller gone, prompt, shutdown).
void shot_pick_cancel(struct shot_pick *pick);

bool shot_pick_active(const struct shot_pick *pick);

// The name of the screen picked or highlighted, or NULL.
const char *shot_pick_screen_name(const struct shot_pick *pick, const struct shot_pick_target *target);

// The banner text: names the asking program by the executable path the system reports.
void shot_pick_banner(enum shot_pick_kind kind, const char *caller_exe, char *out, size_t size);

#endif
