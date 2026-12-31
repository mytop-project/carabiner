// Who is calling a privileged method, as the system reports it (docs: tracker issue 1004, step 2). A caller is never
// what it claims to be: its user, its pid and the program it runs are read from the bus's peer credentials and /proc
// at the moment of the call. The pid alone is not enough, because pids are reused and a process can exec another
// program, so the executable path and the cgroup are kept too.
#ifndef MYTOP_CALLER_IDENTITY_H
#define MYTOP_CALLER_IDENTITY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

struct caller_identity {
    uint32_t uid;
    pid_t pid;
    char exe[256];    // target of /proc/PID/exe; empty when unreadable or when the file was replaced since it started
    char cgroup[256]; // the unified cgroup path; empty when unreadable or too long to trust
};

// True when `exe` is the kernel's marker for a program whose file was replaced or removed while it runs. Such a
// program is not the one that was installed, so it counts as a new, unknown program.
bool caller_exe_is_replaced(const char *exe);

// Reads the identity of a process from /proc. `uid` is the user the credentials reported. False when the process is gone.
bool caller_identity_from_pid(pid_t pid, uint32_t uid, struct caller_identity *out);

// True when both callers run the same, readable, not replaced executable.
bool caller_identity_same_program(const struct caller_identity *a, const struct caller_identity *b);

// True when the caller has a usable identity: a readable executable that was not replaced, and the given user.
bool caller_identity_is_trustworthy(const struct caller_identity *caller, uint32_t expected_uid);

// Writes "uid=1000 pid=42 exe=/usr/bin/x cgroup=/user.slice/..." for logs. Paths are cut to fit, never to overflow.
void caller_identity_describe(const struct caller_identity *caller, char *buf, size_t size);

// The negative errno of the last failed caller_identity_from_message(), for logs.
int caller_identity_last_error(void);

#ifdef MYTOP_HAVE_LOGIND
#include <systemd/sd-bus.h>
// The identity of the sender of a bus message. False when the bus cannot say who it is.
bool caller_identity_from_message(sd_bus_message *m, struct caller_identity *out);
#endif

#endif
