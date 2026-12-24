// org.kde.KWin getWindowInfo and queryWindowInfo over a direct peer connection, with the facade's own /KWin vtable
// beside it (tracker #1017, piece E, K10).

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-id128.h>
#include <time.h>
#include <unistd.h>

#include "kwin_window_info.h"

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

static sd_bus_slot *start_call(const char *member, const char *uuid, struct call_state *state) {
    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, "/KWin", "org.kde.KWin", member) >= 0);
    if (uuid) REQUIRE(sd_bus_message_append(m, "s", uuid) >= 0);
    sd_bus_slot *slot = NULL;
    REQUIRE(sd_bus_call_async(client, &slot, m, call_done, state, 0) >= 0);
    sd_bus_message_unref(m);
    pump();
    return slot;
}

// Reads a string and an int out of an a{sv} reply.
static void read_map(sd_bus_message *reply, const char *string_key, char *string, size_t size, const char *int_key,
        int *number, size_t *entries) {
    *entries = 0;
    REQUIRE(sd_bus_message_enter_container(reply, 'a', "{sv}") >= 0);
    while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
        const char *key = NULL;
        REQUIRE(sd_bus_message_read(reply, "s", &key) >= 0);
        (*entries)++;
        const char *contents = NULL;
        char type = 0;
        REQUIRE(sd_bus_message_peek_type(reply, &type, &contents) >= 0);
        if (!strcmp(key, string_key) && !strcmp(contents, "s")) {
            const char *value = NULL;
            REQUIRE(sd_bus_message_read(reply, "v", "s", &value) >= 0);
            snprintf(string, size, "%s", value);
        } else if (!strcmp(key, int_key) && !strcmp(contents, "i")) {
            REQUIRE(sd_bus_message_read(reply, "v", "i", number) >= 0);
        } else {
            REQUIRE(sd_bus_message_skip(reply, "v") >= 0);
        }
        REQUIRE(sd_bus_message_exit_container(reply) >= 0);
    }
    REQUIRE(sd_bus_message_exit_container(reply) >= 0);
}

static bool allowed = true, pick_starts = true;
static int picks_started;

static bool fake_allowed(void *data, void *message) {
    (void)data;
    (void)message;
    return allowed;
}

static bool fake_lookup(void *data, const char *uuid, struct kwin_window_info_data *out) {
    (void)data;
    if (strcmp(uuid, "{11111111-2222-4333-8444-555555555555}")) return false;
    snprintf(out->uuid, sizeof(out->uuid), "%s", uuid);
    snprintf(out->resource_class, sizeof(out->resource_class), "org.kde.konsole");
    snprintf(out->caption, sizeof(out->caption), "~ : bash");
    out->desktop_count = 1;
    snprintf(out->desktops[0], sizeof(out->desktops[0]), "0f0e8d0c-1111-4222-8333-944455556666");
    out->width = 800;
    return true;
}

static bool fake_start_pick(void *data) {
    (void)data;
    picks_started++;
    return pick_starts;
}

static int method_reconfigure(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata;
    (void)error;
    return sd_bus_reply_method_return(m, "");
}

