// SPDX-License-Identifier: GPL-3.0-only
/* Launch feedback in the compositor: startups, the task manager's activation feedback and the pointer icon. */
#define _GNU_SOURCE
#include "launch_session.h"
#include "activation_feedback.h"
#include "launch_feedback.h"

#include <drm_fourcc.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <wlr/interfaces/wlr_buffer.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/util/log.h>

extern char **environ;

#define MAX_STARTUPS 8
#define TICK_MS 16
#define HELPER_TIMEOUT_MS 2000
#define HELPER_MAX_SIZE 256

struct startup {
    bool used;
    char app_id[201];
    char token[160];
    char icon[LAUNCH_FEEDBACK_ICON_NAME_MAX];
    uint32_t feedback_id;
    int64_t started_ms, expires_ms;
};

struct pixel_buffer {
    struct wlr_buffer base;
    uint8_t *data;
    size_t stride;
};

struct launch_session {
    struct launch_session_host host;
    struct launch_feedback_config config;
    struct startup startups[MAX_STARTUPS];
    int current;                   // startup shown by the pointer, or -1
    int64_t current_started_ms;
    struct wl_event_source *tick, *expiry;
    struct wlr_scene_buffer *node;
    int icon_size;                 // logical size of the icon in the node
    // The icon helper for the current startup.
    pid_t helper_pid;
    int helper_fd;
    struct wl_event_source *helper_source, *helper_timer;
    uint8_t *helper_data;
    size_t helper_have, helper_want;
    int helper_pixels;             // requested pixel size (logical size times the output scale)
};

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void pixel_buffer_destroy(struct wlr_buffer *buffer) {
    struct pixel_buffer *pixels = wl_container_of(buffer, pixels, base);
    free(pixels->data);
    free(pixels);
}

static bool pixel_buffer_access(struct wlr_buffer *buffer, uint32_t flags, void **data, uint32_t *format,
        size_t *stride) {
    struct pixel_buffer *pixels = wl_container_of(buffer, pixels, base);
    if (flags & WLR_BUFFER_DATA_PTR_ACCESS_WRITE) return false;
    *data = pixels->data;
    *format = DRM_FORMAT_ARGB8888;
    *stride = pixels->stride;
    return true;
}

static void pixel_buffer_end_access(struct wlr_buffer *buffer) {
    (void)buffer;
}

static const struct wlr_buffer_impl pixel_buffer_impl = {
    .destroy = pixel_buffer_destroy,
    .begin_data_ptr_access = pixel_buffer_access,
    .end_data_ptr_access = pixel_buffer_end_access,
};

static void stop_helper(struct launch_session *session) {
    if (session->helper_source) wl_event_source_remove(session->helper_source);
    if (session->helper_timer) wl_event_source_remove(session->helper_timer);
    if (session->helper_fd >= 0) close(session->helper_fd);
    if (session->helper_pid > 0) kill(session->helper_pid, SIGKILL);
    free(session->helper_data);
    session->helper_source = session->helper_timer = NULL;
    session->helper_fd = -1;
    session->helper_pid = 0;
    session->helper_data = NULL;
    session->helper_have = session->helper_want = 0;
}

static void hide_icon(struct launch_session *session) {
    stop_helper(session);
    if (session->tick) {
        wl_event_source_remove(session->tick);
        session->tick = NULL;
    }
    if (session->node) wlr_scene_node_set_enabled(&session->node->node, false);
    session->current = -1;
}

static void place_icon(struct launch_session *session) {
    if (session->current < 0 || !session->node || !session->node->node.enabled) return;
    struct launch_session_pointer pointer = {0};
    session->host.pointer(session->host.data, &pointer);
    if (pointer.hidden) {
        wlr_scene_node_set_enabled(&session->node->node, false);
        return;
    }
    struct launch_feedback_frame frame;
    const int64_t elapsed = now_ms() - session->current_started_ms;
    launch_feedback_frame_at(session->host.cursor_size, session->config.bouncing,
        (uint32_t)(elapsed > 0 ? elapsed : 0), &frame);
    launch_feedback_clamp(session->host.cursor_size, (int)pointer.x, (int)pointer.y, pointer.box_x, pointer.box_y,
        pointer.box_width, pointer.box_height, &frame);
    wlr_scene_node_set_position(&session->node->node, (int)pointer.x + frame.dx, (int)pointer.y + frame.dy);
    wlr_scene_buffer_set_dest_size(session->node, frame.width, frame.height);
}

static int tick(void *data) {
    struct launch_session *session = data;
    place_icon(session);
    if (session->tick) wl_event_source_timer_update(session->tick, TICK_MS);
    return 0;
}

