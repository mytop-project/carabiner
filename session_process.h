#ifndef MYTOP_SESSION_PROCESS_H
#define MYTOP_SESSION_PROCESS_H

#include <sys/types.h>

/* Returns zero or a posix_spawn error number. For an ordinary client, pass -1
 * for both fds. Pass a null display to provide only the private socket. */
int spawn_session_client(pid_t *pid, char *const command[], const char *display,
    const char *x11_display, int compositor_fd, int client_fd);

#endif