// The facade's own vtable on the same path and interface, as kwin_facade.c registers it.
static const sd_bus_vtable facade_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("reconfigure", "", "", method_reconfigure, 0),
    SD_BUS_VTABLE_END,
};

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

    sd_bus_slot *facade_slot = NULL;
    REQUIRE(sd_bus_add_object_vtable(server_bus, &facade_slot, "/KWin", "org.kde.KWin", facade_vtable, NULL) >= 0);
    const struct kwin_window_info_callbacks callbacks = {
        .sender_allowed = fake_allowed, .lookup = fake_lookup, .start_pick = fake_start_pick,
    };
    struct kwin_window_info *info = kwin_window_info_create(server_bus, &callbacks);
    REQUIRE(info != NULL);

    // The facade's method still answers beside ours.
    struct call_state state = {0};
    sd_bus_slot *slot = start_call("reconfigure", NULL, &state);
    REQUIRE(state.done);
    CHECK(!sd_bus_message_is_method_error(state.reply, NULL));
    sd_bus_message_unref(state.reply);
    sd_bus_slot_unref(slot);

    // A known window: its details. An unknown id: an empty map, as KWin answers.
    char text[256] = "";
    int number = 0;
    size_t entries = 0;
    state = (struct call_state){0};
    slot = start_call("getWindowInfo", "{11111111-2222-4333-8444-555555555555}", &state);
    REQUIRE(state.done && !sd_bus_message_is_method_error(state.reply, NULL));
    read_map(state.reply, "resourceClass", text, sizeof(text), "width", &number, &entries);
    CHECK(!strcmp(text, "org.kde.konsole") && number == 800 && entries > 20);
    sd_bus_message_unref(state.reply);
    sd_bus_slot_unref(slot);
    state = (struct call_state){0};
    slot = start_call("getWindowInfo", "{nope}", &state);
    REQUIRE(state.done && !sd_bus_message_is_method_error(state.reply, NULL));
    read_map(state.reply, "resourceClass", text, sizeof(text), "width", &number, &entries);
    CHECK(entries == 0);
    sd_bus_message_unref(state.reply);
    sd_bus_slot_unref(slot);

    // Anyone else is refused.
    allowed = false;
    state = (struct call_state){0};
    slot = start_call("getWindowInfo", "{11111111-2222-4333-8444-555555555555}", &state);
    REQUIRE(state.done);
    CHECK(sd_bus_message_is_method_error(state.reply, SD_BUS_ERROR_ACCESS_DENIED));
    sd_bus_message_unref(state.reply);
    sd_bus_slot_unref(slot);
    state = (struct call_state){0};
    slot = start_call("queryWindowInfo", NULL, &state);
    REQUIRE(state.done);
    CHECK(sd_bus_message_is_method_error(state.reply, SD_BUS_ERROR_ACCESS_DENIED) && picks_started == 0);
    sd_bus_message_unref(state.reply);
    sd_bus_slot_unref(slot);
    allowed = true;

    // queryWindowInfo waits for the person's click, then answers with the window picked.
    state = (struct call_state){0};
    slot = start_call("queryWindowInfo", NULL, &state);
    CHECK(!state.done && picks_started == 1 && kwin_window_info_picking(info));
    struct kwin_window_info_data picked = {0};
    fake_lookup(NULL, "{11111111-2222-4333-8444-555555555555}", &picked);
    kwin_window_info_pick_finished(info, &picked);
    pump();
    REQUIRE(state.done && !sd_bus_message_is_method_error(state.reply, NULL));
    read_map(state.reply, "caption", text, sizeof(text), "width", &number, &entries);
    CHECK(!strcmp(text, "~ : bash") && !kwin_window_info_picking(info));
    sd_bus_message_unref(state.reply);
    sd_bus_slot_unref(slot);

    // A cancelled pick is org.kde.KWin.Error.UserCancel; a pick that cannot start too.
    state = (struct call_state){0};
    slot = start_call("queryWindowInfo", NULL, &state);
    kwin_window_info_pick_finished(info, NULL);
    pump();
    REQUIRE(state.done);
    CHECK(sd_bus_message_is_method_error(state.reply, "org.kde.KWin.Error.UserCancel"));
    sd_bus_message_unref(state.reply);
    sd_bus_slot_unref(slot);
    pick_starts = false;
    state = (struct call_state){0};
    slot = start_call("queryWindowInfo", NULL, &state);
    REQUIRE(state.done);
    CHECK(sd_bus_message_is_method_error(state.reply, "org.kde.KWin.Error.UserCancel"));
    sd_bus_message_unref(state.reply);
    sd_bus_slot_unref(slot);

    kwin_window_info_destroy(info);
    sd_bus_slot_unref(facade_slot);
    sd_bus_flush_close_unref(client);
    sd_bus_flush_close_unref(server_bus);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
