// KWin's screenshot service for KDE tools (tracker issue 1017, piece H, item K20): org.kde.KWin.ScreenShot2 at
// /org/kde/KWin/ScreenShot2 on its own bus name, as KWin 6.8 serves it (src/plugins/screenshot/
// screenshotdbusinterface2.cpp). Spectacle 6.8 calls it for every capture.
//
// Who may call is screenshot_policy.h's decision (display control is a secure privilege, tracker issue 1004); never
// while the session is locked. The compositor does not touch pixels: each call runs the screenshot helper
// (tools/mytop-screenshot.c, raw mode) on a private Wayland connection that alone sees the capture globals created
// here, and hands it the caller's pipe. The helper draws the picture the compositor planned and reports its size;
// the D-Bus reply goes out on that report and only then does the helper write the pixels, as KWin does. Calls run one
// at a time from a short queue. A window is drawn alone, from its own surfaces, into an offscreen buffer for the
// helper, so nothing on top of it shows.
//
// CaptureInteractive (tracker #1040, item 01): when the call reaches the front of the queue the host shows a pick
// (screenshot_pick.h); nothing is captured, and no helper runs, until the person has picked a window or a screen.
// Escape, a right click, the timeout, a lock or the caller leaving the bus answer Cancelled.
//
// Not done yet: hide-caller-windows is not honoured, so the service reports version 4.
#ifndef MYTOP_KWIN_SCREENSHOT_H
#define MYTOP_KWIN_SCREENSHOT_H

#include <stdbool.h>
#include <stddef.h>

#include "screenshot_policy.h"
#include "screenshot_pick.h"

struct wl_client;
struct wl_display;
struct wl_global;
struct wlr_allocator;
struct wlr_renderer;
struct wlr_surface;
struct wlr_xdg_surface;

struct kwin_screenshot_window {
    struct wlr_surface *surface;   // the window's main surface
    struct wlr_xdg_surface *xdg;   // NULL for an Xwayland window
    const char *title, *app_id;    // valid until the callback returns; may be NULL
    double scale;                  // the largest scale among the screens the window is on
};

// Ends a pick: `window` is the main surface of the window picked, or `screen` the name of the screen picked; both NULL
// when the pick was cancelled.
typedef void (*kwin_screenshot_pick_done_fn)(void *token, struct wlr_surface *window, const char *screen);

struct kwin_screenshot_host {
    void *data;
    struct wl_display *display;
    struct wlr_renderer *renderer;
    struct wlr_allocator *allocator;
    const char *helper;            // absolute path of mytop-screenshot
    bool (*locked)(void *data);
    // Every enabled screen in layout coordinates. Returns how many were written; names stay valid until the next call.
    size_t (*screens)(void *data, struct shot_screen *out, size_t max);
    // The name of the screen with the pointer, or NULL.
    const char *(*active_screen)(void *data);
    // The focused ordinary window. False when there is none.
    bool (*active_window)(void *data, struct kwin_screenshot_window *out);
    // The ordinary, mapped window whose main surface this is. False when it is gone or no longer one.
    bool (*window_for_surface)(void *data, struct wlr_surface *surface, struct kwin_screenshot_window *out);
    // Optional. Shows a pick naming `caller_exe`; returns false when nothing can be picked now. `done(token, ...)` is
    // then called exactly once, later (never from inside pick_begin), unless pick_cancel comes first. Without it,
    // CaptureInteractive answers Cancelled.
    bool (*pick_begin)(void *data, enum shot_pick_kind kind, const char *caller_exe, kwin_screenshot_pick_done_fn done,
        void *token);
    // Takes the pick off screen without calling `done`.
    void (*pick_cancel)(void *data);
    // Optional, for tests: decides who may capture in place of the system desktop-file policy.
    bool (*caller_allowed)(void *data, const char *exe, char *why, size_t why_size);
};

struct kwin_screenshot;

// Connects to the session bus and claims org.kde.KWin.ScreenShot2. NULL when there is no bus, the name is taken, the
// helper is missing, or the capture globals cannot be made. The host struct is copied.
struct kwin_screenshot *kwin_screenshot_create(const struct kwin_screenshot_host *host);
// The same on a bus the caller already holds (a test's private bus); does not claim the well-known name.
struct kwin_screenshot *kwin_screenshot_create_on_bus(const struct kwin_screenshot_host *host, void *sd_bus_handle);
// Refuses every waiting call, stops a running capture, releases the name.
void kwin_screenshot_destroy(struct kwin_screenshot *screenshot);

// For the compositor's global filter. True when this module decides about `global` for `client`; `visible` then says
// whether the client sees it. The capture globals are seen only by the running helper while unlocked, and the
// helper sees nothing else but wl_output and wl_shm.
bool kwin_screenshot_filter_global(const struct kwin_screenshot *screenshot, const struct wl_client *client,
    const struct wl_global *global, bool *visible);

#endif
