#ifndef MYTOP_DIRECT_LOGIND_H
#define MYTOP_DIRECT_LOGIND_H

struct wl_event_loop;
struct wlr_backend;
struct wlr_session;

/* Open a DRM backend bound to the compositor process's verified logind login. */
struct wlr_backend *direct_logind_backend_create(struct wl_event_loop *loop, struct wlr_session **session_out);

#endif
