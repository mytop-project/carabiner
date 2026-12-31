// ScreenShot2's CaptureInteractive end to end through the real kwin_screenshot.c (tracker #1040, item 01): a private
// dbus-daemon, a caller on its own connection, a fake host that stands in for main.c's pick, and a fake helper script
// that reports and writes a picture the way tools/mytop-screenshot.c does. Checks that nothing is captured before the
// pick, that a screen picked on the second of two outputs is the one captured, and that cancel, a refused caller, a bad
// kind, a vanished window and the caller leaving the bus all end cleanly. Skips (77) without dbus-daemon.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <systemd/sd-bus.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wlr/render/pixman.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/util/log.h>

#include "caller_identity.h"

#include "kwin_screenshot.h"

#define PATH "/org/kde/KWin/ScreenShot2"
#define IFACE "org.kde.KWin.ScreenShot2"

static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            failures++; \
        } \
    } while (0)

#define REQUIRE(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: required check failed: %s\n", __FILE__, __LINE__, #condition); \
            exit(1); \
        } \
    } while (0)

static char dir[] = "/tmp/shot-interactive.XXXXXX";
static pid_t bus_pid;
static struct wl_display *display;
static struct wl_event_loop *loop;
static const char *server_name;

// The fake host.
static bool allow = true, locked;
static int pick_begins, pick_cancels;
static enum shot_pick_kind pick_kind;
static char pick_exe[256];
static kwin_screenshot_pick_done_fn pick_done_cb;
static void *pick_token;

static bool host_locked(void *data) {
    (void)data;
    return locked;
}

static size_t host_screens(void *data, struct shot_screen *out, size_t max) {
    (void)data;
    static const struct shot_screen screens[] = {
        {"HEADLESS-1", {0, 0, 64, 48}, 1.0},
        {"HEADLESS-2", {64, 0, 32, 24}, 1.0},
    };
    const size_t count = max < 2 ? max : 2;
    memcpy(out, screens, count * sizeof(*out));
    return count;
}

static const char *host_active_screen(void *data) {
    (void)data;
    return "HEADLESS-1";
}

static bool host_active_window(void *data, struct kwin_screenshot_window *out) {
    (void)data;
    (void)out;
    return false;
}

static bool host_window_for_surface(void *data, struct wlr_surface *surface, struct kwin_screenshot_window *out) {
    (void)data;
    (void)surface;
    (void)out;
    return false; // every picked window has closed by the time it is looked up
}

static bool host_pick_begin(void *data, enum shot_pick_kind kind, const char *caller_exe,
        kwin_screenshot_pick_done_fn done, void *token) {
    (void)data;
    pick_begins++;
    pick_kind = kind;
    snprintf(pick_exe, sizeof(pick_exe), "%s", caller_exe ? caller_exe : "");
    pick_done_cb = done;
    pick_token = token;
    return true;
}

static void host_pick_cancel(void *data) {
    (void)data;
    pick_cancels++;
    pick_done_cb = NULL;
}

static bool host_caller_allowed(void *data, const char *exe, char *why, size_t why_size) {
    (void)data;
    (void)exe;
    if (!allow) snprintf(why, why_size, "the test refuses");
    return allow;
}

static void finish_pick(struct wlr_surface *window, const char *screen) {
    REQUIRE(pick_done_cb);
    kwin_screenshot_pick_done_fn done = pick_done_cb;
    pick_done_cb = NULL;
    done(pick_token, window, screen);
}

// A call and its outcome.
struct call {
    bool done, ok;
    char error[128];
    char screen[64];
    uint32_t width, height;
    int pipe_fd;
    size_t bytes;
};

static int on_reply(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct call *call = userdata;
    call->done = true;
    if (sd_bus_message_is_method_error(m, NULL)) {
        const sd_bus_error *failure = sd_bus_message_get_error(m);
        snprintf(call->error, sizeof(call->error), "%s", failure->name);
        fprintf(stderr, "reply: %s: %s\n", failure->name, failure->message ? failure->message : "");
        return 0;
    }
    call->ok = true;
    if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return 0;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char *key = NULL;
        sd_bus_message_read(m, "s", &key);
        if (key && strcmp(key, "screen") == 0) {
            const char *value = NULL;
            sd_bus_message_read(m, "v", "s", &value);
            snprintf(call->screen, sizeof(call->screen), "%s", value ? value : "");
        } else if (key && strcmp(key, "width") == 0) {
            sd_bus_message_read(m, "v", "u", &call->width);
        } else if (key && strcmp(key, "height") == 0) {
            sd_bus_message_read(m, "v", "u", &call->height);
        } else {
            sd_bus_message_skip(m, "v");
        }
        sd_bus_message_exit_container(m);
    }
    return 0;
}

