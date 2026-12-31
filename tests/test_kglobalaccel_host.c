// The org.kde.kglobalaccel host over a direct peer connection, so no session
// bus is needed. The "client" bus plays the part of KGlobalAccel; the host runs
// on a wayland event loop and both are pumped from this one thread.

#include <poll.h>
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

#include "caller_identity.h"
#include "kglobalaccel_host.h"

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

#define IFACE "org.kde.KGlobalAccel"
#define PATH "/kglobalaccel"

#define CTRL_ALT_K (0x04000000 | 0x08000000 | 'K')

static struct wl_event_loop *loop;
static sd_bus *client;
static bool locked;

static enum kglobalaccel_access access_answer = KGLOBALACCEL_DENY;
static pid_t access_pid;
static enum kglobalaccel_guarded access_what;
static char access_detail[160];
static kglobalaccel_answer_fn saved_answer;
static void *saved_pending;

static enum kglobalaccel_access access_cb(void *data, const struct caller_identity *caller,
        enum kglobalaccel_guarded what, const char *detail, kglobalaccel_answer_fn answer, void *pending) {
    (void)data;
    access_pid = caller->pid;
    access_what = what;
    snprintf(access_detail, sizeof(access_detail), "%s", detail ? detail : "");
    saved_answer = access_answer == KGLOBALACCEL_ASK ? answer : NULL;
    saved_pending = access_answer == KGLOBALACCEL_ASK ? pending : NULL;
    return access_answer;
}

static bool is_locked(void *data) {
    (void)data;
    return locked;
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

// Sends `message` without waiting; finish_started waits for its reply.
static void start_call(sd_bus_message *message, struct call_state *state, sd_bus_slot **slot) {
    REQUIRE(sd_bus_call_async(client, slot, message, call_done, state, 0) >= 0);
    sd_bus_message_unref(message);
}

static bool finish_started(struct call_state *state, sd_bus_slot *slot) {
    for (int i = 0; i < 200 && !state->done; i++) pump();
    sd_bus_slot_unref(slot);
    REQUIRE(state->done);
    const bool errored = sd_bus_message_is_method_error(state->reply, NULL) > 0;
    sd_bus_message_unref(state->reply);
    return !errored;
}

// Sends `message` and waits for the reply. Returns it, or NULL on an error reply.
static sd_bus_message *finish_call(sd_bus_message *message, bool *errored) {
    struct call_state state = {0};
    sd_bus_slot *slot = NULL;
    REQUIRE(sd_bus_call_async(client, &slot, message, call_done, &state, 0) >= 0);
    sd_bus_message_unref(message);
    for (int i = 0; i < 200 && !state.done; i++) pump();
    sd_bus_slot_unref(slot);
    REQUIRE(state.done);
    if (errored) *errored = sd_bus_message_is_method_error(state.reply, NULL) > 0;
    if (sd_bus_message_is_method_error(state.reply, NULL) > 0) {
        sd_bus_message_unref(state.reply);
        return NULL;
    }
    return state.reply;
}

static sd_bus_message *new_call(const char *member) {
    sd_bus_message *message = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &message, NULL, PATH, IFACE, member) >= 0);
    return message;
}

static void append_id(sd_bus_message *m, const char *component, const char *action) {
    REQUIRE(sd_bus_message_append(m, "as", 4, component, action, "Friendly component", "Friendly action") >= 0);
}

static void do_register(const char *component, const char *action) {
    sd_bus_message *m = new_call("doRegister");
    append_id(m, component, action);
    sd_bus_message *reply = finish_call(m, NULL);
    REQUIRE(reply);
    sd_bus_message_unref(reply);
}

// Counts the sequences of an "a(ai)" reply and returns the first key of the first one.
static size_t read_sequences(sd_bus_message *reply, int *first) {
    size_t count = 0;
    *first = 0;
    REQUIRE(sd_bus_message_enter_container(reply, 'a', "(ai)") >= 0);
    while (sd_bus_message_enter_container(reply, 'r', "ai") > 0) {
        REQUIRE(sd_bus_message_enter_container(reply, 'a', "i") >= 0);
        int key, index = 0;
        while (sd_bus_message_read_basic(reply, 'i', &key) > 0) {
            if (!count && !index) *first = key;
            index++;
        }
        sd_bus_message_exit_container(reply);
        sd_bus_message_exit_container(reply);
        count++;
    }
    return count;
}

