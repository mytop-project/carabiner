#ifndef MYTOP_WINDOW_CAPTURE_H
#define MYTOP_WINDOW_CAPTURE_H

#include <stdbool.h>
#include <stdint.h>

struct wl_display;
struct wl_client;
struct wl_global;
struct wlr_xdg_toplevel;
struct window_capture;

/* Delivers remote input to the shared window. The capture checks that control
 * is granted and turns frame pixels into surface-local coordinates; the
 * compositor checks everything else and drops what it cannot deliver. Each
 * call gets the data given to window_capture_create. */
struct window_control_ops {
    void (*pointer_motion)(void *data, double sx, double sy);
    void (*pointer_button)(void *data, uint32_t button, bool pressed);
    void (*pointer_axis)(void *data, bool horizontal, double notches);
    void (*key)(void *data, uint32_t key, bool pressed);
    /* Releases every key and button the remote side holds. */
    void (*release_all)(void *data);
};

struct window_capture *window_capture_create(struct wl_display *display,
    void (*ended)(void *data), const struct window_control_ops *control, void *data);
void window_capture_destroy(struct window_capture *capture);
bool window_capture_capable(struct wlr_xdg_toplevel *target);
/* Takes ownership of fd on both success and failure. */
bool window_capture_grant(struct window_capture *capture, struct wlr_xdg_toplevel *target, int fd);
void window_capture_revoke(struct window_capture *capture);
/* Control is a second grant for the shared window. It ends with the share. */
void window_capture_set_control(struct window_capture *capture, bool granted);
bool window_capture_control_granted(const struct window_capture *capture);
bool window_capture_controls_global(const struct window_capture *capture, const struct wl_global *global);
bool window_capture_is_client(const struct window_capture *capture, const struct wl_client *client);

#endif
