// KWin's input device objects (kwin_input_devices.h) over a direct peer connection, with fake devices: the lists the
// Mouse and Touchpad settings pages ask for, every property they read with GetAll, changes applied and saved to
// kcminputrc in KWin's format, the caller check, KWin's load order and the reload on KGlobalSettings.notifyChange.

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-id128.h>
#include <time.h>
#include <unistd.h>

#include "input_config.h"
#include "kconfig_file.h"
#include "kwin_input_devices.h"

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
static bool allow;
static char rc_path[512];

// --- fake devices ---

struct fake {
    int applied[KID_KEY_COUNT];
    bool refuse[KID_KEY_COUNT];
    struct kid_settings last;
};
static struct fake touchpad_fake, mouse_fake, keyboard_fake;

static bool fake_apply(void *handle, enum kid_key key, const struct kid_settings *settings) {
    struct fake *fake = handle;
    if (fake->refuse[key]) return false;
    fake->applied[key]++;
    fake->last = *settings;
    return true;
}

static const struct kid_backend backend = {.apply = fake_apply};

static bool authorized(void *data, int pid) {
    (void)data;
    return allow && pid == getpid();
}

static struct kid_device_info touchpad_info(void) {
    struct kid_device_info info;
    memset(&info, 0, sizeof(info));
    snprintf(info.sys_name, sizeof(info.sys_name), "event5");
    snprintf(info.name, sizeof(info.name), "SYNA2393:00 06CB:CD80 Touchpad");
    info.vendor = 1739;
    info.product = 52619;
    info.pointer = info.touchpad = info.gesture = true;
    info.supported_buttons = 0x1 | 0x2;
    info.tap_finger_count = 3;
    info.supports_disable_events = info.supports_disable_on_external_mouse = info.supports_disable_while_typing = true;
    info.supports_pointer_acceleration = info.supports_left_handed = info.supports_middle_emulation = true;
    info.supports_natural_scroll = true;
    info.accel_profiles = KID_ACCEL_PROFILE_FLAT | KID_ACCEL_PROFILE_ADAPTIVE;
    info.scroll_methods = KID_SCROLL_2FG | KID_SCROLL_EDGE;
    info.click_methods = KID_CLICK_BUTTON_AREAS | KID_CLICK_CLICKFINGER;
    info.defaults.enabled = true;
    info.defaults.disable_while_typing = true;
    info.defaults.accel_profile = KID_ACCEL_PROFILE_ADAPTIVE;
    info.defaults.scroll_method = KID_SCROLL_2FG;
    info.defaults.click_method = KID_CLICK_BUTTON_AREAS;
    info.defaults.scroll_factor = 1.0;
    return info;
}

static struct kid_device_info mouse_info(void) {
    struct kid_device_info info;
    memset(&info, 0, sizeof(info));
    snprintf(info.sys_name, sizeof(info.sys_name), "event7");
    snprintf(info.name, sizeof(info.name), "Logitech USB Mouse");
    info.vendor = 1133;
    info.product = 49271;
    info.pointer = true;
    info.supported_buttons = 0x1 | 0x2 | 0x4 | 0x8 | 0x10;
    info.supports_pointer_acceleration = info.supports_left_handed = info.supports_middle_emulation = true;
    info.supports_natural_scroll = true;
    info.accel_profiles = KID_ACCEL_PROFILE_FLAT | KID_ACCEL_PROFILE_ADAPTIVE;
    info.scroll_methods = KID_SCROLL_ON_BUTTON_DOWN;
    info.defaults.enabled = true;
    info.defaults.accel_profile = KID_ACCEL_PROFILE_ADAPTIVE;
    info.defaults.scroll_button = 274;
    info.defaults.scroll_factor = 1.0;
    return info;
}

static struct kid_device_info keyboard_info(void) {
    struct kid_device_info info;
    memset(&info, 0, sizeof(info));
    snprintf(info.sys_name, sizeof(info.sys_name), "event3");
    snprintf(info.name, sizeof(info.name), "AT Translated Set 2 keyboard");
    info.keyboard = info.alphanumeric_keyboard = true;
    info.defaults.enabled = true;
    return info;
}

// --- bus helpers ---