// Returns how many keys the host kept for the action.
static size_t set_keys(const char *component, const char *action, int key, uint32_t flags, int *kept) {
    sd_bus_message *m = new_call("setShortcutKeys");
    append_id(m, component, action);
    REQUIRE(sd_bus_message_append(m, "a(ai)u", 1, 4, key, 0, 0, 0, flags) >= 0);
    sd_bus_message *reply = finish_call(m, NULL);
    REQUIRE(reply);
    const size_t count = read_sequences(reply, kept);
    sd_bus_message_unref(reply);
    return count;
}

struct signals {
    int pressed, released;
    char component[64], action[64];
    int64_t time;
};

static int on_signal(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)error;
    struct signals *signals = data;
    const char *component, *action;
    int64_t time;
    if (sd_bus_message_read(m, "ssx", &component, &action, &time) < 0) return 0;
    snprintf(signals->component, sizeof(signals->component), "%s", component);
    snprintf(signals->action, sizeof(signals->action), "%s", action);
    signals->time = time;
    if (!strcmp(sd_bus_message_get_member(m), "globalShortcutPressed")) {
        signals->pressed++;
    } else {
        signals->released++;
    }
    return 0;
}

static void test_key_mapping(void) {
    CHECK(kglobalaccel_qt_key_from_keysym('a') == 'A');
    CHECK(kglobalaccel_qt_key_from_keysym('7') == '7');
    CHECK(kglobalaccel_qt_key_from_keysym(0xff1b) == 0x01000000);
    CHECK(kglobalaccel_qt_key_from_keysym(0xffc2) == 0x01000034); // F5
    CHECK(kglobalaccel_qt_key_from_keysym(0x1008ff13) == 0x01000072);
    CHECK(kglobalaccel_qt_key_from_keysym(0xfd00) == 0);
    CHECK(kglobalaccel_qt_combined('k', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT) == CTRL_ALT_K);
    CHECK(kglobalaccel_qt_combined(0xff09, KGLOBALACCEL_MOD_LOGO) == (0x10000000 | 0x01000001));
    CHECK(kglobalaccel_qt_combined(0xfd00, 0) == 0);
}

static int internal_runs;
static void internal_action(void *data) {
    (*(int *)data)++;
}

