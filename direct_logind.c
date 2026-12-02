#include "direct_logind.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/backend.h>
#include <wlr/config.h>
#include <wlr/util/log.h>

#if defined(MYTOP_HAVE_LOGIND) && WLR_HAS_DRM_BACKEND && WLR_HAS_SESSION
#include <systemd/sd-login.h>
#include <unistd.h>
#include <wlr/backend/drm.h>
#include <wlr/backend/multi.h>
#include <wlr/backend/session.h>
#if WLR_HAS_LIBINPUT_BACKEND
#include <wlr/backend/libinput.h>
#endif

struct login_identity {
    char *id;
    char *seat;
};

static bool verify_login(struct login_identity *identity) {
    uid_t uid;
    char *class = NULL;
    bool verified = sd_pid_get_session(getpid(), &identity->id) >= 0
        && sd_session_get_uid(identity->id, &uid) >= 0 && uid == getuid() && uid == geteuid()
        && sd_session_get_class(identity->id, &class) >= 0 && strcmp(class, "user") == 0
        && sd_session_is_remote(identity->id) == 0 && sd_session_is_active(identity->id) > 0
        && sd_session_get_seat(identity->id, &identity->seat) >= 0 && *identity->seat;
    free(class);
    return verified;
}

struct backend_types {
    bool drm, other;
};

static void inspect_backend(struct wlr_backend *backend, void *data) {
    struct backend_types *types = data;
    if (wlr_backend_is_drm(backend)) {
        types->drm = true;
        return;
    }
#if WLR_HAS_LIBINPUT_BACKEND
    if (wlr_backend_is_libinput(backend)) {
        return;
    }
#endif
    types->other = true;
}

static bool owns_direct_backend(struct wlr_backend *backend, struct wlr_session *session,
        const struct login_identity *identity) {
    if (!session || !session->active || strcmp(session->seat, identity->seat) != 0
            || sd_session_is_active(identity->id) <= 0) {
        return false;
    }
    struct backend_types types = {0};
    wlr_multi_for_each_backend(backend, inspect_backend, &types);
    return types.drm && !types.other;
}
#endif

struct wlr_backend *direct_logind_backend_create(struct wl_event_loop *loop, struct wlr_session **session_out) {
    *session_out = NULL;
#if defined(MYTOP_HAVE_LOGIND) && WLR_HAS_DRM_BACKEND && WLR_HAS_SESSION
    const char *configured_backend = getenv("LIBSEAT_BACKEND");
    const char *configured_wlroots = getenv("WLR_BACKENDS");
    const bool set_backend_temporarily = !configured_backend;
    const bool explicit_drm = !configured_wlroots || strcmp(configured_wlroots, "drm") == 0
        || strcmp(configured_wlroots, "drm,libinput") == 0 || strcmp(configured_wlroots, "libinput,drm") == 0;
    if (!explicit_drm || getenv("WAYLAND_DISPLAY") || getenv("WAYLAND_SOCKET") || getenv("DISPLAY")
            || (configured_backend && strcmp(configured_backend, "logind") != 0)) {
        wlr_log(WLR_ERROR, "Direct logind ownership requires a non-nested login using libseat's logind backend");
        return NULL;
    }

    struct login_identity identity = {0};
    struct wlr_backend *backend = NULL;
    if (!verify_login(&identity)) {
        wlr_log(WLR_ERROR, "The compositor PID does not belong to an active local logind user session");
        goto out;
    }
    // Bind libseat to the verified ID rather than its inherited hint or display-session fallback.
    if (setenv("XDG_SESSION_ID", identity.id, 1) < 0
            || (set_backend_temporarily && setenv("LIBSEAT_BACKEND", "logind", 1) < 0)) {
        wlr_log(WLR_ERROR, "Could not prepare the verified logind session environment");
        goto out;
    }

    struct wlr_session *session = NULL;
    backend = wlr_backend_autocreate(loop, &session);
    if (set_backend_temporarily) {
        unsetenv("LIBSEAT_BACKEND");
    }
    if (backend && !owns_direct_backend(backend, session, &identity)) {
        wlr_log(WLR_ERROR, "The opened backend does not exclusively serve the verified active DRM seat");
        wlr_backend_destroy(backend);
        backend = NULL;
    }
    if (backend) {
        *session_out = session;
    }

out:
    free(identity.seat);
    free(identity.id);
    return backend;
#else
    (void)loop;
    wlr_log(WLR_ERROR, "Direct logind ownership is unavailable in this compositor build");
    return NULL;
#endif
}
