// org.freedesktop.ScreenSaver over a direct peer connection: inhibit and
// uninhibit counting, lock and activity requests, idle time, and ActiveChanged.

#include <stdarg.h>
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

#include "screensaver_host.h"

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

static struct wl_event_loop *loop;
static sd_bus *client;
static int inhibit_changes, locks, activities;
static bool inhibited_now;

static void inhibit_changed(void *data, bool inhibited) {
    (void)data;
    inhibit_changes++;
    inhibited_now = inhibited;
}
static void do_lock(void *data) {
    (void)data;
    locks++;
}
static void do_activity(void *data) {
    (void)data;
    activities++;
}
static uint64_t idle_ms(void *data) {
    (void)data;
    return 12500;
}

static void pump(void) {
    for (int i = 0; i < 20; i++) {
        wl_event_loop_dispatch(loop, 0);
        while (sd_bus_process(client, NULL) > 0) {
        }
        nanosleep(&(struct timespec){0, 1000000}, NULL);
    }
}

struct call_state {
    bool done;
    sd_bus_message *reply;
};

static int call_done(sd_bus_message *reply, void *data, sd_bus_error *error) {
    (void)error;
    struct call_state *state = data;
    state->reply = sd_bus_message_ref(reply);
    state->done = true;
    return 0;
}

static sd_bus_message *call(const char *path, const char *interface, const char *member, const char *types, ...) {
    sd_bus_message *message = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &message, NULL, path, interface, member) >= 0);
    if (types && *types) {
        va_list ap;
        va_start(ap, types);
        REQUIRE(sd_bus_message_appendv(message, types, ap) >= 0);
        va_end(ap);
    }
    struct call_state state = {0};
    sd_bus_slot *slot = NULL;
    REQUIRE(sd_bus_call_async(client, &slot, message, call_done, &state, 0) >= 0);
    sd_bus_message_unref(message);
    for (int i = 0; i < 200 && !state.done; i++) pump();
    sd_bus_slot_unref(slot);
    REQUIRE(state.done);
    if (sd_bus_message_is_method_error(state.reply, NULL) > 0) {
        sd_bus_message_unref(state.reply);
        return NULL;
    }
    return state.reply;
}

static uint32_t call_u(const char *member, const char *types, ...) {
    sd_bus_message *message = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &message, NULL, "/ScreenSaver", "org.freedesktop.ScreenSaver", member) >= 0);
    if (types && *types) {
        va_list ap;
        va_start(ap, types);
        REQUIRE(sd_bus_message_appendv(message, types, ap) >= 0);
        va_end(ap);
    }
    struct call_state state = {0};
    sd_bus_slot *slot = NULL;
    REQUIRE(sd_bus_call_async(client, &slot, message, call_done, &state, 0) >= 0);
    sd_bus_message_unref(message);
    for (int i = 0; i < 200 && !state.done; i++) pump();
    sd_bus_slot_unref(slot);
    REQUIRE(state.done);
    uint32_t value = 0;
    if (sd_bus_message_is_method_error(state.reply, NULL) > 0 || sd_bus_message_read(state.reply, "u", &value) < 0) {
        value = UINT32_MAX;
    }
    sd_bus_message_unref(state.reply);
    return value;
}

static int signals_seen, last_signal;
static int on_active_changed(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)data;
    (void)error;
    int value = 0;
    sd_bus_message_read(m, "b", &value);
    signals_seen++;
    last_signal = value;
    return 0;
}

