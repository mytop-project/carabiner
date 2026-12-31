#define _GNU_SOURCE

#include "private_reconnect.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

static const char request_text[] = "connect";

bool private_reconnect_allow(struct private_reconnect *state, uint64_t now_ms, bool session_alive,
        bool client_attached, char *why, size_t size) {
    if (!session_alive) {
        snprintf(why, size, "the desktop session is not running");
        return false;
    }
    if (client_attached) {
        snprintf(why, size, "a private client is still connected");
        return false;
    }
    // Forget the connections given out before the window.
    size_t kept = 0;
    for (size_t i = 0; i < state->count; i++) {
        if (now_ms - state->given[i] < PRIVATE_RECONNECT_WINDOW_MS) state->given[kept++] = state->given[i];
    }
    state->count = kept;
    if (state->count >= PRIVATE_RECONNECT_LIMIT) {
        snprintf(why, size, "%d private connections were given in the last %u s", PRIVATE_RECONNECT_LIMIT,
            PRIVATE_RECONNECT_WINDOW_MS / 1000);
        return false;
    }
    state->given[state->count++] = now_ms;
    if (size) why[0] = '\0';
    return true;
}

int private_reconnect_read_request(int channel) {
    char text[32];
    ssize_t got;
    do {
        got = recv(channel, text, sizeof(text), MSG_DONTWAIT);
    } while (got < 0 && errno == EINTR);
    if (got < 0) return -errno;
    if (got == 0) return 0;
    // Anything else on the channel is not a request; say so rather than give a connection for it.
    return (size_t)got == sizeof(request_text) - 1 && memcmp(text, request_text, (size_t)got) == 0 ? 1 : -EPROTO;
}

int private_reconnect_reply(int channel, int fd, const char *why) {
    char text[160];
    if (fd >= 0) {
        snprintf(text, sizeof(text), "ok");
    } else {
        snprintf(text, sizeof(text), "refused: %s", why && why[0] ? why : "no reason given");
    }
    struct iovec iov = {.iov_base = text, .iov_len = strlen(text)};
    union {
        char buffer[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } control;
    struct msghdr message = {.msg_iov = &iov, .msg_iovlen = 1};
    if (fd >= 0) {
        memset(&control, 0, sizeof(control));
        message.msg_control = control.buffer;
        message.msg_controllen = sizeof(control.buffer);
        struct cmsghdr *header = CMSG_FIRSTHDR(&message);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(header), &fd, sizeof(int));
    }
    ssize_t sent;
    do {
        sent = sendmsg(channel, &message, MSG_NOSIGNAL);
    } while (sent < 0 && errno == EINTR);
    return sent < 0 ? -errno : 0;
}

int private_reconnect_request(int channel, int *fd, char *why, size_t size) {
    *fd = -1;
    if (size) why[0] = '\0';
    ssize_t sent;
    do {
        sent = send(channel, request_text, sizeof(request_text) - 1, MSG_NOSIGNAL);
    } while (sent < 0 && errno == EINTR);
    if (sent < 0) return -errno;
    char text[160];
    struct iovec iov = {.iov_base = text, .iov_len = sizeof(text) - 1};
    union {
        char buffer[CMSG_SPACE(sizeof(int))];
        struct cmsghdr align;
    } control;
    struct msghdr message = {.msg_iov = &iov, .msg_iovlen = 1, .msg_control = control.buffer,
        .msg_controllen = sizeof(control.buffer)};
    ssize_t got;
    do {
        got = recvmsg(channel, &message, MSG_CMSG_CLOEXEC);
    } while (got < 0 && errno == EINTR);
    if (got < 0) return -errno;
    if (got == 0) return -ECONNRESET;
    text[got] = '\0';
    int received = -1;
    for (struct cmsghdr *header = CMSG_FIRSTHDR(&message); header; header = CMSG_NXTHDR(&message, header)) {
        if (header->cmsg_level == SOL_SOCKET && header->cmsg_type == SCM_RIGHTS
                && header->cmsg_len >= CMSG_LEN(sizeof(int))) {
            // Keep the first; close any extra the peer should not have sent.
            const size_t count = (header->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            for (size_t i = 0; i < count; i++) {
                int one;
                memcpy(&one, CMSG_DATA(header) + i * sizeof(int), sizeof(int));
                if (received < 0) received = one; else close(one);
            }
        }
    }
    if (strcmp(text, "ok") == 0 && received >= 0 && !(message.msg_flags & MSG_CTRUNC)) {
        *fd = received;
        return 0;
    }
    if (received >= 0) close(received);
    if (strncmp(text, "refused: ", 9) == 0) {
        snprintf(why, size, "%s", text + 9);
        return -ECONNREFUSED;
    }
    snprintf(why, size, "unexpected reply");
    return -EPROTO;
}
