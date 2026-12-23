// KWin's /VirtualKeyboard object over a direct peer connection (tracker #1018): the properties the tray button and
// the portal read, the show mode and forceActivate reaching the compositor, and change signals only on real changes.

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

#include "kwin_virtual_keyboard_dbus.h"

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

static sd_bus *server_bus, *client;

static void pump(void) {
    for (int i = 0; i < 10; i++) {
        while (sd_bus_process(server_bus, NULL) > 0) {
        }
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

// Returns the reply, error replies included; the caller unrefs it.
static sd_bus_message *finish_call(sd_bus_message *message) {
    struct call_state state = {0};
    sd_bus_slot *slot = NULL;
    REQUIRE(sd_bus_call_async(client, &slot, message, call_done, &state, 0) >= 0);
    sd_bus_message_unref(message);
    for (int i = 0; i < 200 && !state.done; i++) pump();
    sd_bus_slot_unref(slot);
    REQUIRE(state.done);
    return state.reply;
}

static sd_bus_message *call(const char *path, const char *interface, const char *member, const char *types, ...) {
    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, path, interface, member) >= 0);
    if (types) {
        va_list args;
        va_start(args, types);
        REQUIRE(sd_bus_message_appendv(m, types, args) >= 0);
        va_end(args);
    }
    return finish_call(m);
}

static sd_bus_message *get_property(const char *path, const char *interface, const char *property) {
    sd_bus_message *reply = call(path, "org.freedesktop.DBus.Properties", "Get", "ss", interface, property);
    REQUIRE(sd_bus_message_is_method_error(reply, NULL) == 0);
    return reply;
}

static bool bool_property(const char *path, const char *interface, const char *property) {
    sd_bus_message *reply = get_property(path, interface, property);
    int value = -1;
    REQUIRE(sd_bus_message_read(reply, "v", "b", &value) >= 0);
    sd_bus_message_unref(reply);
    return value;
}

static struct kwin_virtual_keyboard_state fake = {.available = true, .mode = 1};
static int forced, signals_seen;

static void fake_state(void *data, struct kwin_virtual_keyboard_state *state) {
    (void)data;
    *state = fake;
}

static void fake_set_mode(void *data, int mode) {
    (void)data;
    fake.mode = mode;
}

static void fake_set_active(void *data, bool active) {
    (void)data;
    if (!active) fake.visible = false;
}

static void fake_force(void *data) {
    (void)data;
    forced++;
    fake.visible = true;
}

static int on_signal(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)m; (void)data; (void)error;
    signals_seen++;
    return 0;
}

static int int_property(const char *property) {
    sd_bus_message *reply = get_property("/VirtualKeyboard", "org.kde.kwin.VirtualKeyboard", property);
    int value = -1;
    REQUIRE(sd_bus_message_read(reply, "v", "i", &value) >= 0);
    sd_bus_message_unref(reply);
    return value;
}

int main(void) {
    int pair[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == 0);
    sd_id128_t id;
    REQUIRE(sd_id128_randomize(&id) >= 0);
    REQUIRE(sd_bus_new(&server_bus) >= 0);
    REQUIRE(sd_bus_set_fd(server_bus, pair[0], pair[0]) >= 0);
    REQUIRE(sd_bus_set_server(server_bus, 1, id) >= 0);
    REQUIRE(sd_bus_new(&client) >= 0);
    REQUIRE(sd_bus_set_fd(client, pair[1], pair[1]) >= 0);
    REQUIRE(sd_bus_start(server_bus) >= 0);
    REQUIRE(sd_bus_start(client) >= 0);

    const struct kwin_virtual_keyboard_callbacks callbacks = {
        .state = fake_state, .set_mode = fake_set_mode, .set_active = fake_set_active, .force_activate = fake_force,
    };
    struct kwin_virtual_keyboard_dbus *keyboard = kwin_virtual_keyboard_dbus_create(server_bus, &callbacks);
    REQUIRE(keyboard != NULL);
    REQUIRE(sd_bus_match_signal(client, NULL, NULL, "/VirtualKeyboard", "org.kde.kwin.VirtualKeyboard", NULL,
        on_signal, NULL) >= 0);

    const char *path = "/VirtualKeyboard", *interface = "org.kde.kwin.VirtualKeyboard";
    CHECK(bool_property(path, interface, "available"));
    CHECK(!bool_property(path, interface, "visible"));
    CHECK(!bool_property(path, interface, "activeClientSupportsTextInput"));
    CHECK(int_property("mode") == 1);

    // forceActivate (the tray button) reaches the compositor and announces the new visibility.
    sd_bus_message *reply = call(path, interface, "forceActivate", NULL);
    CHECK(sd_bus_message_is_method_error(reply, NULL) == 0);
    sd_bus_message_unref(reply);
    pump();
    CHECK(forced == 1 && bool_property(path, interface, "visible"));
    CHECK(signals_seen >= 1);

    // The mode is writable within 0 to 2.
    reply = call(path, "org.freedesktop.DBus.Properties", "Set", "ssv", interface, "mode", "i", 2);
    CHECK(sd_bus_message_is_method_error(reply, NULL) == 0);
    sd_bus_message_unref(reply);
    CHECK(int_property("mode") == 2);
    reply = call(path, "org.freedesktop.DBus.Properties", "Set", "ssv", interface, "mode", "i", 7);
    CHECK(sd_bus_message_is_method_error(reply, NULL) != 0);
    sd_bus_message_unref(reply);
    CHECK(int_property("mode") == 2);

    // active = false hides it.
    reply = call(path, "org.freedesktop.DBus.Properties", "Set", "ssv", interface, "active", "b", 0);
    CHECK(sd_bus_message_is_method_error(reply, NULL) == 0);
    sd_bus_message_unref(reply);
    CHECK(!bool_property(path, interface, "visible"));

    // willShowOnActive is what the compositor says.
    fake.will_show_on_active = true;
    reply = call(path, interface, "willShowOnActive", NULL);
    int will = -1;
    CHECK(sd_bus_message_read(reply, "b", &will) >= 0 && will == 1);
    sd_bus_message_unref(reply);

    // No change, no signal.
    pump();
    const int before = signals_seen;
    kwin_virtual_keyboard_dbus_changed(keyboard);
    pump();
    CHECK(signals_seen == before);

    kwin_virtual_keyboard_dbus_destroy(keyboard);
    sd_bus_flush_close_unref(client);
    sd_bus_flush_close_unref(server_bus);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    printf("kwin virtual keyboard: all checks passed\n");
    return 0;
}
