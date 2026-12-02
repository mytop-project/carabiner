#ifndef MYTOP_SLEEP_LOGIND_H
#define MYTOP_SLEEP_LOGIND_H

struct server;
struct sleep_logind;
struct wl_event_loop;
struct wlr_session;

struct sleep_logind *sleep_logind_create(struct wl_event_loop *loop,
    struct wlr_session *session, struct server *server);
void sleep_logind_destroy(struct sleep_logind *sleep);

#endif
