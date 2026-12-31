#define _GNU_SOURCE

#include "caller_identity.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

bool caller_exe_is_replaced(const char *exe) {
    static const char marker[] = " (deleted)";
    const size_t length = strlen(exe), tail = sizeof(marker) - 1;
    return length >= tail && strcmp(exe + length - tail, marker) == 0;
}

static void read_cgroup(pid_t pid, char *out, size_t size) {
    char path[48], text[1024];
    out[0] = '\0';
    snprintf(path, sizeof(path), "/proc/%d/cgroup", (int)pid);
    const int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    const ssize_t got = read(fd, text, sizeof(text) - 1);
    close(fd);
    if (got <= 0) return;
    text[got] = '\0';
    for (const char *line = text; line && *line;) {
        const char *end = strchr(line, '\n');
        const size_t length = end ? (size_t)(end - line) : strlen(line);
        if (length > 3 && strncmp(line, "0::", 3) == 0) {
            const size_t path_length = length - 3;
            if (path_length < size) {
                memcpy(out, line + 3, path_length);
                out[path_length] = '\0';
            }
            return; // too long to trust: stays empty, so no rule can match it
        }
        line = end ? end + 1 : NULL;
    }
}

bool caller_identity_from_pid(pid_t pid, uint32_t uid, struct caller_identity *out) {
    memset(out, 0, sizeof(*out));
    if (pid <= 0) return false;
    out->pid = pid;
    out->uid = uid;
    char path[48];
    snprintf(path, sizeof(path), "/proc/%d/exe", (int)pid);
    const ssize_t got = readlink(path, out->exe, sizeof(out->exe) - 1);
    if (got <= 0) {
        out->exe[0] = '\0';
        return false; // gone, or not ours to read
    }
    out->exe[got] = '\0';
    if (caller_exe_is_replaced(out->exe)) out->exe[0] = '\0';
    read_cgroup(pid, out->cgroup, sizeof(out->cgroup));
    return true;
}

bool caller_identity_same_program(const struct caller_identity *a, const struct caller_identity *b) {
    return a->exe[0] != '\0' && b->exe[0] != '\0' && strcmp(a->exe, b->exe) == 0;
}

bool caller_identity_is_trustworthy(const struct caller_identity *caller, uint32_t expected_uid) {
    return caller->pid > 0 && caller->uid == expected_uid && caller->exe[0] != '\0';
}

void caller_identity_describe(const struct caller_identity *caller, char *buf, size_t size) {
    snprintf(buf, size, "uid=%u pid=%d exe=%.120s cgroup=%.120s", (unsigned)caller->uid, (int)caller->pid,
        caller->exe[0] ? caller->exe : "(unknown)", caller->cgroup[0] ? caller->cgroup : "(unknown)");
}

static int last_error;

int caller_identity_last_error(void) {
    return last_error;
}

#ifdef MYTOP_HAVE_LOGIND
bool caller_identity_from_message(sd_bus_message *m, struct caller_identity *out) {
    memset(out, 0, sizeof(*out));
    if (sd_bus_message_get_sender(m) == NULL) {
        // A direct peer connection, with no bus broker in between (the tests): the peer is whoever holds the other end
        // of the socket, and the kernel says who that is.
        const int fd = sd_bus_get_fd(sd_bus_message_get_bus(m));
        struct ucred peer;
        socklen_t size = sizeof(peer);
        if (fd < 0 || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0) {
            last_error = -errno;
            return false;
        }
        return caller_identity_from_pid(peer.pid, (uint32_t)peer.uid, out);
    }
    // A D-Bus broker reports the process and its effective user (GetConnectionCredentials' ProcessID and
    // UnixUserID). Asking for the real user as well made sd-bus answer "no data" on a broker, so every caller was
    // refused there (found by test-kwin-screenshot-interactive on a private dbus-daemon, tracker #1040).
    sd_bus_creds *creds = NULL;
    int r = sd_bus_query_sender_creds(m, SD_BUS_CREDS_PID | SD_BUS_CREDS_EUID, &creds);
    if (r < 0) {
        // Ask the broker directly by the sender's unique name, as a bus client always may.
        r = sd_bus_get_name_creds(sd_bus_message_get_bus(m), sd_bus_message_get_sender(m),
            SD_BUS_CREDS_PID | SD_BUS_CREDS_EUID, &creds);
    }
    if (r < 0) {
        last_error = r;
        return false;
    }
    pid_t pid = 0;
    uid_t uid = 0;
    int pid_r = sd_bus_creds_get_pid(creds, &pid);
    int uid_r = pid_r >= 0 ? sd_bus_creds_get_euid(creds, &uid) : 0;
    sd_bus_creds_unref(creds);
    if (pid_r < 0 || uid_r < 0) {
        last_error = pid_r < 0 ? pid_r : uid_r;
        return false;
    }
    if (!caller_identity_from_pid(pid, (uint32_t)uid, out)) {
        last_error = -ESRCH;
        return false;
    }
    return true;
}
#endif
