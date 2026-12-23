// KWin's /Effects, /Compositor and /Session objects over a direct peer connection (tracker issue 1017, piece H).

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

#include "kwin_compositor_dbus.h"
#include "kwin_effects_dbus.h"
#include "kwin_session_dbus.h"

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

// Joins an "as" property into "a,b,c".
static void strings_property(const char *path, const char *interface, const char *property, char *out, size_t size) {
    sd_bus_message *reply = get_property(path, interface, property);
    REQUIRE(sd_bus_message_enter_container(reply, 'v', "as") >= 0);
    char **items = NULL;
    REQUIRE(sd_bus_message_read_strv(reply, &items) >= 0);
    out[0] = '\0';
    for (size_t i = 0; items && items[i]; i++) {
        if (i) strncat(out, ",", size - strlen(out) - 1);
        strncat(out, items[i], size - strlen(out) - 1);
        free(items[i]);
    }
    free(items);
    sd_bus_message_unref(reply);
}

static bool bool_call(const char *member, const char *name) {
    sd_bus_message *reply = call("/Effects", "org.kde.kwin.Effects", member, "s", name);
    int value = -1;
    REQUIRE(sd_bus_message_read(reply, "b", &value) >= 0);
    sd_bus_message_unref(reply);
    return value;
}

static void void_call(const char *member, const char *name) {
    sd_bus_message *reply = call("/Effects", "org.kde.kwin.Effects", member, "s", name);
    CHECK(sd_bus_message_is_method_error(reply, NULL) == 0);
    sd_bus_message_unref(reply);
}

// A provider with two effects, blur loaded.
static bool blur_loaded = true, zoom_loaded;
static int reconfigured;

static size_t fake_list(void *data, const char **names, size_t max) {
    (void)data;
    static const char *all[] = {"blur", "zoom"};
    for (size_t i = 0; i < 2 && i < max; i++) names[i] = all[i];
    return 2;
}

static bool *flag_for(const char *name) {
    if (!strcmp(name, "blur")) return &blur_loaded;
    if (!strcmp(name, "zoom")) return &zoom_loaded;
    return NULL;
}

static bool fake_is_loaded(void *data, const char *name) {
    (void)data;
    bool *flag = flag_for(name);
    return flag && *flag;
}

static bool fake_load(void *data, const char *name) {
    (void)data;
    bool *flag = flag_for(name);
    if (flag) *flag = true;
    return flag != NULL;
}

static void fake_unload(void *data, const char *name) {
    (void)data;
    bool *flag = flag_for(name);
    if (flag) *flag = false;
}

static void fake_reconfigure(void *data, const char *name) {
    (void)data;
    (void)name;
    reconfigured++;
}

static void test_compositor(void) {
    CHECK(strcmp(kwin_compositor_type_for_renderer("pixman"), "qpainter") == 0);
    CHECK(strcmp(kwin_compositor_type_for_renderer("gles2"), "gles") == 0);
    CHECK(strcmp(kwin_compositor_type_for_renderer(NULL), "gles") == 0);

    CHECK(bool_property("/Compositor", "org.kde.kwin.Compositing", "active"));
    CHECK(bool_property("/Compositor", "org.kde.kwin.Compositing", "compositingPossible"));
    CHECK(bool_property("/Compositor", "org.kde.kwin.Compositing", "platformRequiresCompositing"));
    CHECK(!bool_property("/Compositor", "org.kde.kwin.Compositing", "openGLIsBroken"));
    sd_bus_message *reply = get_property("/Compositor", "org.kde.kwin.Compositing", "compositingType");
    const char *type = NULL;
    CHECK(sd_bus_message_read(reply, "v", "s", &type) >= 0 && type && !strcmp(type, "gles"));
    sd_bus_message_unref(reply);
    reply = get_property("/Compositor", "org.kde.kwin.Compositing", "compositingNotPossibleReason");
    const char *reason = NULL;
    CHECK(sd_bus_message_read(reply, "v", "s", &reason) >= 0 && reason && !*reason);
    sd_bus_message_unref(reply);
    char list[128];
    strings_property("/Compositor", "org.kde.kwin.Compositing", "supportedOpenGLPlatformInterfaces", list,
        sizeof(list));
    CHECK(!strcmp(list, "egl"));
    reply = call("/Compositor", "org.kde.kwin.Compositing", "reinitialize", NULL);
    CHECK(sd_bus_message_is_method_error(reply, NULL) == 0);
    sd_bus_message_unref(reply);
}

