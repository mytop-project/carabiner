// The org.kde.KWin facade over a direct peer connection: the active output
// answer, the tablet-mode properties and their change announcements.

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

#include "kwin_facade.h"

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
static const char *output_name = "DP-1";
static bool available, mode;

static const char *active_output(void *data) {
    (void)data;
    return output_name;
}

static bool tablet_available(void *data) {
    (void)data;
    return available;
}

static bool tablet_mode(void *data) {
    (void)data;
    return mode;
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

// Returns the reply, or NULL when the peer answered with an error.
static sd_bus_message *finish_call(sd_bus_message *message) {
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

static bool read_property(const char *property) {
    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, "/org/kde/KWin", "org.freedesktop.DBus.Properties",
        "Get") >= 0);
    REQUIRE(sd_bus_message_append(m, "ss", "org.kde.KWin.TabletModeManager", property) >= 0);
    sd_bus_message *reply = finish_call(m);
    REQUIRE(reply);
    int value = 0;
    REQUIRE(sd_bus_message_enter_container(reply, 'v', "b") >= 0);
    REQUIRE(sd_bus_message_read(reply, "b", &value) >= 0);
    sd_bus_message_unref(reply);
    return value;
}

struct announced {
    int available_signals, mode_signals, last_available, last_mode;
};

static int on_available(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)error;
    struct announced *announced = data;
    announced->available_signals++;
    sd_bus_message_read(m, "b", &announced->last_available);
    return 0;
}

static int on_mode(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)error;
    struct announced *announced = data;
    announced->mode_signals++;
    sd_bus_message_read(m, "b", &announced->last_mode);
    return 0;
}

static void fake_displays(void *data, output_management_info_fn fn, void *fn_data) {
    (void)data;
    struct output_management_info info;
    memset(&info, 0, sizeof(info));
    snprintf(info.name, sizeof(info.name), "eDP-1");
    info.enabled = true;
    info.internal = true;
    fn(fn_data, &info);
    memset(&info, 0, sizeof(info));
    snprintf(info.name, sizeof(info.name), "DP-2");
    info.enabled = false;
    fn(fn_data, &info);
}

static bool fake_lid_disabled(void *data, const char *name) {
    (void)data;
    return !strcmp(name, "DP-2");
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
    const struct kwin_facade_callbacks callbacks = {
        .active_output_name = active_output,
        .tablet_mode_available = tablet_available,
        .tablet_mode = tablet_mode,
        .displays_foreach = fake_displays,
        .display_lid_disabled = fake_lid_disabled,
    };
    struct kwin_facade *facade = kwin_facade_create_on_bus(loop, server_bus, &callbacks);
    REQUIRE(facade);

    struct announced announced = {0};
    sd_bus_slot *available_slot = NULL, *mode_slot = NULL;
    REQUIRE(sd_bus_match_signal(client, &available_slot, NULL, "/org/kde/KWin", "org.kde.KWin.TabletModeManager",
        "tabletModeAvailableChanged", on_available, &announced) >= 0);
    REQUIRE(sd_bus_match_signal(client, &mode_slot, NULL, "/org/kde/KWin", "org.kde.KWin.TabletModeManager",
        "tabletModeChanged", on_mode, &announced) >= 0);

    // activeOutputName: the name, then an error when there is none.
    {
        sd_bus_message *m = NULL;
        REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, "/KWin", "org.kde.KWin", "activeOutputName") >= 0);
        sd_bus_message *reply = finish_call(m);
        REQUIRE(reply);
        const char *name = NULL;
        CHECK(sd_bus_message_read(reply, "s", &name) >= 0 && name && !strcmp(name, "DP-1"));
        sd_bus_message_unref(reply);
        output_name = NULL;
        REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, "/KWin", "org.kde.KWin", "activeOutputName") >= 0);
        CHECK(finish_call(m) == NULL);
    }

    // GetDisplays: connector, enabled, built-in panel, switched off by the lid. Nothing else.
    {
        sd_bus_message *m = NULL;
        REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, "/org/mytop/Carabiner", "org.mytop.Carabiner", "GetDisplays") >= 0);
        sd_bus_message *reply = finish_call(m);
        REQUIRE(reply);
        CHECK(sd_bus_message_enter_container(reply, 'a', "(sbbb)") > 0);
        const char *name = NULL;
        int enabled = 0, internal = 0, lid = 0;
        CHECK(sd_bus_message_read(reply, "(sbbb)", &name, &enabled, &internal, &lid) > 0);
        CHECK(name && !strcmp(name, "eDP-1") && enabled && internal && !lid);
        CHECK(sd_bus_message_read(reply, "(sbbb)", &name, &enabled, &internal, &lid) > 0);
        CHECK(name && !strcmp(name, "DP-2") && !enabled && !internal && lid);
        CHECK(sd_bus_message_read(reply, "(sbbb)", &name, &enabled, &internal, &lid) == 0);
        sd_bus_message_unref(reply);
        // Nobody is authorized to change displays here, so Apply is refused.
        REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, "/org/mytop/Carabiner", "org.mytop.Carabiner.Displays", "Confirm") >= 0);
        CHECK(finish_call(m) == NULL);
        // The allow rules are Settings' to read and revoke; anyone else is refused.
        REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, "/org/mytop/Carabiner", "org.mytop.Carabiner.CallerRules", "List") >= 0);
        CHECK(finish_call(m) == NULL);
        REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, "/org/mytop/Carabiner", "org.mytop.Carabiner.CallerRules", "Revoke") >= 0);
        REQUIRE(sd_bus_message_append(m, "ss", "/usr/bin/tool", "block-shortcuts") >= 0);
        CHECK(finish_call(m) == NULL);
    }

    CHECK(!read_property("tabletModeAvailable") && !read_property("tabletMode"));

    // A change is announced once, as a signal, and the property follows.
    available = true;
    mode = true;
    kwin_facade_tablet_mode_changed(facade);
    kwin_facade_tablet_mode_changed(facade);
    pump();
    CHECK(announced.available_signals == 1 && announced.last_available == 1);
    CHECK(announced.mode_signals == 1 && announced.last_mode == 1);
    CHECK(read_property("tabletModeAvailable") && read_property("tabletMode"));

    mode = false;
    kwin_facade_tablet_mode_changed(facade);
    pump();
    CHECK(announced.available_signals == 1 && announced.mode_signals == 2 && announced.last_mode == 0);
    CHECK(read_property("tabletModeAvailable") && !read_property("tabletMode"));

    sd_bus_slot_unref(available_slot);
    sd_bus_slot_unref(mode_slot);
    kwin_facade_destroy(facade);
    sd_bus_flush_close_unref(server_bus);
    sd_bus_flush_close_unref(client);
    wl_event_loop_destroy(loop);
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    return 0;
}
