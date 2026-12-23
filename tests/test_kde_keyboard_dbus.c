// org.kde.keyboard /Layouts over a direct peer connection: the methods KWin's
// KeyboardLayoutDBusInterface offers, its signals, and the KConfig save
// notices that make the compositor reread kxkbrc (tracker #1017 piece A).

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

#include "kde_keyboard_dbus.h"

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
static struct kde_keyboard_dbus *dbus;
static int changed_signals, list_signals, reloads, announced;
static uint32_t last_changed;
static char last_file[32];

static void pump(void) {
    for (int i = 0; i < 20; i++) {
        wl_event_loop_dispatch(loop, 0);
        while (sd_bus_process(client, NULL) > 0) {
        }
        nanosleep(&(struct timespec){0, 1000000}, NULL);
    }
}

// What the compositor does with keyboard_layouts' event.
static void layout_changed(void *data, uint32_t index, bool announce) {
    (void)data;
    if (announce) announced++;
    kde_keyboard_dbus_layout_changed(dbus, index, announce);
}

static void config_changed(void *data, const char *file) {
    (void)data;
    reloads++;
    snprintf(last_file, sizeof(last_file), "%s", file);
}

static int on_changed(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)data;
    (void)error;
    uint32_t index = 99;
    if (sd_bus_message_read(m, "u", &index) >= 0) {
        changed_signals++;
        last_changed = index;
    }
    return 0;
}

static int on_list(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)m;
    (void)data;
    (void)error;
    list_signals++;
    return 0;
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

static sd_bus_message *call(const char *member, const char *types, ...) {
    sd_bus_message *message = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &message, NULL, "/Layouts", "org.kde.keyboard", member) >= 0);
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

    const struct keyboard_layouts_events events = {.layout_changed = layout_changed};
    struct keyboard_layouts *layouts = keyboard_layouts_create_from_text(&events, 25, 600,
        "[Layout]\nLayoutList=us,de\nDisplayNames=,DE\n", NULL);
    REQUIRE(layouts);
    const struct kde_keyboard_dbus_callbacks callbacks = {.config_changed = config_changed};
    dbus = kde_keyboard_dbus_create_on_bus(loop, server_bus, layouts, &callbacks);
    REQUIRE(dbus);
    sd_bus_unref(server_bus);

    sd_bus_slot *changed_slot = NULL, *list_slot = NULL;
    REQUIRE(sd_bus_match_signal(client, &changed_slot, NULL, "/Layouts", "org.kde.keyboard", "layoutChanged",
        on_changed, NULL) >= 0);
    REQUIRE(sd_bus_match_signal(client, &list_slot, NULL, "/Layouts", "org.kde.keyboard", "layoutListChanged",
        on_list, NULL) >= 0);

    uint32_t index = 99;
    sd_bus_message *reply = call("getLayout", NULL);
    REQUIRE(reply && sd_bus_message_read(reply, "u", &index) >= 0);
    CHECK(index == 0);
    sd_bus_message_unref(reply);

    if (keyboard_layouts_count(layouts) == 2) {
        reply = call("getLayoutsList", NULL);
        REQUIRE(reply);
        REQUIRE(sd_bus_message_enter_container(reply, 'a', "(sss)") >= 0);
        const char *short_name, *display_name, *long_name;
        REQUIRE(sd_bus_message_read(reply, "(sss)", &short_name, &display_name, &long_name) > 0);
        CHECK(!strcmp(short_name, "us") && !strcmp(display_name, "") && *long_name);
        REQUIRE(sd_bus_message_read(reply, "(sss)", &short_name, &display_name, &long_name) > 0);
        CHECK(!strcmp(short_name, "de") && !strcmp(display_name, "DE") && *long_name);
        CHECK(sd_bus_message_read(reply, "(sss)", &short_name, &display_name, &long_name) == 0);
        sd_bus_message_unref(reply);

        reply = call("switchToNextLayout", NULL);
        CHECK(reply != NULL);
        sd_bus_message_unref(reply);
        pump();
        CHECK(changed_signals == 1 && last_changed == 1 && announced == 1);

        int done = 0;
        reply = call("setLayout", "u", 0u);
        REQUIRE(reply && sd_bus_message_read(reply, "b", &done) >= 0);
        CHECK(done);
        sd_bus_message_unref(reply);
        reply = call("setLayout", "u", 5u);
        REQUIRE(reply && sd_bus_message_read(reply, "b", &done) >= 0);
        CHECK(!done);
        sd_bus_message_unref(reply);
        pump();
        CHECK(changed_signals == 2 && last_changed == 0);

        reply = call("switchToPreviousLayout", NULL);
        sd_bus_message_unref(reply);
        reply = call("getLayout", NULL);
        REQUIRE(reply && sd_bus_message_read(reply, "u", &index) >= 0);
        CHECK(index == 1);
        sd_bus_message_unref(reply);
    } else {
        fprintf(stderr, "No XKB data in this environment; layout list checks skipped\n");
    }

    kde_keyboard_dbus_layout_list_changed(dbus);
    pump();
    CHECK(list_signals == 1);

    // System Settings' save notice for kxkbrc; other files are not ours.
    REQUIRE(sd_bus_emit_signal(client, "/kxkbrc", "org.kde.kconfig.notify", "ConfigChanged", "a{saay}", 0) >= 0);
    pump();
    CHECK(reloads == 1 && !strcmp(last_file, "kxkbrc"));
    REQUIRE(sd_bus_emit_signal(client, "/kwinrc", "org.kde.kconfig.notify", "ConfigChanged", "a{saay}", 0) >= 0);
    REQUIRE(sd_bus_emit_signal(client, "/kcminputrc", "org.kde.kconfig.notify", "ConfigChanged", "a{saay}", 0) >= 0);
    pump();
    CHECK(reloads == 2 && !strcmp(last_file, "kcminputrc"));

    sd_bus_slot_unref(changed_slot);
    sd_bus_slot_unref(list_slot);
    kde_keyboard_dbus_destroy(dbus);
    keyboard_layouts_destroy(layouts);
    sd_bus_flush_close_unref(client);
    wl_event_loop_destroy(loop);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("org.kde.keyboard: all checks passed");
    return 0;
}