static void test_effects(void) {
    char list[256];
    // Without effects, nothing is offered and nothing loads.
    strings_property("/Effects", "org.kde.kwin.Effects", "listOfEffects", list, sizeof(list));
    CHECK(!strcmp(list, ""));
    CHECK(!bool_call("isEffectSupported", "blur"));
    CHECK(!bool_call("loadEffect", "blur"));

    const struct kwin_effects_provider provider = {
        .list = fake_list,
        .is_loaded = fake_is_loaded,
        .load = fake_load,
        .unload = fake_unload,
        .reconfigure = fake_reconfigure,
    };
    kwin_effects_dbus_set_provider(&provider);
    strings_property("/Effects", "org.kde.kwin.Effects", "listOfEffects", list, sizeof(list));
    CHECK(!strcmp(list, "blur,zoom"));
    strings_property("/Effects", "org.kde.kwin.Effects", "loadedEffects", list, sizeof(list));
    CHECK(!strcmp(list, "blur"));
    strings_property("/Effects", "org.kde.kwin.Effects", "activeEffects", list, sizeof(list));
    CHECK(!strcmp(list, "blur"));

    CHECK(bool_call("isEffectSupported", "zoom"));
    CHECK(!bool_call("isEffectSupported", "wobblywindows"));
    CHECK(bool_call("isEffectLoaded", "blur"));
    CHECK(!bool_call("isEffectLoaded", "zoom"));
    CHECK(bool_call("loadEffect", "zoom") && zoom_loaded);
    CHECK(!bool_call("loadEffect", "wobblywindows"));
    CHECK(!bool_call("loadEffect", "../blur"));
    void_call("unloadEffect", "zoom");
    CHECK(!zoom_loaded);
    void_call("toggleEffect", "zoom");
    CHECK(zoom_loaded);
    void_call("toggleEffect", "zoom");
    CHECK(!zoom_loaded);
    void_call("reconfigureEffect", "blur");
    void_call("reconfigureEffect", "zoom");   // not loaded: nothing to reconfigure
    CHECK(reconfigured == 1);

    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, "/Effects", "org.kde.kwin.Effects",
        "areEffectsSupported") >= 0);
    REQUIRE(sd_bus_message_append(m, "as", 3, "zoom", "wobblywindows", "blur") >= 0);
    sd_bus_message *reply = finish_call(m);
    const void *values = NULL;
    size_t size = 0;
    REQUIRE(sd_bus_message_read_array(reply, 'b', &values, &size) >= 0);
    CHECK(size == 3 * sizeof(int));
    if (size == 3 * sizeof(int)) {
        const int *flags = values;
        CHECK(flags[0] && !flags[1] && flags[2]);
    }
    sd_bus_message_unref(reply);

    reply = call("/Effects", "org.kde.kwin.Effects", "supportInformation", "s", "blur");
    const char *text = NULL;
    CHECK(sd_bus_message_read(reply, "s", &text) >= 0 && text && !*text);
    sd_bus_message_unref(reply);
    reply = call("/Effects", "org.kde.kwin.Effects", "debug", "ss", "blur", "");
    CHECK(sd_bus_message_read(reply, "s", &text) >= 0 && text);
    sd_bus_message_unref(reply);

    kwin_effects_dbus_set_provider(NULL);
    strings_property("/Effects", "org.kde.kwin.Effects", "listOfEffects", list, sizeof(list));
    CHECK(!strcmp(list, ""));
}

static void test_session(struct kwin_session_dbus *session) {
    CHECK(kwin_session_dbus_state(session) == KWIN_SESSION_NORMAL);
    sd_bus_message *reply = call("/Session", "org.kde.KWin.Session", "setState", "u", 1u);
    CHECK(sd_bus_message_is_method_error(reply, NULL) == 0);
    sd_bus_message_unref(reply);
    CHECK(kwin_session_dbus_state(session) == KWIN_SESSION_SAVING);
    reply = call("/Session", "org.kde.KWin.Session", "setState", "u", 7u);
    CHECK(sd_bus_message_is_method_error(reply, NULL) > 0);
    sd_bus_message_unref(reply);
    reply = call("/Session", "org.kde.KWin.Session", "aboutToSaveSession", "s", "saved at previous logout");
    CHECK(sd_bus_message_is_method_error(reply, NULL) == 0);
    sd_bus_message_unref(reply);
    CHECK(kwin_session_dbus_name(session) && !strcmp(kwin_session_dbus_name(session), "saved at previous logout"));
    // Ending the session or closing every window is never done for a caller on the bus.
    reply = call("/Session", "org.kde.KWin.Session", "quit", NULL);
    CHECK(sd_bus_message_is_method_error(reply, SD_BUS_ERROR_ACCESS_DENIED) > 0);
    sd_bus_message_unref(reply);
    reply = call("/Session", "org.kde.KWin.Session", "closeWaylandWindows", NULL);
    CHECK(sd_bus_message_is_method_error(reply, SD_BUS_ERROR_ACCESS_DENIED) > 0);
    sd_bus_message_unref(reply);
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

    struct kwin_effects_dbus *effects = kwin_effects_dbus_create(server_bus);
    struct kwin_compositor_dbus *compositor = kwin_compositor_dbus_create(server_bus, "gles2");
    struct kwin_session_dbus *session = kwin_session_dbus_create(server_bus);
    REQUIRE(effects && compositor && session);

    test_compositor();
    test_effects();
    test_session(session);

    kwin_effects_dbus_destroy(effects);
    kwin_compositor_dbus_destroy(compositor);
    kwin_session_dbus_destroy(session);
    sd_bus_flush_close_unref(client);
    sd_bus_flush_close_unref(server_bus);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("KWin D-Bus objects: all checks passed");
    return 0;
}