static void show_pixels(struct launch_session *session) {
    const int size = session->helper_pixels;
    struct pixel_buffer *pixels = calloc(1, sizeof(*pixels));
    if (!pixels) return;
    pixels->stride = (size_t)size * 4;
    pixels->data = session->helper_data + 8;
    // Move the pixels to the start of their own allocation.
    memmove(session->helper_data, session->helper_data + 8, pixels->stride * (size_t)size);
    pixels->data = session->helper_data;
    session->helper_data = NULL;
    wlr_buffer_init(&pixels->base, &pixel_buffer_impl, size, size);
    if (!session->node) {
        session->node = wlr_scene_buffer_create(session->host.layer, NULL);
        if (!session->node) {
            wlr_buffer_drop(&pixels->base);
            return;
        }
    }
    wlr_scene_buffer_set_buffer(session->node, &pixels->base);
    wlr_buffer_drop(&pixels->base);
    wlr_scene_node_raise_to_top(&session->node->node);
    wlr_scene_node_set_enabled(&session->node->node, true);
    place_icon(session);
    if (!session->tick) session->tick = wl_event_loop_add_timer(session->host.loop, tick, session);
    if (session->tick) wl_event_source_timer_update(session->tick, TICK_MS);
}

static int helper_readable(int fd, uint32_t mask, void *data) {
    struct launch_session *session = data;
    for (;;) {
        ssize_t n = read(fd, session->helper_data + session->helper_have, session->helper_want - session->helper_have);
        if (n > 0) {
            session->helper_have += (size_t)n;
            if (session->helper_have < session->helper_want) continue;
            break;
        }
        if (n < 0 && (errno == EINTR)) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && !(mask & (WL_EVENT_HANGUP | WL_EVENT_ERROR))) {
            return 0;
        }
        break;  // end of file or error before the whole image
    }
    const uint8_t *h = session->helper_data;
    const uint32_t reported = h ? (uint32_t)h[4] | (uint32_t)h[5] << 8 | (uint32_t)h[6] << 16 | (uint32_t)h[7] << 24 : 0;
    if (session->helper_have == session->helper_want && memcmp(h, "RLI1", 4) == 0
            && reported == (uint32_t)session->helper_pixels) {
        show_pixels(session);
    } else {
        wlr_log(WLR_DEBUG, "Launch feedback: no icon from the helper (%zu of %zu bytes)",
            session->helper_have, session->helper_want);
    }
    stop_helper(session);
    return 0;
}

static int helper_timed_out(void *data) {
    struct launch_session *session = data;
    wlr_log(WLR_INFO, "Launch feedback: the icon helper took longer than %d ms", HELPER_TIMEOUT_MS);
    stop_helper(session);
    return 0;
}

static void request_icon(struct launch_session *session, const struct startup *startup) {
    stop_helper(session);
    const char *path = session->host.helper_path;
    if (!path || access(path, X_OK) != 0) return;
    struct launch_session_pointer pointer = {0};
    session->host.pointer(session->host.data, &pointer);
    const int scale = pointer.scale > 1.0f ? (int)ceilf(pointer.scale) : 1;
    int pixels = launch_feedback_icon_size(session->host.cursor_size) * scale;
    if (pixels > HELPER_MAX_SIZE) pixels = HELPER_MAX_SIZE;
    int pipe_fds[2];
    if (pipe2(pipe_fds, O_CLOEXEC | O_NONBLOCK) != 0) return;
    char size_arg[16];
    snprintf(size_arg, sizeof(size_arg), "%d", pixels);
    char *argv[] = {(char *)path, (char *)(startup->icon[0] ? startup->icon : "system-run"), size_arg, NULL};
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, pipe_fds[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    sigset_t none;
    sigemptyset(&none);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK);
    pid_t pid = 0;
    const int result = posix_spawn(&pid, path, &files, &attr, argv, environ);
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&attr);
    close(pipe_fds[1]);
    if (result != 0) {
        close(pipe_fds[0]);
        wlr_log(WLR_ERROR, "Launch feedback: could not start %s: %s", path, strerror(result));
        return;
    }
    session->host.track_child(session->host.data, pid);
    session->helper_pid = pid;
    session->helper_fd = pipe_fds[0];
    session->helper_pixels = pixels;
    session->helper_want = 8 + (size_t)pixels * (size_t)pixels * 4;
    session->helper_data = malloc(session->helper_want);
    session->helper_source = wl_event_loop_add_fd(session->host.loop, pipe_fds[0], WL_EVENT_READABLE,
        helper_readable, session);
    session->helper_timer = wl_event_loop_add_timer(session->host.loop, helper_timed_out, session);
    if (!session->helper_data || !session->helper_source || !session->helper_timer) {
        stop_helper(session);
        return;
    }
    wl_event_source_timer_update(session->helper_timer, HELPER_TIMEOUT_MS);
}

static int newest_startup(const struct launch_session *session) {
    int newest = -1;
    for (int i = 0; i < MAX_STARTUPS; i++) {
        if (session->startups[i].used
                && (newest < 0 || session->startups[i].started_ms >= session->startups[newest].started_ms)) {
            newest = i;
        }
    }
    return newest;
}

