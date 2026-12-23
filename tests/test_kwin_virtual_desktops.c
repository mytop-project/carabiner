// org.kde.KWin.VirtualDesktopManager over a direct peer connection: the properties KDE's task
// manager and Virtual Desktops settings page read, the requests that change desktops, who may
// make them, and the signals (tracker #1017, K7).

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

#include "kwin_virtual_desktops.h"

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

#define PATH "/VirtualDesktopManager"
#define IFACE "org.kde.KWin.VirtualDesktopManager"

static sd_bus *server_bus, *client;
static bool permit = true;
static int refused_checks;
static struct virtual_desktops *desktops;
static int activations;

static bool write_allowed(void *data, void *message) {
    (void)data;
    CHECK(message != NULL);
    if (!permit) refused_checks++;
    return permit;
}

// The compositor switches when asked, as select_workspace does when nothing refuses.
static void activate(void *data, unsigned position) {
    (void)data;
    activations++;
    virtual_desktops_set_current(desktops, position);
}

static void pump(void) {
    for (int i = 0; i < 20; i++) {
        while (sd_bus_process(server_bus, NULL) > 0) {
        }
        while (sd_bus_process(client, NULL) > 0) {
        }
        nanosleep(&(struct timespec){0, 500000}, NULL);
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

// The reply; `*denied` says whether it was an AccessDenied error.
static sd_bus_message *finish_call(sd_bus_message *message, bool *denied) {
    struct call_state state = {0};
    sd_bus_slot *slot = NULL;
    REQUIRE(sd_bus_call_async(client, &slot, message, call_done, &state, 0) >= 0);
    sd_bus_message_unref(message);
    for (int i = 0; i < 100 && !state.done; i++) pump();
    sd_bus_slot_unref(slot);
    REQUIRE(state.done);
    if (denied) *denied = sd_bus_message_is_method_error(state.reply, SD_BUS_ERROR_ACCESS_DENIED) > 0;
    return state.reply;
}

static bool call_ok(sd_bus_message *message) {
    bool denied = false;
    sd_bus_message *reply = finish_call(message, &denied);
    const bool ok = sd_bus_message_is_method_error(reply, NULL) == 0;
    sd_bus_message_unref(reply);
    return ok;
}

static sd_bus_message *get(const char *property) {
    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, PATH, "org.freedesktop.DBus.Properties", "Get") >= 0);
    REQUIRE(sd_bus_message_append(m, "ss", IFACE, property) >= 0);
    sd_bus_message *reply = finish_call(m, NULL);
    REQUIRE(sd_bus_message_is_method_error(reply, NULL) == 0);
    return reply;
}

static uint32_t get_u(const char *property) {
    sd_bus_message *reply = get(property);
    uint32_t value = 0;
    REQUIRE(sd_bus_message_read(reply, "v", "u", &value) >= 0);
    sd_bus_message_unref(reply);
    return value;
}

static bool get_b(const char *property) {
    sd_bus_message *reply = get(property);
    int value = 0;
    REQUIRE(sd_bus_message_read(reply, "v", "b", &value) >= 0);
    sd_bus_message_unref(reply);
    return value;
}

static char current_id[64];
static const char *get_current(void) {
    sd_bus_message *reply = get("current");
    const char *value = NULL;
    REQUIRE(sd_bus_message_read(reply, "v", "s", &value) >= 0);
    snprintf(current_id, sizeof(current_id), "%s", value);
    sd_bus_message_unref(reply);
    return current_id;
}

// Each (position, id, name) of `desktops`, checked against the model.
static unsigned check_desktops_property(void) {
    sd_bus_message *reply = get("desktops");
    REQUIRE(sd_bus_message_enter_container(reply, 'v', "a(uss)") >= 0);
    REQUIRE(sd_bus_message_enter_container(reply, 'a', "(uss)") >= 0);
    unsigned seen = 0;
    uint32_t position;
    const char *id, *name;
    while (sd_bus_message_read(reply, "(uss)", &position, &id, &name) > 0) {
        CHECK(position == seen);
        CHECK(!strcmp(id, virtual_desktops_id(desktops, seen)));
        CHECK(!strcmp(name, virtual_desktops_name(desktops, seen)));
        seen++;
    }
    sd_bus_message_unref(reply);
    return seen;
}