static void pump(void) {
    for (int i = 0; i < 20; i++) {
        while (sd_bus_process(server_bus, NULL) > 0) {
        }
        while (sd_bus_process(client, NULL) > 0) {
        }
        nanosleep(&(struct timespec){0, 200000}, NULL);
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

// The reply; on an error reply, NULL with the error name copied into `error_name`.
static sd_bus_message *finish_call(sd_bus_message *message, char *error_name, size_t size) {
    struct call_state state = {0};
    sd_bus_slot *slot = NULL;
    REQUIRE(sd_bus_call_async(client, &slot, message, call_done, &state, 0) >= 0);
    sd_bus_message_unref(message);
    for (int i = 0; i < 200 && !state.done; i++) pump();
    sd_bus_slot_unref(slot);
    REQUIRE(state.done);
    if (sd_bus_message_is_method_error(state.reply, NULL) > 0) {
        const sd_bus_error *error = sd_bus_message_get_error(state.reply);
        if (error_name) snprintf(error_name, size, "%s", error && error->name ? error->name : "");
        sd_bus_message_unref(state.reply);
        return NULL;
    }
    return state.reply;
}

static size_t list(const char *method, char names[][32], size_t max) {
    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, "/org/kde/KWin/InputDevice",
        "org.kde.KWin.InputDeviceManager", method) >= 0);
    sd_bus_message *reply = finish_call(m, NULL, 0);
    REQUIRE(reply);
    REQUIRE(sd_bus_message_enter_container(reply, 'a', "s") > 0);
    size_t count = 0;
    const char *name = NULL;
    while (sd_bus_message_read(reply, "s", &name) > 0) {
        if (count < max) snprintf(names[count], 32, "%s", name);
        count++;
    }
    sd_bus_message_unref(reply);
    return count;
}

static sd_bus_message *get_all(const char *sys_name) {
    char path[128];
    snprintf(path, sizeof(path), "/org/kde/KWin/InputDevice/%s", sys_name);
    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, path, "org.freedesktop.DBus.Properties", "GetAll") >= 0);
    REQUIRE(sd_bus_message_append(m, "s", "org.kde.KWin.InputDevice") >= 0);
    return finish_call(m, NULL, 0);
}

static bool has_property(sd_bus_message *all, const char *wanted, char *type_out) {
    REQUIRE(sd_bus_message_rewind(all, true) >= 0);
    REQUIRE(sd_bus_message_enter_container(all, 'a', "{sv}") > 0);
    bool found = false;
    while (sd_bus_message_enter_container(all, 'e', "sv") > 0) {
        const char *name = NULL, *contents = NULL;
        char type = 0;
        REQUIRE(sd_bus_message_read(all, "s", &name) >= 0);
        REQUIRE(sd_bus_message_peek_type(all, &type, &contents) >= 0);
        if (!strcmp(name, wanted)) {
            found = true;
            if (type_out) *type_out = contents ? contents[0] : 0;
        }
        REQUIRE(sd_bus_message_skip(all, "v") >= 0);
        REQUIRE(sd_bus_message_exit_container(all) >= 0);
    }
    return found;
}

// Sets a property; returns the error name, or "" on success.
static const char *set_property(const char *sys_name, const char *property, char type, const void *value) {
    static char error[256];
    error[0] = '\0';
    char path[128];
    snprintf(path, sizeof(path), "/org/kde/KWin/InputDevice/%s", sys_name);
    sd_bus_message *m = NULL;
    REQUIRE(sd_bus_message_new_method_call(client, &m, NULL, path, "org.freedesktop.DBus.Properties", "Set") >= 0);
    REQUIRE(sd_bus_message_append(m, "ss", "org.kde.KWin.InputDevice", property) >= 0);
    const char signature[2] = {type, 0};
    REQUIRE(sd_bus_message_open_container(m, 'v', signature) >= 0);
    if (type == 'b') {
        REQUIRE(sd_bus_message_append(m, "b", *(const int *)value) >= 0);
    } else if (type == 'd') {
        REQUIRE(sd_bus_message_append(m, "d", *(const double *)value) >= 0);
    } else {
        REQUIRE(sd_bus_message_append(m, "u", *(const uint32_t *)value) >= 0);
    }
    REQUIRE(sd_bus_message_close_container(m) >= 0);
    sd_bus_message *reply = finish_call(m, error, sizeof(error));
    if (reply) sd_bus_message_unref(reply);
    return error;
}

static bool rc_value(const char *group, const char *key, char *out, size_t size) {
    return kconfig_file_value(rc_path, group, key, out, size);
}

static void write_rc(const char *text) {
    FILE *file = fopen(rc_path, "w");
    REQUIRE(file);
    fputs(text, file);
    fclose(file);
}