int main(void) {
    int pair[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == 0);
    sd_id128_t id;
    REQUIRE(sd_id128_randomize(&id) >= 0);
    sd_bus *server_bus = NULL;
    REQUIRE(sd_bus_new(&server_bus) >= 0);
    REQUIRE(sd_bus_set_fd(server_bus, pair[0], pair[0]) >= 0);
    REQUIRE(sd_bus_set_server(server_bus, 1, id) >= 0);
    REQUIRE(sd_bus_new(&client) >= 0);
    REQUIRE(sd_bus_set_fd(client, pair[1], pair[1]) >= 0);
    REQUIRE(sd_bus_start(server_bus) >= 0);
    REQUIRE(sd_bus_start(client) >= 0);
    loop = wl_event_loop_create();
    REQUIRE(loop);
    const struct screensaver_host_callbacks callbacks = {
        .inhibit_changed = inhibit_changed, .lock = do_lock, .activity = do_activity, .idle_ms = idle_ms,
    };
    struct screensaver_host *host = screensaver_host_create_on_bus(loop, server_bus, &callbacks);
    REQUIRE(host);

    // Inhibitions count; the compositor is told only about the edges.
    const uint32_t first = call_u("Inhibit", "ss", "Player", "Playing video");
    const uint32_t second = call_u("Inhibit", "ss", "Browser", "Video call");
    CHECK(first != UINT32_MAX && second != UINT32_MAX && first != second);
    CHECK(inhibited_now && inhibit_changes == 1 && screensaver_host_inhibited(host));
    call_u("UnInhibit", "u", first);
    CHECK(inhibited_now && inhibit_changes == 1);
    call_u("UnInhibit", "u", 9999u); // unknown cookie is harmless
    CHECK(inhibited_now);
    call_u("UnInhibit", "u", second);
    CHECK(!inhibited_now && inhibit_changes == 2 && !screensaver_host_inhibited(host));

    // The same interface answers on the second path and under the KDE name.
    sd_bus_message *reply = call("/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", "GetActive", NULL);
    int active = -1;
    REQUIRE(reply && sd_bus_message_read(reply, "b", &active) >= 0);
    CHECK(active == 0);
    sd_bus_message_unref(reply);
    reply = call("/ScreenSaver", "org.kde.screensaver", "GetActive", NULL);
    CHECK(reply != NULL);
    sd_bus_message_unref(reply);

    // Lock, activity, idle time.
    reply = call("/ScreenSaver", "org.freedesktop.ScreenSaver", "Lock", NULL);
    CHECK(reply && locks == 1);
    sd_bus_message_unref(reply);
    reply = call("/ScreenSaver", "org.freedesktop.ScreenSaver", "SimulateUserActivity", NULL);
    CHECK(reply && activities == 1);
    sd_bus_message_unref(reply);
    CHECK(call_u("GetSessionIdleTime", NULL) == 12);
    reply = call("/ScreenSaver", "org.freedesktop.ScreenSaver", "SetActive", "b", 1);
    int accepted = -1;
    REQUIRE(reply && sd_bus_message_read(reply, "b", &accepted) >= 0);
    CHECK(accepted == 1 && locks == 2);
    sd_bus_message_unref(reply);
    reply = call("/ScreenSaver", "org.freedesktop.ScreenSaver", "SetActive", "b", 0);
    REQUIRE(reply && sd_bus_message_read(reply, "b", &accepted) >= 0);
    CHECK(accepted == 0 && locks == 2); // unlocking is never offered
    sd_bus_message_unref(reply);

    // ActiveChanged follows the compositor's lock state.
    sd_bus_slot *signal_slot = NULL;
    REQUIRE(sd_bus_match_signal(client, &signal_slot, NULL, "/ScreenSaver", "org.freedesktop.ScreenSaver",
        "ActiveChanged", on_active_changed, NULL) >= 0);
    screensaver_host_set_active(host, true);
    pump();
    CHECK(signals_seen == 1 && last_signal == 1);
    screensaver_host_set_active(host, true); // no change, no signal
    pump();
    CHECK(signals_seen == 1);
    reply = call("/ScreenSaver", "org.freedesktop.ScreenSaver", "GetActive", NULL);
    REQUIRE(reply && sd_bus_message_read(reply, "b", &active) >= 0);
    CHECK(active == 1);
    sd_bus_message_unref(reply);
    screensaver_host_set_active(host, false);
    pump();
    CHECK(signals_seen == 2 && last_signal == 0);

    sd_bus_slot_unref(signal_slot);
    screensaver_host_destroy(host);
    sd_bus_flush_close_unref(client);
    sd_bus_unref(server_bus);
    wl_event_loop_destroy(loop);
    if (failures) {
        fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    return 0;
}
