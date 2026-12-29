// SPDX-License-Identifier: GPL-3.0-only
#define _GNU_SOURCE
#include "launch_feedback.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define REQUIRE(condition) do { if (!(condition)) { \
    fprintf(stderr, "line %d: %s\n", __LINE__, #condition); return 1; } } while (0)

int main(void) {
    int fds[2];
    REQUIRE(launch_feedback_pipe(fds) == 0);
    REQUIRE(fcntl(fds[0], F_GETFD) & FD_CLOEXEC);
    REQUIRE(fcntl(fds[1], F_GETFD) & FD_CLOEXEC);
    REQUIRE(fcntl(fds[0], F_GETFL) & O_NONBLOCK);
    // A small kernel pipe makes a high-DPI icon necessarily exceed capacity.
    REQUIRE(fcntl(fds[0], F_SETPIPE_SZ, 4096) >= 0);
    unsigned char empty;
    REQUIRE(read(fds[0], &empty, 1) == -1 && errno == EAGAIN);

    int status;
    pid_t helper = fork();
    REQUIRE(helper >= 0);
    if (helper == 0) {
        close(fds[0]);
        // Same frame protocol and row-oriented writes as rainbow-launch-icon.
        // A blocking writer tolerates backpressure without an EAGAIN retry.
        const unsigned char header[8] = {'R','L','I','1',0,1,0,0};
        unsigned char row[256 * 4];
        memset(row, 0x5a, sizeof(row));
        if (write(fds[1], header, sizeof(header)) != sizeof(header)) _exit(3);
        for (int y = 0; y < 256; ++y)
            if (write(fds[1], row, sizeof(row)) != sizeof(row)) _exit(4);
        close(fds[1]);
        _exit(0);
    }
    // A full frame is much larger than the pipe. The parent remains
    // event-driven and polls with a bounded timeout.
    const int writer_flags = fcntl(fds[1], F_GETFL);
    close(fds[1]);
    struct pollfd watch = {.fd = fds[0], .events = POLLIN};
    unsigned char payload[8 + 256 * 256 * 4];
    size_t total = 0;
    for (;;) {
        if (poll(&watch, 1, 3000) <= 0) {
            kill(helper, SIGKILL);
            waitpid(helper, &status, 0);
            close(fds[0]);
            fprintf(stderr, "helper did not make progress\n");
            return 1;
        }
        ssize_t n = read(fds[0], payload + total, sizeof(payload) - total);
        if (n == 0) break;
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR) continue;
            break;
        }
        total += (size_t)n;
        if (total == sizeof(payload)) break;
    }
    close(fds[0]);
    REQUIRE(waitpid(helper, &status, 0) == helper);
    REQUIRE(!(writer_flags & O_NONBLOCK));
    REQUIRE(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    REQUIRE(total == sizeof(payload));
    REQUIRE(memcmp(payload, "RLI1\x00\x01\x00\x00", 8) == 0);
    for (size_t i = 8; i < total; i++) REQUIRE(payload[i] == 0x5a);
    puts("launch-icon pipe: complete 256px frame, backpressure, nonblocking reader");
    return 0;
}