static bool set_property(const char *property, const char *type, ...) {
    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, PATH, "org.freedesktop.DBus.Properties", "Set") >= 0);
    REQUIRE(sd_bus_message_append(m, "ss", IFACE, property) >= 0);
    REQUIRE(sd_bus_message_open_container(m, 'v', type) >= 0);
    va_list args;
    va_start(args, type);
    REQUIRE(sd_bus_message_appendv(m, type, args) >= 0);
    va_end(args);
    REQUIRE(sd_bus_message_close_container(m) >= 0);
    bool denied = false;
    sd_bus_message *reply = finish_call(m, &denied);
    const bool ok = sd_bus_message_is_method_error(reply, NULL) == 0;
    sd_bus_message_unref(reply);
    return ok;
}

static sd_bus_message *method(const char *name) {
    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, PATH, IFACE, name) >= 0);
    return m;
}

struct signals {
    int count, rows, current, wrapping, created, removed, data_changed;
    uint32_t last_count, last_rows, last_created_position;
    char last_current[64], last_removed[64];
};

static int on_signal(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)error;
    struct signals *s = data;
    const char *member = sd_bus_message_get_member(m);
    if (!strcmp(member, "countChanged")) {
        s->count++;
        sd_bus_message_read(m, "u", &s->last_count);
    } else if (!strcmp(member, "rowsChanged")) {
        s->rows++;
        sd_bus_message_read(m, "u", &s->last_rows);
    } else if (!strcmp(member, "currentChanged")) {
        const char *id = NULL;
        s->current++;
        if (sd_bus_message_read(m, "s", &id) > 0) snprintf(s->last_current, sizeof(s->last_current), "%s", id);
    } else if (!strcmp(member, "navigationWrappingAroundChanged")) {
        s->wrapping++;
    } else if (!strcmp(member, "desktopCreated")) {
        const char *id = NULL, *id2 = NULL, *name = NULL;
        s->created++;
        sd_bus_message_read(m, "s(uss)", &id, &s->last_created_position, &id2, &name);
    } else if (!strcmp(member, "desktopRemoved")) {
        const char *id = NULL;
        s->removed++;
        if (sd_bus_message_read(m, "s", &id) > 0) snprintf(s->last_removed, sizeof(s->last_removed), "%s", id);
    } else if (!strcmp(member, "desktopDataChanged")) {
        s->data_changed++;
    }
    return 0;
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

    desktops = virtual_desktops_create(NULL);
    REQUIRE(desktops);
    REQUIRE(virtual_desktops_insert(desktops, 1, "Work") == 1);
    REQUIRE(virtual_desktops_insert(desktops, 2, NULL) == 2);
    const struct kwin_virtual_desktops_host host = {.activate = activate};
    struct kwin_virtual_desktops *object = kwin_virtual_desktops_create(desktops, &host);
    REQUIRE(object);
    REQUIRE(kwin_virtual_desktops_attach(object, server_bus, write_allowed, NULL) >= 0);

    struct signals signals = {0};
    sd_bus_slot *signal_slot = NULL;
    REQUIRE(sd_bus_match_signal(client, &signal_slot, NULL, PATH, IFACE, NULL, on_signal, &signals) >= 0);

    // What libtaskmanager and the settings page read.
    CHECK(get_u("count") == 3);
    CHECK(get_u("rows") == 1);   // KWin's default of 2 rows, clamped to the one desktop it started with
    CHECK(!get_b("navigationWrappingAround"));
    CHECK(!strcmp(get_current(), virtual_desktops_id(desktops, 0)));
    CHECK(check_desktops_property() == 3);

    // createDesktop(position, name) as the settings page calls it.
    sd_bus_message *m = method("createDesktop");
    REQUIRE(sd_bus_message_append(m, "us", 1, "Chat") >= 0);
    CHECK(call_ok(m));
    pump();
    CHECK(virtual_desktops_count(desktops) == 4 && !strcmp(virtual_desktops_name(desktops, 1), "Chat"));
    CHECK(signals.created == 1 && signals.last_created_position == 1);
    CHECK(signals.count == 1 && signals.last_count == 4);
    CHECK(signals.data_changed == 2);   // "Work" and "Desktop 3" moved down a place
    CHECK(check_desktops_property() == 4);

    // setDesktopName(id, name); an unknown id does nothing.
    char chat_id[64];
    snprintf(chat_id, sizeof(chat_id), "%s", virtual_desktops_id(desktops, 1));
    m = method("setDesktopName");
    REQUIRE(sd_bus_message_append(m, "ss", chat_id, "Talk") >= 0);
    CHECK(call_ok(m));
    m = method("setDesktopName");
    REQUIRE(sd_bus_message_append(m, "ss", "no-such-desktop", "X") >= 0);
    CHECK(call_ok(m));
    pump();
    CHECK(!strcmp(virtual_desktops_name(desktops, 1), "Talk"));
    CHECK(signals.data_changed == 3);

    // current: switching goes through the compositor and is announced once.
    CHECK(set_property("current", "s", virtual_desktops_id(desktops, 2)));
    pump();
    CHECK(activations == 1 && virtual_desktops_current(desktops) == 2);
    CHECK(signals.current == 1 && !strcmp(signals.last_current, virtual_desktops_id(desktops, 2)));
    CHECK(set_property("current", "s", virtual_desktops_id(desktops, 2)));   // already current
    CHECK(set_property("current", "s", "no-such-desktop"));
    pump();
    CHECK(activations == 1 && signals.current == 1);

    // rows and wrapping.
    CHECK(set_property("rows", "u", 4));
    CHECK(set_property("navigationWrappingAround", "b", 1));
    pump();
    CHECK(get_u("rows") == 4 && signals.rows == 1 && signals.last_rows == 4);
    CHECK(get_b("navigationWrappingAround") && signals.wrapping == 1);

    // removeDesktop(id) of the desktop before the current: the current keeps its id, so no
    // currentChanged (KWin's m_lastDesktopId); rows clamp to the new count.
    const int current_signals = signals.current;
    m = method("removeDesktop");
    REQUIRE(sd_bus_message_append(m, "s", chat_id) >= 0);
    CHECK(call_ok(m));
    pump();
    CHECK(virtual_desktops_count(desktops) == 3 && virtual_desktops_find(desktops, chat_id) == -1);
    CHECK(signals.removed == 1 && !strcmp(signals.last_removed, chat_id));
    CHECK(signals.current == current_signals);
    CHECK(get_u("rows") == 3 && signals.last_rows == 3);

    // Nobody but the permitted sender changes anything; reading stays open.
    permit = false;
    m = method("createDesktop");
    REQUIRE(sd_bus_message_append(m, "us", 0, "Sneaky") >= 0);
    bool denied = false;
    sd_bus_message *reply = finish_call(m, &denied);
    CHECK(denied);
    sd_bus_message_unref(reply);
    m = method("removeDesktop");
    REQUIRE(sd_bus_message_append(m, "s", virtual_desktops_id(desktops, 0)) >= 0);
    reply = finish_call(m, &denied);
    CHECK(denied);
    sd_bus_message_unref(reply);
    m = method("setDesktopName");
    REQUIRE(sd_bus_message_append(m, "ss", virtual_desktops_id(desktops, 0), "Mine") >= 0);
    reply = finish_call(m, &denied);
    CHECK(denied);
    sd_bus_message_unref(reply);
    CHECK(!set_property("current", "s", virtual_desktops_id(desktops, 0)));
    CHECK(!set_property("rows", "u", 1));
    CHECK(!set_property("navigationWrappingAround", "b", 0));
    pump();
    CHECK(refused_checks == 6);
    CHECK(virtual_desktops_count(desktops) == 3 && activations == 1 && virtual_desktops_rows(desktops) == 3);
    CHECK(strcmp(virtual_desktops_name(desktops, 0), "Mine") != 0 && virtual_desktops_wrapping(desktops));
    CHECK(get_u("count") == 3);

    // Changes made elsewhere (the panel, the keyboard) are announced too.
    virtual_desktops_set_current(desktops, 0);
    pump();
    CHECK(signals.current == current_signals + 1 && !strcmp(signals.last_current, virtual_desktops_id(desktops, 0)));

    // After detaching, the object is gone from the bus and changes reach nobody.
    kwin_virtual_desktops_detach(object);
    m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, PATH, "org.freedesktop.DBus.Properties", "Get") >= 0);
    REQUIRE(sd_bus_message_append(m, "ss", IFACE, "count") >= 0);
    reply = finish_call(m, NULL);
    CHECK(sd_bus_message_is_method_error(reply, NULL) > 0);
    sd_bus_message_unref(reply);
    virtual_desktops_insert(desktops, 0, NULL);
    pump();
    CHECK(signals.created == 1);

    kwin_virtual_desktops_destroy(object);
    virtual_desktops_destroy(desktops);
    sd_bus_slot_unref(signal_slot);
    sd_bus_flush_close_unref(client);
    sd_bus_flush_close_unref(server_bus);
    if (failures) {
        fprintf(stderr, "kwin virtual desktops: %d check(s) failed\n", failures);
        return 1;
    }
    printf("kwin virtual desktops: all checks passed\n");
    return 0;
}
