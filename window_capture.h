#ifndef MYTOP_WINDOW_CAPTURE_H
#define MYTOP_WINDOW_CAPTURE_H

#include <stdbool.h>

struct wl_display;
struct wl_client;
struct wl_global;
struct wlr_xdg_toplevel;
struct window_capture;

struct window_capture *window_capture_create(struct wl_display *display,
    void (*ended)(void *data), void *data);
void window_capture_destroy(struct window_capture *capture);
bool window_capture_capable(struct wlr_xdg_toplevel *target);
/* Takes ownership of fd on both success and failure. */
bool window_capture_grant(struct window_capture *capture, struct wlr_xdg_toplevel *target, int fd);
void window_capture_revoke(struct window_capture *capture);
bool window_capture_controls_global(const struct window_capture *capture, const struct wl_global *global);
bool window_capture_is_client(const struct window_capture *capture, const struct wl_client *client);

#endif