// Actions the compositor answers itself, like KWin's "KDE Keyboard Layout Switcher" component (tracker #1017 A).
static void test_internal_actions(void) {
    int pair[2];
    REQUIRE(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == 0);
    sd_id128_t id;
    REQUIRE(sd_id128_randomize(&id) >= 0);
    sd_bus *server_side = NULL, *client_side = NULL;
    REQUIRE(sd_bus_new(&server_side) >= 0 && sd_bus_set_fd(server_side, pair[0], pair[0]) >= 0);
    REQUIRE(sd_bus_set_server(server_side, 1, id) >= 0);
    REQUIRE(sd_bus_new(&client_side) >= 0 && sd_bus_set_fd(client_side, pair[1], pair[1]) >= 0);
    REQUIRE(sd_bus_start(server_side) >= 0 && sd_bus_start(client_side) >= 0);
    struct wl_event_loop *own_loop = wl_event_loop_create();
    REQUIRE(own_loop);
    struct kglobalaccel_host *host = kglobalaccel_host_create_on_bus(own_loop, server_side, NULL);
    REQUIRE(host);
    const int meta_alt_k = KGLOBALACCEL_QT_META | KGLOBALACCEL_QT_ALT | 'K';
    CHECK(!kglobalaccel_host_add_internal(host, "KDE Keyboard Layout Switcher", "Keyboard Layout Switcher",
        "Switch to Next Keyboard Layout", "Switch to Next Keyboard Layout", &meta_alt_k, 1, NULL, NULL));
    CHECK(kglobalaccel_host_add_internal(host, "KDE Keyboard Layout Switcher", "Keyboard Layout Switcher",
        "Switch to Next Keyboard Layout", "Switch to Next Keyboard Layout", &meta_alt_k, 1, internal_action,
        &internal_runs));
    CHECK(kglobalaccel_host_active(host));
    CHECK(kglobalaccel_host_key(host, 10, 37, 'k', KGLOBALACCEL_MOD_LOGO | KGLOBALACCEL_MOD_ALT, true));
    CHECK(internal_runs == 1);
    CHECK(kglobalaccel_host_key(host, 20, 37, 'k', 0, false)); // its release is swallowed too
    CHECK(!kglobalaccel_host_key(host, 30, 37, 'k', KGLOBALACCEL_MOD_LOGO, true));
    CHECK(internal_runs == 1);

    // Modifier-only shortcuts (kglobalacceld keyEvent): Meta pressed and released alone fires the action whose
    // key is Meta, written either as Key_Meta or as Meta+Key_Meta; the modifier itself still reaches the window.
    int launcher_runs = 0;
    const int meta_alone = 0x10000000 | 0x01000022;
    CHECK(!kglobalaccel_host_holds_modifier_only(host, KGLOBALACCEL_MOD_LOGO));
    CHECK(kglobalaccel_host_add_internal(host, "plasmashell", "Plasma", "activate application launcher",
        "Activate Application Launcher", &meta_alone, 1, internal_action, &launcher_runs));
    CHECK(kglobalaccel_host_holds_modifier_only(host, KGLOBALACCEL_MOD_LOGO));
    CHECK(!kglobalaccel_host_holds_modifier_only(host, KGLOBALACCEL_MOD_SHIFT));
    CHECK(!kglobalaccel_host_key(host, 100, 125, 0xffeb, 0, true));
    CHECK(!kglobalaccel_host_key(host, 110, 125, 0xffeb, KGLOBALACCEL_MOD_LOGO, false));
    CHECK(launcher_runs == 1);
    // Meta with another key, a click or a scroll in between is not a tap.
    CHECK(!kglobalaccel_host_key(host, 120, 125, 0xffeb, 0, true));
    CHECK(!kglobalaccel_host_key(host, 130, 30, 'a', KGLOBALACCEL_MOD_LOGO, true));
    CHECK(!kglobalaccel_host_key(host, 140, 30, 'a', KGLOBALACCEL_MOD_LOGO, false));
    CHECK(!kglobalaccel_host_key(host, 150, 125, 0xffeb, KGLOBALACCEL_MOD_LOGO, false));
    CHECK(!kglobalaccel_host_key(host, 160, 125, 0xffeb, 0, true));
    kglobalaccel_host_cancel_modifier_only(host);
    CHECK(!kglobalaccel_host_key(host, 170, 125, 0xffeb, KGLOBALACCEL_MOD_LOGO, false));
    CHECK(launcher_runs == 1);
    // Meta then Shift, both released: fires for Meta+Shift, which nothing holds, not for Meta.
    CHECK(!kglobalaccel_host_key(host, 180, 125, 0xffeb, 0, true));
    CHECK(!kglobalaccel_host_key(host, 190, 42, 0xffe1, KGLOBALACCEL_MOD_LOGO, true));
    CHECK(!kglobalaccel_host_key(host, 200, 42, 0xffe1, KGLOBALACCEL_MOD_LOGO | KGLOBALACCEL_MOD_SHIFT, false));
    CHECK(!kglobalaccel_host_key(host, 210, 125, 0xffeb, KGLOBALACCEL_MOD_LOGO, false));
    CHECK(launcher_runs == 1);
    CHECK(!kglobalaccel_host_key(host, 220, 126, 0xffec, 0, true)); // Super_R too
    CHECK(!kglobalaccel_host_key(host, 230, 126, 0xffec, KGLOBALACCEL_MOD_LOGO, false));
    CHECK(launcher_runs == 2);
    kglobalaccel_host_destroy(host);
    sd_bus_flush_close_unref(server_side);
    sd_bus_flush_close_unref(client_side);
    wl_event_loop_destroy(own_loop);
}

// Tracker #1040, item 04: autoloading, keys kept while a program is not running, a foreign rebinding signalled to its
// owner, the store across a host restart, duplicates and keys released when a keyboard goes away.
#define CTRL_S (0x04000000 | 'S')
#define CTRL_ALT_S (0x04000000 | 0x08000000 | 'S')
#define FLAG_SET_PRESENT 2u

struct changed {
    int count, first, kept;
};

static int on_changed(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)error;
    struct changed *changed = data;
    if (sd_bus_message_skip(m, "as") < 0) return 0;
    changed->kept = (int)read_sequences(m, &changed->first);
    changed->count++;
    return 0;
}

static void call_simple(const char *member, const char *component, const char *action) {
    sd_bus_message *m = new_call(member);
    append_id(m, component, action);
    sd_bus_message *reply = finish_call(m, NULL);
    REQUIRE(reply);
    sd_bus_message_unref(reply);
}

