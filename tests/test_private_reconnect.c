// The decision and descriptor exchange behind a restarted shell's private connection, and the spawn that hands the
// desktop session its channel, with the real mytop-private-connect (tracker #1031, #1040).
#define _GNU_SOURCE

#include "private_reconnect.h"
#include "session_process.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static int failures;

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
        failures++; \
    } \
} while (0)

#define REQUIRE(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: required check failed: %s\n", __FILE__, __LINE__, #condition); \
        exit(1); \
    } \
} while (0)

static void test_allow(void) {
    struct private_reconnect state = {0};
    char why[160];
    CHECK(!private_reconnect_allow(&state, 0, false, false, why, sizeof(why)));
    CHECK(strstr(why, "not running") != NULL);
    CHECK(!private_reconnect_allow(&state, 0, true, true, why, sizeof(why)));
    CHECK(strstr(why, "still connected") != NULL);
    CHECK(state.count == 0);
    CHECK(private_reconnect_allow(&state, 1000, true, false, why, sizeof(why)));
    CHECK(private_reconnect_allow(&state, 2000, true, false, why, sizeof(why)));
    CHECK(private_reconnect_allow(&state, 3000, true, false, why, sizeof(why)));
    CHECK(!private_reconnect_allow(&state, 4000, true, false, why, sizeof(why)));
    CHECK(strstr(why, "3 private connections") != NULL);
    // A refusal is not counted, and the window rolls on: the first one leaves it at 61 s.
    CHECK(!private_reconnect_allow(&state, 60999, true, false, why, sizeof(why)));
    CHECK(private_reconnect_allow(&state, 61000, true, false, why, sizeof(why)));
    CHECK(!private_reconnect_allow(&state, 61001, true, false, why, sizeof(why)));
}

static int wait_readable(int fd) {
    struct pollfd item = {.fd = fd, .events = POLLIN};
    return poll(&item, 1, 10000);
}

static void test_exchange(void) {
    int channel[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, channel) == 0);
    // Nothing waiting yet.
    CHECK(private_reconnect_read_request(channel[0]) == -EAGAIN);

    pid_t child = fork();
    REQUIRE(child >= 0);
    if (child == 0) {
        close(channel[0]);
        int fd = -1;
        char why[160];
        int r = private_reconnect_request(channel[1], &fd, why, sizeof(why));
        if (r != 0 || fd < 0 || write(fd, "given", 5) != 5) _exit(10);
        close(fd);
        r = private_reconnect_request(channel[1], &fd, why, sizeof(why));
        if (r != -ECONNREFUSED || fd != -1 || strcmp(why, "busy for the test") != 0) _exit(11);
        _exit(0);
    }
    REQUIRE(wait_readable(channel[0]) == 1);
    CHECK(private_reconnect_read_request(channel[0]) == 1);
    int pair[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == 0);
    CHECK(private_reconnect_reply(channel[0], pair[1], NULL) == 0);
    close(pair[1]);
    char text[8] = {0};
    REQUIRE(wait_readable(pair[0]) == 1);
    CHECK(read(pair[0], text, sizeof(text) - 1) == 5 && strcmp(text, "given") == 0);
    close(pair[0]);
    REQUIRE(wait_readable(channel[0]) == 1);
    CHECK(private_reconnect_read_request(channel[0]) == 1);
    CHECK(private_reconnect_reply(channel[0], -1, "busy for the test") == 0);
    int status = 0;
    REQUIRE(waitpid(child, &status, 0) == child);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    // Something that is not a request is not answered with a connection; a closed channel reads as 0.
    CHECK(send(channel[1], "other", 5, 0) == 5);
    CHECK(private_reconnect_read_request(channel[0]) == -EPROTO);
    close(channel[1]);
    CHECK(private_reconnect_read_request(channel[0]) == 0);
    close(channel[0]);
}

// Starts `script` through the helper the way the compositor starts the desktop session, answers its request with
// a connection when `give`, and returns its exit status.
static int run_helper(const char *helper, const char *script, bool give, char *seen, size_t seen_size) {
    int channel[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, channel) == 0);
    char *command[] = {(char *)helper, "--", "/bin/sh", "-c", (char *)script, NULL};
    pid_t child = 0;
    REQUIRE(spawn_session_client_with_channel(&child, command, "wayland-test-public", NULL, -1, -1, channel[0],
        channel[1], false) == 0);
    close(channel[1]);
    int pair[2] = {-1, -1};
    REQUIRE(wait_readable(channel[0]) == 1);
    CHECK(private_reconnect_read_request(channel[0]) == 1);
    if (give) {
        REQUIRE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == 0);
        CHECK(private_reconnect_reply(channel[0], pair[1], NULL) == 0);
        close(pair[1]);
    } else {
        CHECK(private_reconnect_reply(channel[0], -1, "a private client is still connected") == 0);
    }
    int status = 0;
    REQUIRE(waitpid(child, &status, 0) == child);
    seen[0] = '\0';
    if (pair[0] >= 0) {
        const ssize_t got = read(pair[0], seen, seen_size - 1);
        if (got > 0) seen[got] = '\0';
        close(pair[0]);
    }
    close(channel[0]);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128;
}

static void test_helper(const char *helper) {
    char seen[64];
    // Given: the command has the connection on 3 and no channel; the public display is still named for children.
    CHECK(run_helper(helper,
        "test \"$WAYLAND_SOCKET\" = 3 && test -z \"${MYTOP_PRIVATE_RECONNECT_FD:-}\" "
        "&& test \"$WAYLAND_DISPLAY\" = wayland-test-public && ! ( true >&5 ) 2>/dev/null && printf private >&3",
        true, seen, sizeof(seen)) == 0);
    CHECK(strcmp(seen, "private") == 0);
    // Refused: the command runs on the public socket.
    CHECK(run_helper(helper,
        "test -z \"${WAYLAND_SOCKET:-}\" && test -z \"${MYTOP_PRIVATE_RECONNECT_FD:-}\" "
        "&& test \"$WAYLAND_DISPLAY\" = wayland-test-public",
        false, seen, sizeof(seen)) == 0);
    // No channel at all (an older compositor): runs the command, on the public socket.
    pid_t child = 0;
    char *command[] = {(char *)helper, "/bin/sh", "-c", "test -z \"${WAYLAND_SOCKET:-}\"", NULL};
    REQUIRE(spawn_session_client(&child, command, "wayland-test-public", NULL, -1, -1, false) == 0);
    int status = 0;
    REQUIRE(waitpid(child, &status, 0) == child);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

int main(int argc, char **argv) {
    REQUIRE(argc == 2);
    unsetenv(PRIVATE_RECONNECT_ENV);
    test_allow();
    test_exchange();
    test_helper(argv[1]);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("private reconnection: decision, exchange and helper behave\n");
    return 0;
}
