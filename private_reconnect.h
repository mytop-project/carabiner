#ifndef MYTOP_PRIVATE_RECONNECT_H
#define MYTOP_PRIVATE_RECONNECT_H

// A fresh private Wayland connection for a restarted shell (tracker #1031, #1040).
//
// With --private-desktop-session the compositor gives the desktop session a second, private control channel
// (SOCK_SEQPACKET) on the descriptor named by MYTOP_PRIVATE_RECONNECT_FD. A request on it gets a new private
// connection, passed with SCM_RIGHTS, only while the desktop session is alive, no private client is connected and
// fewer than PRIVATE_RECONNECT_LIMIT were given out in the last PRIVATE_RECONNECT_WINDOW_MS (the shell's own restart
// limit). Otherwise the reply says why. The compositor and mytop-private-connect share this code.
//
// Wire format, one datagram each way: the request is "connect"; the reply is "ok" with one descriptor, or
// "refused: <reason>" with none.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PRIVATE_RECONNECT_ENV "MYTOP_PRIVATE_RECONNECT_FD"
#define PRIVATE_RECONNECT_CHILD_FD 5
#define PRIVATE_RECONNECT_LIMIT 3
#define PRIVATE_RECONNECT_WINDOW_MS 60000u

struct private_reconnect {
    uint64_t given[PRIVATE_RECONNECT_LIMIT];
    size_t count;
};

// True when a new private connection may be given now; it is then counted. Otherwise `why` says which condition
// failed.
bool private_reconnect_allow(struct private_reconnect *state, uint64_t now_ms, bool session_alive,
    bool client_attached, char *why, size_t size);

// Compositor side: reads one request. 1 for a request, 0 when the peer closed the channel, -errno on error.
int private_reconnect_read_request(int channel);

// Compositor side: replies "ok" with `fd`, or "refused: why" when fd < 0. 0 or -errno.
int private_reconnect_reply(int channel, int fd, const char *why);

// Client side: asks and waits for the reply. 0 with *fd set (close-on-exec) when given; -ECONNREFUSED with the
// compositor's reason in `why` when refused; another -errno when the channel failed.
int private_reconnect_request(int channel, int *fd, char *why, size_t size);

#endif