static int get_first_key(const char *component, const char *action) {
    sd_bus_message *m = new_call("shortcutKeys");
    append_id(m, component, action);
    sd_bus_message *reply = finish_call(m, NULL);
    REQUIRE(reply);
    int first = 0;
    read_sequences(reply, &first);
    sd_bus_message_unref(reply);
    return first;
}

static struct kglobalaccel_host *start_host(const char *store, sd_bus **server_out) {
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
    const struct kglobalaccel_host_callbacks callbacks = {.locked = is_locked, .access = access_cb, .store_path = store};
    struct kglobalaccel_host *host = kglobalaccel_host_create_on_bus(loop, server_bus, &callbacks);
    REQUIRE(host);
    *server_out = server_bus;
    return host;
}

static void stop_host(struct kglobalaccel_host *host, sd_bus *server_bus) {
    kglobalaccel_host_destroy(host);
    sd_bus_unref(server_bus);
    sd_bus_flush_close_unref(client);
    client = NULL;
}

static void test_lifecycle(void) {
    sd_bus *saved_client = client;
    char dir[] = "/tmp/kglobalaccel-store.XXXXXX";
    REQUIRE(mkdtemp(dir));
    char store[sizeof(dir) + 32];
    snprintf(store, sizeof(store), "%s/mytop/global-shortcuts", dir);
    access_answer = KGLOBALACCEL_ALLOW;

    sd_bus *server_bus = NULL;
    struct kglobalaccel_host *host = start_host(store, &server_bus);
    struct changed changed = {0};
    sd_bus_slot *changed_slot = NULL, *released_slot = NULL;
    REQUIRE(sd_bus_match_signal(client, &changed_slot, NULL, PATH, IFACE, "yourShortcutsChanged", on_changed,
        &changed) >= 0);
    struct signals signals = {0};
    REQUIRE(sd_bus_match_signal(client, &released_slot, NULL, "/component/test_editor",
        "org.kde.kglobalaccel.Component", "globalShortcutReleased", on_signal, &signals) >= 0);

    // The program's first start sets its default key.
    do_register("test.editor", "save");
    do_register("test.editor", "save"); // twice: still one action
    int kept = 0;
    CHECK(set_keys("test.editor", "save", CTRL_S, FLAG_SET_PRESENT, &kept) == 1 && kept == CTRL_S);
    // The person rebinds it in System Settings; the program hears which key it got.
    {
        sd_bus_message *m = new_call("setForeignShortcutKeys");
        append_id(m, "test.editor", "save");
        REQUIRE(sd_bus_message_append(m, "a(ai)", 2, 4, CTRL_ALT_S, 0, 0, 0, 4, CTRL_ALT_S, 0, 0, 0) >= 0);
        sd_bus_message *reply = finish_call(m, NULL);
        REQUIRE(reply);
        sd_bus_message_unref(reply);
    }
    pump();
    CHECK(changed.count == 1 && changed.kept == 1 && changed.first == CTRL_ALT_S); // the duplicate is dropped
    // The program restarts: it says it stopped, starts, asks for its default again and keeps the person's key.
    call_simple("setInactive", "test.editor", "save");
    // Not running, its key stays its own.
    CHECK(set_keys("other.app", "take", CTRL_ALT_S, FLAG_SET_PRESENT, &kept) == 0);
    CHECK(!kglobalaccel_host_key(host, 10, 39, 's', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT, true));
    do_register("test.editor", "save");
    CHECK(set_keys("test.editor", "save", CTRL_S, FLAG_SET_PRESENT, &kept) == 1 && kept == CTRL_ALT_S);
    CHECK(!kglobalaccel_host_key(host, 11, 39, 's', KGLOBALACCEL_MOD_CTRL, true));
    CHECK(kglobalaccel_host_key(host, 12, 39, 's', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT, true));
    CHECK(kglobalaccel_host_key(host, 13, 39, 's', 0, false));
    // Asked without autoloading (System Settings' own setter), the key does change.
    CHECK(set_keys("test.editor", "save", CTRL_S, FLAG_SET_PRESENT | 4u, &kept) == 1 && kept == CTRL_S);
    CHECK(set_keys("test.editor", "save", CTRL_ALT_S, FLAG_SET_PRESENT | 4u, &kept) == 1 && kept == CTRL_ALT_S);
    stop_host(host, server_bus);
    sd_bus_slot_unref(changed_slot);
    sd_bus_slot_unref(released_slot);

    // The next session: the store brings the key back before the program runs.
    host = start_host(store, &server_bus);
    REQUIRE(sd_bus_match_signal(client, &released_slot, NULL, "/component/test_editor",
        "org.kde.kglobalaccel.Component", "globalShortcutReleased", on_signal, &signals) >= 0);
    CHECK(get_first_key("test.editor", "save") == CTRL_ALT_S);
    CHECK(!kglobalaccel_host_key(host, 20, 39, 's', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT, true));
    CHECK(set_keys("other.app", "take", CTRL_ALT_S, FLAG_SET_PRESENT, &kept) == 0);
    do_register("test.editor", "save");
    CHECK(set_keys("test.editor", "save", CTRL_S, FLAG_SET_PRESENT, &kept) == 1 && kept == CTRL_ALT_S);
    // A keyboard goes away with the shortcut held: the program hears the release.
    CHECK(kglobalaccel_host_key(host, 21, 39, 's', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT, true));
    const int released = signals.released;
    kglobalaccel_host_release_all(host, 22);
    pump();
    CHECK(signals.released == released + 1 && !strcmp(signals.action, "save"));
    CHECK(!kglobalaccel_host_key(host, 23, 39, 's', 0, false)); // nothing left to release
    stop_host(host, server_bus);
    sd_bus_slot_unref(released_slot);

    char path[sizeof(store) + 8];
    unlink(store);
    snprintf(path, sizeof(path), "%s/mytop", dir);
    rmdir(path);
    rmdir(dir);
    access_answer = KGLOBALACCEL_DENY;
    client = saved_client;
}

