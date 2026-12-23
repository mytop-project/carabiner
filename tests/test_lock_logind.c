// LockedHint and logind's lock requests over a direct connection to a fake
// logind session (tracker #1017 P3, design #1020 L1): the hint follows the
// compositor's lock state without repeats, Lock from logind locks, Lock from
// anyone else and Unlock from anyone never do, and a session logind already
// reports as locked locks at start.

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-id128.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>

#include "lock_logind.h"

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

#define SESSION_PATH "/org/freedesktop/login1/session/_32"
#define SESSION_INTERFACE "org.freedesktop.login1.Session"
#define LOGIND_NAME ":1.1"

static struct wl_event_loop *loop;
static sd_bus *fake; // the fake logind's end
static sd_bus *compositor; // the module's end
static int locks;
static int hint_calls, last_hint = -1, hint_reads;
static int fake_locked_hint;

static void do_lock(void *data) {
    (void)data;
    locks++;
}

static int set_locked_hint(sd_bus_message *message, void *data, sd_bus_error *error) {
    (void)data;
    (void)error;
    int hint = 0;
    REQUIRE(sd_bus_message_read(message, "b", &hint) >= 0);
    hint_calls++;
    last_hint = hint;
    fake_locked_hint = hint;
    return sd_bus_reply_method_return(message, NULL);
}

static int get_locked_hint(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *data, sd_bus_error *error) {
    (void)bus;
    (void)path;
    (void)interface;
    (void)property;
    (void)data;
    (void)error;
    hint_reads++;
    return sd_bus_message_append(reply, "b", fake_locked_hint);
}

static const sd_bus_vtable session_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("SetLockedHint", "b", "", set_locked_hint, 0),
    SD_BUS_PROPERTY("LockedHint", "b", get_locked_hint, 0, 0),
    SD_BUS_SIGNAL("Lock", "", 0),
    SD_BUS_SIGNAL("Unlock", "", 0),
    SD_BUS_VTABLE_END,
};

static void pump(void) {
    for (int i = 0; i < 30; i++) {
        wl_event_loop_dispatch(loop, 0);
        while (sd_bus_process(fake, NULL) > 0) {
        }
        nanosleep(&(struct timespec){0, 1000000}, NULL);
    }
}

static void emit(const char *member, const char *sender) {
    sd_bus_message *signal = NULL;
    REQUIRE(sd_bus_message_new_signal(fake, &signal, SESSION_PATH, SESSION_INTERFACE, member) >= 0);
    REQUIRE(sd_bus_message_set_sender(signal, sender) >= 0);
    REQUIRE(sd_bus_send(fake, signal, NULL) >= 0);
    sd_bus_message_unref(signal);
    pump();
}

static void connect_pair(void) {
    int pair[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == 0);
    sd_id128_t id;
    REQUIRE(sd_id128_randomize(&id) >= 0);
    fake = NULL;
    compositor = NULL;
    REQUIRE(sd_bus_new(&fake) >= 0);
    REQUIRE(sd_bus_set_fd(fake, pair[0], pair[0]) >= 0);
    REQUIRE(sd_bus_set_server(fake, 1, id) >= 0);
    REQUIRE(sd_bus_new(&compositor) >= 0);
    REQUIRE(sd_bus_set_fd(compositor, pair[1], pair[1]) >= 0);
    REQUIRE(sd_bus_start(fake) >= 0);
    REQUIRE(sd_bus_start(compositor) >= 0);
    REQUIRE(sd_bus_add_object_vtable(fake, NULL, SESSION_PATH, SESSION_INTERFACE, session_vtable, NULL) >= 0);
}

static void disconnect_pair(void) {
    sd_bus_flush_close_unref(fake);
    sd_bus_flush_close_unref(compositor);
    fake = NULL;
    compositor = NULL;
}

static void reset_counts(void) {
    locks = 0;
    hint_calls = 0;
    last_hint = -1;
    hint_reads = 0;
}

int main(void) {
    loop = wl_event_loop_create();
    REQUIRE(loop);
    const struct lock_logind_callbacks callbacks = {.lock = do_lock};

    // 1. logind already reports the session locked, compositor state unknown: lock at start.
    connect_pair();
    reset_counts();
    fake_locked_hint = 1;
    struct lock_logind *lock = lock_logind_create_on_bus(loop, compositor, SESSION_PATH, LOGIND_NAME,
        false, false, &callbacks);
    REQUIRE(lock);
    pump();
    CHECK(hint_reads == 1);
    CHECK(locks == 1);
    CHECK(hint_calls == 0);

    // The hint follows the compositor's lock state, once per change.
    lock_logind_set_locked(lock, true);
    pump();
    CHECK(hint_calls == 1 && last_hint == 1);
    lock_logind_set_locked(lock, true);
    pump();
    CHECK(hint_calls == 1);
    lock_logind_set_locked(lock, false);
    pump();
    CHECK(hint_calls == 2 && last_hint == 0);
    CHECK(fake_locked_hint == 0);

    // Lock from logind locks; from anyone else it does not.
    const int before = locks;
    emit("Lock", LOGIND_NAME);
    CHECK(locks == before + 1);
    emit("Lock", ":1.99");
    CHECK(locks == before + 1);

    // Unlock never unlocks or changes the hint, from logind or anyone else.
    lock_logind_set_locked(lock, true);
    pump();
    CHECK(hint_calls == 3 && last_hint == 1);
    emit("Unlock", LOGIND_NAME);
    emit("Unlock", ":1.99");
    CHECK(hint_calls == 3 && last_hint == 1);
    CHECK(locks == before + 1);

    // A late LockedHint answer never overrides the compositor's own state.
    lock_logind_destroy(lock);
    disconnect_pair();

    // 2. logind reports unlocked, state unknown: no lock.
    connect_pair();
    reset_counts();
    fake_locked_hint = 0;
    lock = lock_logind_create_on_bus(loop, compositor, SESSION_PATH, LOGIND_NAME, false, false, &callbacks);
    REQUIRE(lock);
    pump();
    CHECK(hint_reads == 1);
    CHECK(locks == 0);
    CHECK(hint_calls == 0);
    lock_logind_destroy(lock);
    disconnect_pair();

    // 3. The compositor is already locked at creation: tell logind, read nothing, ask for no lock.
    connect_pair();
    reset_counts();
    fake_locked_hint = 0;
    lock = lock_logind_create_on_bus(loop, compositor, SESSION_PATH, LOGIND_NAME, true, true, &callbacks);
    REQUIRE(lock);
    pump();
    CHECK(hint_reads == 0);
    CHECK(hint_calls == 1 && last_hint == 1);
    CHECK(locks == 0);
    lock_logind_destroy(lock);
    disconnect_pair();

    // 4. NULL is safe for the compositor's calls.
    lock_logind_set_locked(NULL, true);
    lock_logind_destroy(NULL);
    CHECK(lock_logind_create_on_bus(loop, NULL, SESSION_PATH, LOGIND_NAME, false, false, &callbacks) == NULL);

    wl_event_loop_destroy(loop);
    if (failures) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    return 0;
}
