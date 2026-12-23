#pragma once

#include <stdbool.h>
#include <wayland-server-core.h>

// The session lock as logind sees it (tracker #1017 P3, design #1020 L1).
//
// KDE's kscreenlocker (ksldapp.cpp, logind.cpp) tells logind when the screen
// locks and unlocks with org.freedesktop.login1.Session.SetLockedHint, and
// locks when logind sends its session the Lock signal (`loginctl
// lock-session`). Carabiner is Lavender's lock daemon, so it does the same
// here for the compositor's own login session.
//
// One difference from KDE, on purpose: the session's Unlock signal is ignored.
// polkit lets any process of the active user send it without a password, and
// Lavender only unlocks after the lock screen authenticates (tracker #1004).
//
// If the session's LockedHint is already true when the module first reaches
// logind and the compositor has not said what its state is, it asks for a lock,
// as KDE does after reconnecting to logind.

struct lock_logind_callbacks {
    void *data;
    // logind asked for a lock, or LockedHint was already true at start.
    void (*lock)(void *data);
};

struct lock_logind;

// The compositor's own logind session on the system bus. `locked` is the
// compositor's lock state at creation. Retries with backoff while logind or
// the system bus is away. NULL without libsystemd or without a logind session.
struct lock_logind *lock_logind_create(struct wl_event_loop *loop, bool locked,
    const struct lock_logind_callbacks *callbacks);

// The same on a bus the caller holds (tests: a direct connection to a fake
// logind). `session_path` is the session's object path and `logind_owner` the
// sender name that logind's signals must carry; `locked_known` false means the
// compositor's state is not known yet, so LockedHint is read first.
struct lock_logind *lock_logind_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
    const char *session_path, const char *logind_owner, bool locked_known, bool locked,
    const struct lock_logind_callbacks *callbacks);

void lock_logind_destroy(struct lock_logind *lock);

// The compositor's lock state changed. Sends SetLockedHint when it differs
// from what logind was last told. Safe with NULL.
void lock_logind_set_locked(struct lock_logind *lock, bool locked);