int main(void) {
    test_internal_actions();
    test_key_mapping();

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
    const struct kglobalaccel_host_callbacks callbacks = {.locked = is_locked, .access = access_cb};
    struct kglobalaccel_host *host = kglobalaccel_host_create_on_bus(loop, server_bus, &callbacks);
    REQUIRE(host);
    CHECK(!kglobalaccel_host_active(host));

    struct signals signals = {0};
    sd_bus_slot *pressed_slot = NULL, *released_slot = NULL;
    REQUIRE(sd_bus_match_signal(client, &pressed_slot, NULL, "/component/test_app",
        "org.kde.kglobalaccel.Component", "globalShortcutPressed", on_signal, &signals) >= 0);
    REQUIRE(sd_bus_match_signal(client, &released_slot, NULL, "/component/test_app",
        "org.kde.kglobalaccel.Component", "globalShortcutReleased", on_signal, &signals) >= 0);

    // A component that does not exist is an error, not an empty path.
    {
        sd_bus_message *m = new_call("getComponent");
        REQUIRE(sd_bus_message_append(m, "s", "test.app") >= 0);
        bool errored = false;
        sd_bus_message *reply = finish_call(m, &errored);
        CHECK(!reply && errored);
    }

    do_register("test.app", "launch");
    do_register("test.app", "other");
    {
        sd_bus_message *m = new_call("getComponent");
        REQUIRE(sd_bus_message_append(m, "s", "test.app") >= 0);
        sd_bus_message *reply = finish_call(m, NULL);
        REQUIRE(reply);
        const char *path = NULL;
        CHECK(sd_bus_message_read(reply, "o", &path) >= 0);
        CHECK(path && !strcmp(path, "/component/test_app"));
        sd_bus_message_unref(reply);
    }
    // Registering alone grabs nothing.
    CHECK(!kglobalaccel_host_active(host));
    CHECK(!kglobalaccel_host_key(host, 1, 37, 'k', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT, true));

    int kept = 0;
    CHECK(set_keys("test.app", "launch", CTRL_ALT_K, 0, &kept) == 1 && kept == CTRL_ALT_K);
    CHECK(kglobalaccel_host_active(host));

    // The same key for another action of the component is refused.
    CHECK(set_keys("test.app", "other", CTRL_ALT_K, 0, &kept) == 0);

    // The legacy integer form of the same call.
    {
        sd_bus_message *m = new_call("shortcut");
        append_id(m, "test.app", "launch");
        sd_bus_message *reply = finish_call(m, NULL);
        REQUIRE(reply);
        REQUIRE(sd_bus_message_enter_container(reply, 'a', "i") >= 0);
        int key = 0;
        CHECK(sd_bus_message_read_basic(reply, 'i', &key) > 0 && key == CTRL_ALT_K);
        sd_bus_message_unref(reply);
    }

    // A default does not become active.
    CHECK(set_keys("test.app", "other", 0x01000000 | 0x02000000, 8, &kept) == 1);
    CHECK(!kglobalaccel_host_key(host, 2, 9, 0xff1b, KGLOBALACCEL_MOD_SHIFT, true));

    // Press and release.
    CHECK(!kglobalaccel_host_key(host, 3, 38, 'k', KGLOBALACCEL_MOD_CTRL, true));
    CHECK(kglobalaccel_host_key(host, 1000, 37, 'k', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT, true));
    pump();
    CHECK(signals.pressed == 1 && signals.released == 0);
    CHECK(!strcmp(signals.component, "test.app") && !strcmp(signals.action, "launch") && signals.time == 1000);
    // The release is announced even when the modifiers were let go first, and even under a lock.
    locked = true;
    CHECK(kglobalaccel_host_key(host, 1100, 37, 'k', 0, false));
    pump();
    CHECK(signals.released == 1);
    CHECK(!kglobalaccel_host_key(host, 1200, 37, 'k', 0, false));

    // While locked a press is not taken.
    CHECK(!kglobalaccel_host_key(host, 1300, 37, 'k', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT, true));
    locked = false;

    // An inactive action stops firing; setting keys again revives it.
    {
        sd_bus_message *m = new_call("setInactive");
        append_id(m, "test.app", "launch");
        sd_bus_message *reply = finish_call(m, NULL);
        REQUIRE(reply);
        sd_bus_message_unref(reply);
    }
    CHECK(!kglobalaccel_host_key(host, 1400, 37, 'k', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT, true));
    // The program starting again says so (SetPresent, as KGlobalAccel always does) and keeps its key.
    CHECK(set_keys("test.app", "launch", CTRL_ALT_K, 2, &kept) == 1 && kept == CTRL_ALT_K);
    CHECK(kglobalaccel_host_key(host, 1500, 37, 'k', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT, true));
    CHECK(kglobalaccel_host_key(host, 1510, 37, 'k', 0, false));

    // Another component cannot take a held key; availability says so.
    {
        sd_bus_message *m = new_call("isGlobalShortcutAvailable");
        REQUIRE(sd_bus_message_append(m, "is", CTRL_ALT_K, "someone.else") >= 0);
        sd_bus_message *reply = finish_call(m, NULL);
        REQUIRE(reply);
        int available = 1;
        CHECK(sd_bus_message_read(reply, "b", &available) >= 0 && !available);
        sd_bus_message_unref(reply);
    }

    // unRegister drops the action and its key.
    {
        sd_bus_message *m = new_call("unRegister");
        append_id(m, "test.app", "launch");
        sd_bus_message *reply = finish_call(m, NULL);
        REQUIRE(reply);
        sd_bus_message_unref(reply);
    }
    CHECK(!kglobalaccel_host_key(host, 1600, 37, 'k', KGLOBALACCEL_MOD_CTRL | KGLOBALACCEL_MOD_ALT, true));

    // Switching every shortcut off needs the compositor's say-so, and the callback is told who asked.
    {
        access_answer = KGLOBALACCEL_DENY;
        sd_bus_message *m = new_call("blockGlobalShortcuts");
        REQUIRE(sd_bus_message_append(m, "b", 1) >= 0);
        bool errored = false;
        sd_bus_message *reply = finish_call(m, &errored);
        CHECK(errored);
        CHECK(!reply);
        sd_bus_message_unref(reply);
        CHECK(access_pid == getpid() && access_what == KGLOBALACCEL_GUARD_BLOCK);
        access_answer = KGLOBALACCEL_ALLOW;
        m = new_call("blockGlobalShortcuts");
        REQUIRE(sd_bus_message_append(m, "b", 1) >= 0);
        reply = finish_call(m, &errored);
        CHECK(reply);
        sd_bus_message_unref(reply);
        // Switching them back on is always allowed.
        access_answer = KGLOBALACCEL_DENY;
        m = new_call("blockGlobalShortcuts");
        REQUIRE(sd_bus_message_append(m, "b", 0) >= 0);
        errored = false;
        reply = finish_call(m, &errored);
        CHECK(reply && !errored);
        sd_bus_message_unref(reply);
    }

    // "Ask" keeps the call open until the person answers: a refusal, then an allowance.
    {
        access_answer = KGLOBALACCEL_ASK;
        struct call_state state = {0};
        sd_bus_slot *slot = NULL;
        sd_bus_message *m = new_call("blockGlobalShortcuts");
        REQUIRE(sd_bus_message_append(m, "b", 1) >= 0);
        start_call(m, &state, &slot);
        pump();
        CHECK(!state.done && saved_answer && saved_pending);
        if (saved_answer) saved_answer(saved_pending, false);
        CHECK(!finish_started(&state, slot));

        struct call_state allowed = {0};
        slot = NULL;
        m = new_call("blockGlobalShortcuts");
        REQUIRE(sd_bus_message_append(m, "b", 1) >= 0);
        start_call(m, &allowed, &slot);
        pump();
        CHECK(!allowed.done && saved_answer);
        if (saved_answer) saved_answer(saved_pending, true);
        CHECK(finish_started(&allowed, slot));

        access_answer = KGLOBALACCEL_DENY;
        m = new_call("blockGlobalShortcuts");
        REQUIRE(sd_bus_message_append(m, "b", 0) >= 0);
        bool errored = false;
        sd_bus_message *reply = finish_call(m, &errored);
        CHECK(reply && !errored);
        sd_bus_message_unref(reply);
    }

    // Changing another program's shortcut is guarded, the callback names the shortcut, and a refusal leaves the
    // keys as they were; once allowed the keys change.
    {
        do_register("test.app", "foreign");
        access_answer = KGLOBALACCEL_DENY;
        sd_bus_message *m = new_call("setForeignShortcut");
        append_id(m, "test.app", "foreign");
        REQUIRE(sd_bus_message_append(m, "ai", 1, CTRL_ALT_K) >= 0);
        bool errored = false;
        sd_bus_message *reply = finish_call(m, &errored);
        CHECK(errored && !reply);
        CHECK(access_what == KGLOBALACCEL_GUARD_FOREIGN && strstr(access_detail, "foreign"));

        access_answer = KGLOBALACCEL_ASK;
        struct call_state state = {0};
        sd_bus_slot *slot = NULL;
        m = new_call("setForeignShortcut");
        append_id(m, "test.app", "foreign");
        REQUIRE(sd_bus_message_append(m, "ai", 1, 0x01000030) >= 0); // F1
        start_call(m, &state, &slot);
        pump();
        CHECK(!state.done && saved_answer);
        if (saved_answer) saved_answer(saved_pending, true);
        CHECK(finish_started(&state, slot));
        access_answer = KGLOBALACCEL_DENY;
        m = new_call("shortcut");
        append_id(m, "test.app", "foreign");
        reply = finish_call(m, NULL);
        REQUIRE(reply);
        REQUIRE(sd_bus_message_enter_container(reply, 'a', "i") >= 0);
        int key = 0;
        CHECK(sd_bus_message_read_basic(reply, 'i', &key) > 0 && key == 0x01000030);
        sd_bus_message_unref(reply);

        // A shortcut that does not exist changes nothing and asks nothing.
        access_what = KGLOBALACCEL_GUARD_BLOCK;
        m = new_call("setForeignShortcut");
        append_id(m, "test.app", "missing");
        REQUIRE(sd_bus_message_append(m, "ai", 1, CTRL_ALT_K) >= 0);
        reply = finish_call(m, &errored);
        CHECK(reply && !errored && access_what == KGLOBALACCEL_GUARD_BLOCK);
        sd_bus_message_unref(reply);
    }

    // A question still open when the host goes away is dropped without a crash.
    {
        access_answer = KGLOBALACCEL_ASK;
        struct call_state state = {0};
        sd_bus_slot *slot = NULL;
        sd_bus_message *m = new_call("blockGlobalShortcuts");
        REQUIRE(sd_bus_message_append(m, "b", 1) >= 0);
        start_call(m, &state, &slot);
        pump();
        CHECK(!state.done);
        sd_bus_slot_unref(slot);
    }

    sd_bus_slot_unref(pressed_slot);
    sd_bus_slot_unref(released_slot);
    kglobalaccel_host_destroy(host);
    sd_bus_flush_close_unref(server_bus);
    sd_bus_flush_close_unref(client);
    client = NULL;
    test_lifecycle();
    wl_event_loop_destroy(loop);
    if (failures) {
        fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    return 0;
}