static void show_startup(struct launch_session *session, int index) {
    hide_icon(session);
    if (index < 0 || !session->config.pointer) return;
    struct launch_session_pointer pointer = {0};
    session->host.pointer(session->host.data, &pointer);
    if (pointer.hidden) return;
    session->current = index;
    session->current_started_ms = session->startups[index].started_ms;
    request_icon(session, &session->startups[index]);
}

static void schedule_expiry(struct launch_session *session) {
    int64_t next = 0;
    for (int i = 0; i < MAX_STARTUPS; i++) {
        if (session->startups[i].used && (next == 0 || session->startups[i].expires_ms < next)) {
            next = session->startups[i].expires_ms;
        }
    }
    if (!session->expiry) return;
    const int64_t wait = next ? next - now_ms() : 0;
    wl_event_source_timer_update(session->expiry, next ? (int)(wait > 1 ? wait : 1) : 0);
}

static void end_startup(struct launch_session *session, int index) {
    struct startup *startup = &session->startups[index];
    if (!startup->used) return;
    activation_feedback_finish(session->host.feedback, startup->feedback_id);
    *startup = (struct startup){0};
    if (session->current == index) show_startup(session, newest_startup(session));
}

static int expire(void *data) {
    struct launch_session *session = data;
    const int64_t now = now_ms();
    for (int i = 0; i < MAX_STARTUPS; i++) {
        if (session->startups[i].used && session->startups[i].expires_ms <= now) end_startup(session, i);
    }
    schedule_expiry(session);
    return 0;
}

struct launch_session *launch_session_create(const struct launch_session_host *host) {
    struct launch_session *session = calloc(1, sizeof(*session));
    if (!session) return NULL;
    session->host = *host;
    session->current = -1;
    session->helper_fd = -1;
    launch_feedback_config_defaults(&session->config);
    session->expiry = wl_event_loop_add_timer(host->loop, expire, session);
    return session;
}

void launch_session_start(struct launch_session *session, const char *app_id, const char *token) {
    if (!session || !launch_feedback_valid_app_id(app_id)) return;
    const char *active = session->host.active_app_id(session->host.data);
    if (active && strcmp(active, app_id) == 0) return;
    struct launch_app app;
    if (!launch_feedback_find_app(app_id, getenv("XDG_DATA_HOME"), getenv("XDG_DATA_DIRS"), &app) || !app.notify) {
        // KWin also gives no feedback for an app without a desktop file, or one that opts out.
        return;
    }
    // Read the settings at every start, so the Launch Feedback page applies at once.
    launch_feedback_config_defaults(&session->config);
    char path[1024];
    if (launch_feedback_config_path(path, sizeof(path))) launch_feedback_read_config(path, &session->config);

    int slot = -1;
    for (int i = 0; i < MAX_STARTUPS && slot < 0; i++) {
        if (!session->startups[i].used) slot = i;
    }
    if (slot < 0) {
        slot = 0;
        for (int i = 1; i < MAX_STARTUPS; i++) {
            if (session->startups[i].started_ms < session->startups[slot].started_ms) slot = i;
        }
        end_startup(session, slot);
    }
    struct startup *startup = &session->startups[slot];
    *startup = (struct startup){.used = true};
    snprintf(startup->app_id, sizeof(startup->app_id), "%s", app_id);
    snprintf(startup->token, sizeof(startup->token), "%s", token ? token : "");
    snprintf(startup->icon, sizeof(startup->icon), "%s", app.icon);
    startup->started_ms = now_ms();
    startup->expires_ms = startup->started_ms + session->config.timeout_ms;
    startup->feedback_id = activation_feedback_start(session->host.feedback, app_id);
    schedule_expiry(session);
    show_startup(session, slot);
}

void launch_session_token_used(struct launch_session *session, const char *token) {
    if (!session || !token || !*token) return;
    for (int i = 0; i < MAX_STARTUPS; i++) {
        if (session->startups[i].used && strcmp(session->startups[i].token, token) == 0) end_startup(session, i);
    }
    schedule_expiry(session);
}

void launch_session_window_shown(struct launch_session *session, const char *app_id) {
    if (!session || !app_id || !*app_id) return;
    bool ended = false;
    for (int i = 0; i < MAX_STARTUPS; i++) {
        if (session->startups[i].used && strcmp(session->startups[i].app_id, app_id) == 0) {
            end_startup(session, i);
            ended = true;
        }
    }
    if (ended) schedule_expiry(session);
}

void launch_session_pointer_moved(struct launch_session *session) {
    if (session) place_icon(session);
}

void launch_session_clear(struct launch_session *session) {
    if (!session) return;
    for (int i = 0; i < MAX_STARTUPS; i++) end_startup(session, i);
    hide_icon(session);
    schedule_expiry(session);
}

void launch_session_destroy(struct launch_session *session) {
    if (!session) return;
    launch_session_clear(session);
    if (session->expiry) wl_event_source_remove(session->expiry);
    if (session->node) wlr_scene_node_destroy(&session->node->node);
    free(session);
}