struct signals {
    int added, removed;
    char last[32];
};

static int on_added(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)error;
    struct signals *signals = data;
    const char *name = NULL;
    if (sd_bus_message_read(m, "s", &name) >= 0 && name) snprintf(signals->last, sizeof(signals->last), "%s", name);
    signals->added++;
    return 0;
}

static int on_removed(sd_bus_message *m, void *data, sd_bus_error *error) {
    (void)error;
    struct signals *signals = data;
    const char *name = NULL;
    if (sd_bus_message_read(m, "s", &name) >= 0 && name) snprintf(signals->last, sizeof(signals->last), "%s", name);
    signals->removed++;
    return 0;
}

#define TOUCHPAD_GROUP "Libinput][1739][52619][SYNA2393:00 06CB:CD80 Touchpad"
#define MOUSE_GROUP "Libinput][1133][49271][Logitech USB Mouse"

int main(void) {
    char dir[] = "/tmp/test-kwin-input-devices-XXXXXX";
    REQUIRE(mkdtemp(dir));
    snprintf(rc_path, sizeof(rc_path), "%s/kcminputrc", dir);
    // KWin's order: [Libinput][Defaults][Touchpad] replaces the defaults, the device group goes on top.
    write_rc("[Libinput][Defaults][Touchpad]\nTapToClick=false\nNaturalScroll=true\n\n"
        "[" TOUCHPAD_GROUP "]\nPointerAcceleration=0.250\nClickMethod=2\n\n[Mouse]\ncursorTheme=breeze_cursors\n");

    // The old Mytop file: the mouse gets a flat profile from it; the touchpad's own group wins over it.
    struct input_config legacy;
    input_config_defaults(&legacy);
    REQUIRE(input_config_parse(&legacy, "pointer accel-profile=flat accel=0.5\ntouchpad accel=-0.75\n") == 0);

    const struct kwin_input_devices_callbacks callbacks = {.authorized = authorized};
    struct kwin_input_devices *devices = kwin_input_devices_create(&callbacks, &legacy, rc_path);
    REQUIRE(devices);
    struct kid_device_info info = touchpad_info();
    REQUIRE(kwin_input_devices_add(devices, &touchpad_fake, &info, &backend));
    info = mouse_info();
    REQUIRE(kwin_input_devices_add(devices, &mouse_fake, &info, &backend));
    info = keyboard_info();
    REQUIRE(kwin_input_devices_add(devices, &keyboard_fake, &info, &backend));
    // A second device with the same system name, and one whose name can't be an object path, are not listed.
    info = mouse_info();
    CHECK(!kwin_input_devices_add(devices, &info, &info, &backend));
    snprintf(info.sys_name, sizeof(info.sys_name), "bad/name");
    CHECK(!kwin_input_devices_add(devices, &info, &info, &backend));

    {
        const struct kid_settings *pad = kwin_input_devices_settings(devices, &touchpad_fake);
        REQUIRE(pad);
        CHECK(!pad->tap_to_click);              // Defaults group
        CHECK(pad->natural_scroll);             // Defaults group
        CHECK(pad->tap_and_drag);               // KWin's own default
        CHECK(pad->pointer_acceleration == 0.25); // device group beats the old file's -0.75
        CHECK(pad->click_method == KID_CLICK_CLICKFINGER);
        CHECK(touchpad_fake.applied[KID_CLICK_METHOD] == 1 && touchpad_fake.last.click_method == KID_CLICK_CLICKFINGER);
        const struct kid_settings *mouse = kwin_input_devices_settings(devices, &mouse_fake);
        REQUIRE(mouse);
        CHECK(mouse->accel_profile == KID_ACCEL_PROFILE_FLAT); // old file
        CHECK(mouse->pointer_acceleration == 0.5);
        CHECK(!mouse->tap_to_click && mouse_fake.applied[KID_TAP_TO_CLICK] == 0); // a mouse has no tapping
        CHECK(keyboard_fake.applied[KID_ENABLED] == 0); // keyboards are not configured here
        CHECK(kwin_input_devices_scroll_factor(devices, &mouse_fake) == 1.0);
        CHECK(kwin_input_devices_scroll_factor(devices, &info) == 1.0); // unknown device
    }

    // The peer bus.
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
    kwin_input_devices_attach_bus(devices, server_bus);

    struct signals signals = {0};
    sd_bus_slot *added_slot = NULL, *removed_slot = NULL;
    REQUIRE(sd_bus_match_signal(client, &added_slot, NULL, "/org/kde/KWin/InputDevice",
        "org.kde.KWin.InputDeviceManager", "deviceAdded", on_added, &signals) >= 0);
    REQUIRE(sd_bus_match_signal(client, &removed_slot, NULL, "/org/kde/KWin/InputDevice",
        "org.kde.KWin.InputDeviceManager", "deviceRemoved", on_removed, &signals) >= 0);

    // The lists libkwindevices' DevicesModel asks for.
    {
        char names[8][32];
        CHECK(list("ListPointers", names, 8) == 2 && !strcmp(names[0], "event5") && !strcmp(names[1], "event7"));
        CHECK(list("ListKeyboards", names, 8) == 1 && !strcmp(names[0], "event3"));
        CHECK(list("ListTouch", names, 8) == 0);
    }

    // Every property the stock pages read in one GetAll (kwin_wl_device.cpp, kwinwaylandtouchpad.cpp), with
    // KWin's D-Bus types.
    {
        static const struct {
            const char *name;
            char type;
        } wanted[] = {
            {"name", 's'}, {"sysName", 's'}, {"supportsDisableEvents", 'b'}, {"enabled", 'b'},
            {"supportedButtons", 'i'}, {"supportsLeftHanded", 'b'}, {"leftHandedEnabledByDefault", 'b'},
            {"leftHanded", 'b'}, {"supportsMiddleEmulation", 'b'}, {"middleEmulationEnabledByDefault", 'b'},
            {"middleEmulation", 'b'}, {"supportsPointerAcceleration", 'b'},
            {"supportsPointerAccelerationProfileFlat", 'b'}, {"supportsPointerAccelerationProfileAdaptive", 'b'},
            {"defaultPointerAcceleration", 'd'}, {"defaultPointerAccelerationProfileFlat", 'b'},
            {"defaultPointerAccelerationProfileAdaptive", 'b'}, {"pointerAcceleration", 'd'},
            {"pointerAccelerationProfileFlat", 'b'}, {"pointerAccelerationProfileAdaptive", 'b'},
            {"supportsNaturalScroll", 'b'}, {"naturalScrollEnabledByDefault", 'b'}, {"naturalScroll", 'b'},
            {"scrollFactor", 'd'}, {"supportsScrollOnButtonDown", 'b'}, {"scrollOnButtonDownEnabledByDefault", 'b'},
            {"scrollOnButtonDown", 'b'}, {"scrollButtonLockEnabledByDefault", 'b'}, {"scrollButtonLock", 'b'},
            {"supportsDisableWhileTyping", 'b'}, {"supportsDisableEventsOnExternalMouse", 'b'},
            {"disableEventsOnExternalMouseEnabledByDefault", 'b'}, {"disableWhileTypingEnabledByDefault", 'b'},
            {"disableEventsOnExternalMouse", 'b'}, {"disableWhileTyping", 'b'}, {"tapFingerCount", 'i'},
            {"tapToClickEnabledByDefault", 'b'}, {"tapAndDragEnabledByDefault", 'b'},
            {"tapDragLockEnabledByDefault", 'b'}, {"tapToClick", 'b'}, {"tapAndDrag", 'b'}, {"tapDragLock", 'b'},
            {"lmrTapButtonMapEnabledByDefault", 'b'}, {"lmrTapButtonMap", 'b'}, {"supportsScrollTwoFinger", 'b'},
            {"supportsScrollEdge", 'b'}, {"scrollTwoFingerEnabledByDefault", 'b'}, {"scrollEdgeEnabledByDefault", 'b'},
            {"defaultScrollButton", 'u'}, {"scrollTwoFinger", 'b'}, {"scrollEdge", 'b'}, {"scrollButton", 'u'},
            {"supportsClickMethodAreas", 'b'}, {"supportsClickMethodClickfinger", 'b'},
            {"defaultClickMethodAreas", 'b'}, {"defaultClickMethodClickfinger", 'b'}, {"clickMethodAreas", 'b'},
            {"clickMethodClickfinger", 'b'}, {"pointer", 'b'}, {"touchpad", 'b'}, {"keyboard", 'b'}, {"touch", 'b'},
            {"vendor", 'u'}, {"product", 'u'},
        };
        sd_bus_message *all = get_all("event5");
        REQUIRE(all);
        for (size_t i = 0; i < sizeof(wanted) / sizeof(wanted[0]); i++) {
            char type = 0;
            const bool found = has_property(all, wanted[i].name, &type);
            if (!found || type != wanted[i].type) {
                fprintf(stderr, "property %s: found=%d type=%c\n", wanted[i].name, found, type ? type : '?');
            }
            CHECK(found && type == wanted[i].type);
        }
        sd_bus_message_unref(all);
        all = get_all("event3"); // keyboards answer too, as in KWin
        CHECK(all && has_property(all, "alphaNumericKeyboard", NULL));
        sd_bus_message_unref(all);
    }

    // Refused for a caller the compositor doesn't trust with display control: nothing changes, nothing is saved.
    {
        const int on = 1;
        allow = false;
        CHECK(!strcmp(set_property("event5", "tapToClick", 'b', &on), "org.freedesktop.DBus.Error.AccessDenied"));
        CHECK(!kwin_input_devices_settings(devices, &touchpad_fake)->tap_to_click);
        char value[64];
        CHECK(!rc_value(TOUCHPAD_GROUP, "TapToClick", value, sizeof(value)));
    }

    // Allowed: applied, then written as KWin writes it.
    allow = true;
    {
        char value[64];
        const int on = 1, off = 0;
        CHECK(!strcmp(set_property("event5", "tapToClick", 'b', &on), ""));
        CHECK(kwin_input_devices_settings(devices, &touchpad_fake)->tap_to_click);
        CHECK(rc_value(TOUCHPAD_GROUP, "TapToClick", value, sizeof(value)) && !strcmp(value, "true"));

        const double speed = 0.3;
        CHECK(!strcmp(set_property("event5", "pointerAcceleration", 'd', &speed), ""));
        CHECK(rc_value(TOUCHPAD_GROUP, "PointerAcceleration", value, sizeof(value)) && !strcmp(value, "0.300"));
        const double too_fast = 4.0; // clamped to 1, as KWin does
        CHECK(!strcmp(set_property("event5", "pointerAcceleration", 'd', &too_fast), ""));
        CHECK(kwin_input_devices_settings(devices, &touchpad_fake)->pointer_acceleration == 1.0);

        const double factor = 2.0;
        CHECK(!strcmp(set_property("event7", "scrollFactor", 'd', &factor), ""));
        CHECK(kwin_input_devices_scroll_factor(devices, &mouse_fake) == 2.0);
        CHECK(rc_value(MOUSE_GROUP, "ScrollFactor", value, sizeof(value)) && !strcmp(value, "2"));

        // Paired choices: "flat off" means adaptive; "areas on" means button areas.
        CHECK(!strcmp(set_property("event7", "pointerAccelerationProfileFlat", 'b', &off), ""));
        CHECK(kwin_input_devices_settings(devices, &mouse_fake)->accel_profile == KID_ACCEL_PROFILE_ADAPTIVE);
        CHECK(rc_value(MOUSE_GROUP, "PointerAccelerationProfile", value, sizeof(value)) && !strcmp(value, "2"));
        CHECK(!strcmp(set_property("event5", "clickMethodAreas", 'b', &on), ""));
        CHECK(rc_value(TOUCHPAD_GROUP, "ClickMethod", value, sizeof(value)) && !strcmp(value, "1"));

        // Scroll method: false only turns scrolling off when it is the current method.
        CHECK(!strcmp(set_property("event5", "scrollEdge", 'b', &off), ""));
        CHECK(kwin_input_devices_settings(devices, &touchpad_fake)->scroll_method == KID_SCROLL_2FG);
        CHECK(!strcmp(set_property("event5", "scrollTwoFinger", 'b', &off), ""));
        CHECK(kwin_input_devices_settings(devices, &touchpad_fake)->scroll_method == KID_SCROLL_NO_SCROLL);
        CHECK(rc_value(TOUCHPAD_GROUP, "ScrollMethod", value, sizeof(value)) && !strcmp(value, "0"));
        CHECK(!strcmp(set_property("event5", "scrollEdge", 'b', &on), ""));
        CHECK(kwin_input_devices_settings(devices, &touchpad_fake)->scroll_method == KID_SCROLL_EDGE);

        const uint32_t button = 275;
        CHECK(!strcmp(set_property("event7", "scrollButton", 'u', &button), ""));
        CHECK(rc_value(MOUSE_GROUP, "ScrollButton", value, sizeof(value)) && !strcmp(value, "275"));

        // A value the device refuses: the call succeeds, as in KWin, but nothing changes or is saved.
        touchpad_fake.refuse[KID_LEFT_HANDED] = true;
        CHECK(!strcmp(set_property("event5", "leftHanded", 'b', &on), ""));
        CHECK(!kwin_input_devices_settings(devices, &touchpad_fake)->left_handed);
        CHECK(!rc_value(TOUCHPAD_GROUP, "LeftHanded", value, sizeof(value)));
        touchpad_fake.refuse[KID_LEFT_HANDED] = false;

        // Something the device can't do at all: no call reaches it.
        const int before = mouse_fake.applied[KID_DISABLE_WHILE_TYPING];
        CHECK(!strcmp(set_property("event7", "disableWhileTyping", 'b', &on), ""));
        CHECK(mouse_fake.applied[KID_DISABLE_WHILE_TYPING] == before);

        // Read-only properties and devices this piece doesn't configure.
        CHECK(!strcmp(set_property("event3", "enabled", 'b', &off), "org.freedesktop.DBus.Error.NotSupported"));
        CHECK(strcmp(set_property("event5", "touchpad", 'b', &off), "") != 0);
    }

    // Toggle Touchpad: off, then on again, saved.
    {
        char value[64];
        kwin_input_devices_toggle_touchpads(devices);
        CHECK(!kwin_input_devices_settings(devices, &touchpad_fake)->enabled);
        CHECK(rc_value(TOUCHPAD_GROUP, "Enabled", value, sizeof(value)) && !strcmp(value, "false"));
        CHECK(kwin_input_devices_settings(devices, &mouse_fake)->enabled); // the mouse is untouched
        kwin_input_devices_toggle_touchpads(devices);
        CHECK(kwin_input_devices_settings(devices, &touchpad_fake)->enabled);
    }

    // KGlobalSettings.notifyChange(3, 0): kcminputrc is read again, as KWin does.
    {
        REQUIRE(kconfig_file_set_value(rc_path, MOUSE_GROUP, "NaturalScroll", "true"));
        CHECK(!kwin_input_devices_settings(devices, &mouse_fake)->natural_scroll);
        sd_bus_message *m = NULL;
        REQUIRE(sd_bus_message_new_signal(client, &m, "/KGlobalSettings", "org.kde.KGlobalSettings", "notifyChange") >= 0);
        REQUIRE(sd_bus_message_append(m, "ii", 3, 1) >= 0); // another kind of change: ignored
        REQUIRE(sd_bus_send(client, m, NULL) >= 0);
        sd_bus_message_unref(m);
        pump();
        CHECK(!kwin_input_devices_settings(devices, &mouse_fake)->natural_scroll);
        REQUIRE(sd_bus_message_new_signal(client, &m, "/KGlobalSettings", "org.kde.KGlobalSettings", "notifyChange") >= 0);
        REQUIRE(sd_bus_message_append(m, "ii", 3, 0) >= 0);
        REQUIRE(sd_bus_send(client, m, NULL) >= 0);
        sd_bus_message_unref(m);
        pump();
        CHECK(kwin_input_devices_settings(devices, &mouse_fake)->natural_scroll);
        CHECK(kwin_input_devices_scroll_factor(devices, &mouse_fake) == 2.0); // still what was saved
    }

    // Hot-plug: announced, then gone from the bus.
    {
        struct fake extra = {0};
        struct kid_device_info more = mouse_info();
        snprintf(more.sys_name, sizeof(more.sys_name), "event9");
        snprintf(more.name, sizeof(more.name), "Second Mouse");
        REQUIRE(kwin_input_devices_add(devices, &extra, &more, &backend));
        pump();
        CHECK(signals.added == 1 && !strcmp(signals.last, "event9"));
        kwin_input_devices_remove(devices, &extra);
        pump();
        CHECK(signals.removed == 1 && !strcmp(signals.last, "event9"));
        CHECK(get_all("event9") == NULL);
        char names[8][32];
        CHECK(list("ListPointers", names, 8) == 2);
    }

    kwin_input_devices_attach_bus(devices, NULL);
    CHECK(get_all("event5") == NULL);
    kwin_input_devices_destroy(devices);
    sd_bus_slot_unref(added_slot);
    sd_bus_slot_unref(removed_slot);
    sd_bus_flush_close_unref(client);
    sd_bus_flush_close_unref(server_bus);
    unlink(rc_path);
    rmdir(dir);
    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("kwin input devices: all checks passed");
    return 0;
}
