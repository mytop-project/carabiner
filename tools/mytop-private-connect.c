// mytop-private-connect [--] COMMAND [ARGUMENT...]
//
// Asks the compositor for a fresh private Wayland connection on the channel named by MYTOP_PRIVATE_RECONNECT_FD
// (given to the private desktop session; tracker #1031, #1040), puts it on descriptor 3 with WAYLAND_SOCKET=3, closes
// the channel and runs COMMAND. Without the channel, or when the compositor refuses, it says why and runs COMMAND on
// the public socket (WAYLAND_DISPLAY), as before.
#define _GNU_SOURCE

#include "private_reconnect.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int channel_from_environment(void) {
    const char *text = getenv(PRIVATE_RECONNECT_ENV);
    if (!text || !text[0]) return -1;
    char *end = NULL;
    errno = 0;
    const long value = strtol(text, &end, 10);
    if (errno || *end || value < 0 || value > 1024 || fcntl((int)value, F_GETFD) < 0) return -1;
    return (int)value;
}

int main(int argc, char **argv) {
    int first = 1;
    if (first < argc && strcmp(argv[first], "--") == 0) first++;
    if (first >= argc) {
        fprintf(stderr, "Usage: mytop-private-connect [--] COMMAND [ARGUMENT...]\n");
        return 2;
    }
    const int channel = channel_from_environment();
    // The command and its children never get the channel; only whoever started this keeps it.
    unsetenv(PRIVATE_RECONNECT_ENV);
    int connection = -1;
    if (channel < 0) {
        fprintf(stderr, "mytop-private-connect: no private channel from the compositor; using the public socket\n");
    } else {
        char why[160];
        const int r = private_reconnect_request(channel, &connection, why, sizeof(why));
        close(channel);
        if (r == -ECONNREFUSED) {
            fprintf(stderr, "mytop-private-connect: the compositor refused a private connection (%s); using the "
                "public socket\n", why);
        } else if (r < 0) {
            fprintf(stderr, "mytop-private-connect: the private channel failed (%s); using the public socket\n",
                strerror(-r));
        }
    }
    if (connection >= 0) {
        if (connection != 3) {
            if (dup2(connection, 3) < 0) {
                fprintf(stderr, "mytop-private-connect: %s\n", strerror(errno));
                return 1;
            }
            close(connection);
        } else {
            fcntl(3, F_SETFD, 0);
        }
        setenv("WAYLAND_SOCKET", "3", 1);
    } else {
        unsetenv("WAYLAND_SOCKET");
    }
    execvp(argv[first], argv + first);
    fprintf(stderr, "mytop-private-connect: could not run %s: %s\n", argv[first], strerror(errno));
    return 127;
}
