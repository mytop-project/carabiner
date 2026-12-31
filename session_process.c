#include "session_process.h"

#include "private_reconnect.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern char **environ;

int spawn_session_client(pid_t *pid, char *const command[], const char *display,
        const char *x11_display, int compositor_fd, int client_fd, bool new_process_group) {
    return spawn_session_client_with_channel(pid, command, display, x11_display, compositor_fd, client_fd, -1, -1,
        new_process_group);
}

int spawn_session_client_with_channel(pid_t *pid, char *const command[], const char *display,
        const char *x11_display, int compositor_fd, int client_fd, int channel_compositor_fd, int channel_client_fd,
        bool new_process_group) {
    char display_variable[128];
    if (display) {
        int n = snprintf(display_variable, sizeof(display_variable), "WAYLAND_DISPLAY=%s", display);
        if (n < 0 || (size_t)n >= sizeof(display_variable)) {
            return ENAMETOOLONG;
        }
    } else if (client_fd < 0) {
        return EINVAL;
    }
    char x11_display_variable[32];
    if (x11_display) {
        int n = snprintf(x11_display_variable, sizeof(x11_display_variable), "DISPLAY=%s", x11_display);
        if (n < 0 || (size_t)n >= sizeof(x11_display_variable)) {
            return ENAMETOOLONG;
        }
    }

    size_t count = 0;
    while (environ[count]) {
        count++;
    }
    char **environment = calloc(count + 5, sizeof(*environment));
    if (!environment) {
        return ENOMEM;
    }
    size_t used = 0;
    for (size_t i = 0; i < count; i++) {
        // A nested compositor and its apps connect to different servers.
        const char *entry = environ[i];
        if (strncmp(entry, "WAYLAND_DISPLAY=", 16) && strncmp(entry, "WAYLAND_SOCKET=", 15)
                && strncmp(entry, "DISPLAY=", 8) && strncmp(entry, "XAUTHORITY=", 11)
                && strncmp(entry, "SWAYSOCK=", 9)
                && strncmp(entry, PRIVATE_RECONNECT_ENV "=", sizeof(PRIVATE_RECONNECT_ENV))) {
            environment[used++] = environ[i];
        }
    }
    if (display) {
        environment[used++] = display_variable;
    }
    if (x11_display) {
        environment[used++] = x11_display_variable;
    }

    // The channel goes to PRIVATE_RECONNECT_CHILD_FD. A copy above the low numbers keeps the Wayland descriptor's
    // own move from overwriting it.
    int channel_copy = -1;
    char channel_variable[48];
    if (channel_client_fd >= 0) {
        channel_copy = fcntl(channel_client_fd, F_DUPFD_CLOEXEC, 10);
        if (channel_copy < 0) {
            const int error = errno;
            free(environment);
            return error;
        }
        snprintf(channel_variable, sizeof(channel_variable), "%s=%d", PRIVATE_RECONNECT_ENV,
            PRIVATE_RECONNECT_CHILD_FD);
        environment[used++] = channel_variable;
    }
    posix_spawn_file_actions_t files;
    int result = posix_spawn_file_actions_init(&files);
    if (result) {
        if (channel_copy >= 0) close(channel_copy);
        free(environment);
        return result;
    }
    char socket_variable[32];
    if (client_fd >= 0) {
        int inherited = client_fd == 3 ? 4 : 3;
        snprintf(socket_variable, sizeof(socket_variable), "WAYLAND_SOCKET=%d", inherited);
        environment[used] = socket_variable;
        result = posix_spawn_file_actions_addclose(&files, compositor_fd);
        if (!result) {
            result = posix_spawn_file_actions_adddup2(&files, client_fd, inherited);
        }
        if (!result) {
            result = posix_spawn_file_actions_addclose(&files, client_fd);
        }
    }
    if (!result && channel_copy >= 0) {
        if (channel_compositor_fd >= 0) result = posix_spawn_file_actions_addclose(&files, channel_compositor_fd);
        if (!result) result = posix_spawn_file_actions_adddup2(&files, channel_copy, PRIVATE_RECONNECT_CHILD_FD);
    }
    if (!result) {
        posix_spawnattr_t attr;
        result = posix_spawnattr_init(&attr);
        if (!result) {
            // The compositor consumes signals through Wayland's event loop.
            sigset_t unblocked;
            sigemptyset(&unblocked);
            result = posix_spawnattr_setsigmask(&attr, &unblocked);
            short flags = POSIX_SPAWN_SETSIGMASK;
            if (!result && new_process_group) {
                result = posix_spawnattr_setpgroup(&attr, 0);
                flags |= POSIX_SPAWN_SETPGROUP;
            }
            if (!result) {
                result = posix_spawnattr_setflags(&attr, flags);
            }
            if (!result) {
                result = posix_spawn(pid, command[0], &files, &attr, command, environment);
            }
            posix_spawnattr_destroy(&attr);
        }
    }
    posix_spawn_file_actions_destroy(&files);
    if (channel_copy >= 0) close(channel_copy);
    free(environment);
    return result;
}
