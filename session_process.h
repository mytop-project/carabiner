#ifndef MYTOP_SESSION_PROCESS_H
#define MYTOP_SESSION_PROCESS_H

#include <stdbool.h>
#include <sys/types.h>

/* Returns zero or a posix_spawn error number. For an ordinary client, pass -1
 * for both fds. Pass a null display to provide only the private socket.
 * A new process group lets the caller terminate a private client and children. */
int spawn_session_client(pid_t *pid, char *const command[], const char *display,
    const char *x11_display, int compositor_fd, int client_fd, bool new_process_group);

/* As spawn_session_client, and the child also gets channel_client_fd on PRIVATE_RECONNECT_CHILD_FD, named by
 * MYTOP_PRIVATE_RECONNECT_FD (private_reconnect.h). channel_compositor_fd is closed in the child. */
int spawn_session_client_with_channel(pid_t *pid, char *const command[], const char *display,
    const char *x11_display, int compositor_fd, int client_fd, int channel_compositor_fd, int channel_client_fd,
    bool new_process_group);

#endif
