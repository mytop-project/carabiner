// Caller identity: who is calling is read from the system, and an unrelated or replaced program is told apart.

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "caller_identity.h"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

int main(void) {
    CHECK(caller_exe_is_replaced("/usr/bin/tool (deleted)"));
    CHECK(!caller_exe_is_replaced("/usr/bin/tool"));
    CHECK(!caller_exe_is_replaced(""));

    struct caller_identity self;
    CHECK(caller_identity_from_pid(getpid(), getuid(), &self));
    CHECK(self.pid == getpid());
    CHECK(self.exe[0] == '/');
    CHECK(caller_identity_is_trustworthy(&self, getuid()));
    CHECK(!caller_identity_is_trustworthy(&self, getuid() + 1)); // another user is never trusted

    // A forked copy runs the same program; an unrelated program is a different one.
    pid_t same = fork();
    if (same == 0) {
        pause();
        _exit(0);
    }
    pid_t other = fork();
    if (other == 0) {
        execl("/bin/sleep", "sleep", "30", (char *)NULL);
        _exit(127);
    }
    nanosleep(&(struct timespec){0, 200 * 1000 * 1000}, NULL); // let the exec happen
    struct caller_identity copy, unrelated;
    CHECK(caller_identity_from_pid(same, getuid(), &copy));
    CHECK(caller_identity_from_pid(other, getuid(), &unrelated));
    CHECK(caller_identity_same_program(&self, &copy));
    CHECK(!caller_identity_same_program(&self, &unrelated));
    CHECK(strstr(unrelated.exe, "sleep") != NULL);
    CHECK(unrelated.cgroup[0] == '\0' || unrelated.cgroup[0] == '/');

    // A caller whose executable could not be read matches nothing, not even itself.
    struct caller_identity blank = {.uid = getuid(), .pid = 1};
    CHECK(!caller_identity_same_program(&blank, &blank));
    CHECK(!caller_identity_is_trustworthy(&blank, getuid()));

    char text[512];
    caller_identity_describe(&self, text, sizeof(text));
    CHECK(strstr(text, "exe=/") != NULL);
    char tiny[16];
    caller_identity_describe(&self, tiny, sizeof(tiny)); // cut to fit, never overflows
    CHECK(strlen(tiny) < sizeof(tiny));

    kill(same, SIGKILL);
    kill(other, SIGKILL);
    waitpid(same, NULL, 0);
    waitpid(other, NULL, 0);
    // Once the process is gone its identity cannot be read: a reused pid is never mistaken for it later.
    struct caller_identity gone;
    CHECK(!caller_identity_from_pid(other, getuid(), &gone));
    return failures ? 1 : 0;
}