static void start_call(sd_bus *bus, uint32_t kind, struct call *call) {
    memset(call, 0, sizeof(*call));
    int pipe_fds[2];
    REQUIRE(pipe2(pipe_fds, O_CLOEXEC | O_NONBLOCK) == 0);
    call->pipe_fd = pipe_fds[0];
    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(bus, &m, server_name, PATH, IFACE, "CaptureInteractive") >= 0);
    REQUIRE(sd_bus_message_append(m, "u", kind) >= 0);
    REQUIRE(sd_bus_message_open_container(m, 'a', "{sv}") >= 0);
    REQUIRE(sd_bus_message_close_container(m) >= 0);
    REQUIRE(sd_bus_message_append(m, "h", pipe_fds[1]) >= 0);
    REQUIRE(sd_bus_call_async(bus, NULL, m, on_reply, call, 20 * 1000000ull) >= 0);
    sd_bus_message_unref(m);
    close(pipe_fds[1]);
}

static sd_bus *buses[4];
static struct call *calls[8];

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static void drain(struct call *call) {
    if (!call || call->pipe_fd < 0) return;
    char buffer[4096];
    for (;;) {
        const ssize_t n = read(call->pipe_fd, buffer, sizeof(buffer));
        if (n > 0) {
            call->bytes += (size_t)n;
            continue;
        }
        if (n == 0) {
            close(call->pipe_fd);
            call->pipe_fd = -1;
        }
        return;
    }
}

// Runs the compositor's loop and the callers' connections until `done` says so or five seconds pass.
static bool pump(bool (*done)(void)) {
    const uint64_t end = now_ms() + 5000;
    while (now_ms() < end) {
        wl_event_loop_dispatch(loop, 10);
        for (size_t i = 0; i < sizeof(buses) / sizeof(buses[0]); i++) {
            if (buses[i]) {
                while (sd_bus_process(buses[i], NULL) > 0) {
                }
            }
        }
        for (size_t i = 0; i < sizeof(calls) / sizeof(calls[0]); i++) drain(calls[i]);
        if (done && done()) return true;
    }
    return done ? done() : true;
}

static struct call *watched;
static int wanted_begins, wanted_cancels;
static bool call_done(void) {
    return watched->done;
}
static bool begins_reached(void) {
    return pick_begins >= wanted_begins;
}
static bool begins_and_cancels(void) {
    return pick_begins >= wanted_begins && pick_cancels >= wanted_cancels;
}
static bool helper_finished(void) {
    return watched->done && watched->pipe_fd < 0;
}

static bool argv_exists(void) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/argv", dir);
    return access(path, F_OK) == 0;
}

static char *read_argv(void) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/argv", dir);
    FILE *file = fopen(path, "r");
    if (!file) return NULL;
    char *text = calloc(1, 4096);
    if (text) text[fread(text, 1, 4095, file)] = '\0';
    fclose(file);
    return text;
}

static void remove_argv(void) {
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/argv", dir);
    unlink(path);
}

static sd_bus *connect_bus(const char *address) {
    sd_bus *bus = NULL;
    REQUIRE(sd_bus_new(&bus) >= 0);
    REQUIRE(sd_bus_set_address(bus, address) >= 0);
    REQUIRE(sd_bus_set_bus_client(bus, 1) >= 0);
    REQUIRE(sd_bus_negotiate_fds(bus, 1) >= 0);
    REQUIRE(sd_bus_start(bus) >= 0);
    return bus;
}

// Starts a private session bus. False when dbus-daemon is not installed.
static bool start_bus(char *address, size_t size) {
    int fds[2];
    REQUIRE(pipe2(fds, O_CLOEXEC) == 0);
    bus_pid = fork();
    REQUIRE(bus_pid >= 0);
    if (bus_pid == 0) {
        char fd_arg[32];
        const int out = dup(fds[1]); // not close-on-exec
        snprintf(fd_arg, sizeof(fd_arg), "--print-address=%d", out);
        execlp("dbus-daemon", "dbus-daemon", "--session", "--nofork", "--nopidfile", fd_arg, (char *)NULL);
        _exit(127);
    }
    close(fds[1]);
    size_t used = 0;
    for (;;) {
        const ssize_t n = read(fds[0], address + used, size - 1 - used);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        used += (size_t)n;
        if (memchr(address, '\n', used) || used >= size - 1) break;
    }
    close(fds[0]);
    address[used] = '\0';
    char *newline = strchr(address, '\n');
    if (newline) *newline = '\0';
    return address[0] != '\0';
}

static void stop_bus(void) {
    if (bus_pid > 0) {
        kill(bus_pid, SIGTERM);
        waitpid(bus_pid, NULL, 0);
        bus_pid = 0;
    }
}

static void write_helper(char *path, size_t size) {
    snprintf(path, size, "%s/helper.sh", dir);
    FILE *file = fopen(path, "w");
    REQUIRE(file);
    fputs("#!/bin/sh\n"
          "# Stands in for mytop-screenshot --raw: records its arguments, reports, writes the pixels.\n"
          "printf '%s\\n' \"$@\" > \"$SHOT_TEST_DIR/argv\"\n"
          "w=$2; h=$3\n"
          "printf 'ok %s %s %s 6\\n' \"$w\" \"$h\" \"$((w * 4))\" >&5\n"
          "head -c \"$((w * h * 4))\" /dev/zero >&4\n", file);
    fclose(file);
    REQUIRE(chmod(path, 0755) == 0);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    atexit(stop_bus); // a failed REQUIRE must not leave the bus daemon holding the test's output open
    wlr_log_init(WLR_DEBUG, NULL); // the service says why it refuses a caller
    struct caller_identity me;
    REQUIRE(caller_identity_from_pid(getpid(), (uint32_t)getuid(), &me));
    fprintf(stderr, "test identity: uid=%u euid=%u exe=%s\n", (unsigned)getuid(), (unsigned)geteuid(), me.exe);
    REQUIRE(mkdtemp(dir));
    setenv("SHOT_TEST_DIR", dir, 1);
    char address[1024];
    if (!start_bus(address, sizeof(address))) {
        stop_bus();
        rmdir(dir);
        puts("SKIP: no dbus-daemon");
        return 77;
    }
    char helper[PATH_MAX];
    write_helper(helper, sizeof(helper));

    display = wl_display_create();
    REQUIRE(display);
    loop = wl_display_get_event_loop(display);
    struct wlr_renderer *renderer = wlr_pixman_renderer_create();
    REQUIRE(renderer);

    sd_bus *server_bus = connect_bus(address);
    REQUIRE(sd_bus_get_unique_name(server_bus, &server_name) >= 0);
    const struct kwin_screenshot_host host = {
        .display = display,
        .renderer = renderer,
        .helper = helper,
        .locked = host_locked,
        .screens = host_screens,
        .active_screen = host_active_screen,
        .active_window = host_active_window,
        .window_for_surface = host_window_for_surface,
        .pick_begin = host_pick_begin,
        .pick_cancel = host_pick_cancel,
        .caller_allowed = host_caller_allowed,
    };
    struct kwin_screenshot *screenshot = kwin_screenshot_create_on_bus(&host, server_bus);
    REQUIRE(screenshot);

    sd_bus *caller = connect_bus(address);
    buses[0] = caller;
    {
        // Can the service's connection ask the bus who the caller is? (diagnosis for the identity check)
        const char *caller_name = NULL;
        while (sd_bus_get_unique_name(caller, &caller_name) < 0) sd_bus_process(caller, NULL);
        sd_bus_creds *creds = NULL;
        const int r = sd_bus_get_name_creds(server_bus, caller_name, SD_BUS_CREDS_PID | SD_BUS_CREDS_UID, &creds);
        pid_t creds_pid = 0;
        if (r >= 0) sd_bus_creds_get_pid(creds, &creds_pid);
        fprintf(stderr, "name creds for %s: %d (%s), pid %d, self %d\n", caller_name, r, r < 0 ? strerror(-r) : "ok",
            (int)creds_pid, (int)getpid());
        sd_bus_creds_unref(creds);
    }
    char self[PATH_MAX];
    const ssize_t self_length = readlink("/proc/self/exe", self, sizeof(self) - 1);
    REQUIRE(self_length > 0);
    self[self_length] = '\0';

    // A refused caller never sees a pick.
    struct call refused;
    calls[0] = &refused;
    allow = false;
    start_call(caller, SHOT_PICK_SCREEN, &refused);
    watched = &refused;
    CHECK(pump(call_done));
    CHECK(!refused.ok && strcmp(refused.error, IFACE ".Error.NoAuthorized") == 0);
    CHECK(pick_begins == 0);
    allow = true;

    // An unknown kind is refused without a pick.
    struct call bad_kind;
    calls[1] = &bad_kind;
    start_call(caller, 7, &bad_kind);
    watched = &bad_kind;
    CHECK(pump(call_done));
    CHECK(!bad_kind.ok && strcmp(bad_kind.error, SD_BUS_ERROR_INVALID_ARGS) == 0);
    CHECK(pick_begins == 0);

    // A screen picked on the second output: nothing runs before the pick, then exactly that output is captured.
    struct call screen;
    calls[2] = &screen;
    start_call(caller, SHOT_PICK_SCREEN, &screen);
    wanted_begins = 1;
    CHECK(pump(begins_reached));
    CHECK(pick_kind == SHOT_PICK_SCREEN);
    CHECK(strcmp(pick_exe, self) == 0); // named by the executable the kernel reports
    pump(NULL);
    CHECK(!screen.done);
    CHECK(!argv_exists()); // no helper started before the pick
    finish_pick(NULL, "HEADLESS-2");
    watched = &screen;
    CHECK(pump(helper_finished));
    CHECK(screen.ok);
    CHECK(strcmp(screen.screen, "HEADLESS-2") == 0);
    CHECK(screen.width == 32 && screen.height == 24);
    CHECK(screen.bytes == 32u * 24u * 4u);
    char *argv_text = read_argv();
    CHECK(argv_text && strstr(argv_text, "--raw\n32\n24\n"));
    CHECK(argv_text && strstr(argv_text, "--output\nHEADLESS-2\n"));
    CHECK(argv_text && !strstr(argv_text, "HEADLESS-1"));
    free(argv_text);
    remove_argv();

    // Cancelled (Escape, right click, timeout or lock in main.c): Cancelled, and the helper never runs.
    struct call cancelled;
    calls[3] = &cancelled;
    start_call(caller, SHOT_PICK_WINDOW, &cancelled);
    wanted_begins = 2;
    CHECK(pump(begins_reached));
    CHECK(pick_kind == SHOT_PICK_WINDOW);
    finish_pick(NULL, NULL);
    watched = &cancelled;
    CHECK(pump(call_done));
    CHECK(!cancelled.ok && strcmp(cancelled.error, IFACE ".Error.Cancelled") == 0);
    CHECK(!argv_exists());

    // A window that closed before it could be looked up: InvalidWindow, no helper.
    struct call gone;
    calls[4] = &gone;
    start_call(caller, SHOT_PICK_WINDOW, &gone);
    wanted_begins = 3;
    CHECK(pump(begins_reached));
    finish_pick((struct wlr_surface *)&gone, NULL); // the fake host never dereferences it
    watched = &gone;
    CHECK(pump(call_done));
    CHECK(!gone.ok && strcmp(gone.error, IFACE ".Error.InvalidWindow") == 0);
    CHECK(!argv_exists());

    // The caller leaves the bus during its pick: the pick is taken down and the next call waiting starts its own.
    sd_bus *leaving = connect_bus(address);
    buses[1] = leaving;
    struct call abandoned, behind;
    calls[5] = &abandoned;
    calls[6] = &behind;
    start_call(leaving, SHOT_PICK_WINDOW, &abandoned);
    wanted_begins = 4;
    CHECK(pump(begins_reached));
    start_call(caller, SHOT_PICK_SCREEN, &behind);
    pump(NULL);
    CHECK(pick_begins == 4); // queued behind, one pick at a time
    buses[1] = NULL;
    sd_bus_flush_close_unref(leaving);
    wanted_begins = 5;
    wanted_cancels = 1;
    CHECK(pump(begins_and_cancels));
    CHECK(pick_cancels == 1);
    CHECK(pick_kind == SHOT_PICK_SCREEN);
    finish_pick(NULL, NULL);
    watched = &behind;
    CHECK(pump(call_done));
    CHECK(strcmp(behind.error, IFACE ".Error.Cancelled") == 0);
    CHECK(!argv_exists());

    // Shutting down with a pick up takes it down without calling back.
    struct call last;
    calls[7] = &last;
    start_call(caller, SHOT_PICK_WINDOW, &last);
    wanted_begins = 6;
    CHECK(pump(begins_reached));
    kwin_screenshot_destroy(screenshot);
    CHECK(pick_cancels == 2);
    watched = &last;
    CHECK(pump(call_done));
    CHECK(strcmp(last.error, IFACE ".Error.Cancelled") == 0);

    for (size_t i = 0; i < sizeof(calls) / sizeof(calls[0]); i++) {
        if (calls[i] && calls[i]->pipe_fd >= 0) close(calls[i]->pipe_fd);
    }
    sd_bus_flush_close_unref(caller);
    sd_bus_flush_close_unref(server_bus);
    wlr_renderer_destroy(renderer);
    wl_display_destroy(display);
    stop_bus();
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/helper.sh", dir);
    unlink(path);
    remove_argv();
    rmdir(dir);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("kwin screenshot interactive: all checks passed");
    return 0;
}
