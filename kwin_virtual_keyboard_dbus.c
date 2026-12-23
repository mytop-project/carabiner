#include "kwin_virtual_keyboard_dbus.h"

#include <stdlib.h>
#include <string.h>

#if defined(MYTOP_HAVE_LOGIND)

#include <errno.h>
#include <systemd/sd-bus.h>

#define KEYBOARD_PATH "/VirtualKeyboard"
#define KEYBOARD_INTERFACE "org.kde.kwin.VirtualKeyboard"

struct kwin_virtual_keyboard_dbus {
    sd_bus *bus;
    sd_bus_slot *slot;
    struct kwin_virtual_keyboard_callbacks callbacks;
    struct kwin_virtual_keyboard_state sent;
};

static struct kwin_virtual_keyboard_state current(struct kwin_virtual_keyboard_dbus *keyboard) {
    struct kwin_virtual_keyboard_state state = {0};
    if (keyboard->callbacks.state) keyboard->callbacks.state(keyboard->callbacks.data, &state);
    return state;
}

static int get_bool(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)error;
    const struct kwin_virtual_keyboard_state state = current(userdata);
    int value = 0;
    if (!strcmp(property, "available")) value = state.available;
    else if (!strcmp(property, "active")) value = state.active;
    else if (!strcmp(property, "visible")) value = state.visible;
    else if (!strcmp(property, "activeClientSupportsTextInput")) value = state.client_supports_text_input;
    return sd_bus_message_append(reply, "b", value);
}

static int get_mode(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    return sd_bus_message_append(reply, "i", current(userdata).mode);
}

static int set_mode(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *value, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property;
    struct kwin_virtual_keyboard_dbus *keyboard = userdata;
    int mode = -1;
    int r = sd_bus_message_read(value, "i", &mode);
    if (r < 0) return r;
    if (mode < 0 || mode > 2) {
        return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "The keyboard mode is 0, 1 or 2");
    }
    if (keyboard->callbacks.set_mode) keyboard->callbacks.set_mode(keyboard->callbacks.data, mode);
    kwin_virtual_keyboard_dbus_changed(keyboard);
    return 0;
}

static int set_active(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *value, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    struct kwin_virtual_keyboard_dbus *keyboard = userdata;
    int active = 0;
    int r = sd_bus_message_read(value, "b", &active);
    if (r < 0) return r;
    if (keyboard->callbacks.set_active) keyboard->callbacks.set_active(keyboard->callbacks.data, active);
    kwin_virtual_keyboard_dbus_changed(keyboard);
    return 0;
}

static int method_will_show(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return sd_bus_reply_method_return(m, "b", (int)current(userdata).will_show_on_active);
}

static int method_force_activate(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    struct kwin_virtual_keyboard_dbus *keyboard = userdata;
    if (keyboard->callbacks.force_activate) keyboard->callbacks.force_activate(keyboard->callbacks.data);
    kwin_virtual_keyboard_dbus_changed(keyboard);
    return sd_bus_reply_method_return(m, NULL);
}

static const sd_bus_vtable keyboard_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("available", "b", get_bool, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_WRITABLE_PROPERTY("mode", "i", get_mode, set_mode, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_WRITABLE_PROPERTY("active", "b", get_bool, set_active, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("visible", "b", get_bool, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("activeClientSupportsTextInput", "b", get_bool, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_METHOD("willShowOnActive", "", "b", method_will_show, 0),
    SD_BUS_METHOD("forceActivate", "", "", method_force_activate, 0),
    SD_BUS_SIGNAL("modeChanged", "", 0),
    SD_BUS_SIGNAL("activeChanged", "", 0),
    SD_BUS_SIGNAL("visibleChanged", "", 0),
    SD_BUS_SIGNAL("availableChanged", "", 0),
    SD_BUS_SIGNAL("activeClientSupportsTextInputChanged", "", 0),
    SD_BUS_VTABLE_END,
};

struct kwin_virtual_keyboard_dbus *kwin_virtual_keyboard_dbus_create(void *sd_bus_handle,
        const struct kwin_virtual_keyboard_callbacks *callbacks) {
    if (!sd_bus_handle || !callbacks) return NULL;
    struct kwin_virtual_keyboard_dbus *keyboard = calloc(1, sizeof(*keyboard));
    if (!keyboard) return NULL;
    keyboard->bus = sd_bus_ref(sd_bus_handle);
    keyboard->callbacks = *callbacks;
    if (sd_bus_add_object_vtable(keyboard->bus, &keyboard->slot, KEYBOARD_PATH, KEYBOARD_INTERFACE,
            keyboard_vtable, keyboard) < 0) {
        kwin_virtual_keyboard_dbus_destroy(keyboard);
        return NULL;
    }
    keyboard->sent = current(keyboard);
    return keyboard;
}

void kwin_virtual_keyboard_dbus_destroy(struct kwin_virtual_keyboard_dbus *keyboard) {
    if (!keyboard) return;
    sd_bus_slot_unref(keyboard->slot);
    sd_bus_unref(keyboard->bus);
    free(keyboard);
}

static void announce(struct kwin_virtual_keyboard_dbus *keyboard, const char *property, const char *signal) {
    sd_bus_emit_properties_changed(keyboard->bus, KEYBOARD_PATH, KEYBOARD_INTERFACE, property, NULL);
    sd_bus_emit_signal(keyboard->bus, KEYBOARD_PATH, KEYBOARD_INTERFACE, signal, NULL);
}

void kwin_virtual_keyboard_dbus_changed(struct kwin_virtual_keyboard_dbus *keyboard) {
    if (!keyboard) return;
    const struct kwin_virtual_keyboard_state now = current(keyboard);
    const struct kwin_virtual_keyboard_state before = keyboard->sent;
    keyboard->sent = now;
    if (now.mode != before.mode) announce(keyboard, "mode", "modeChanged");
    if (now.active != before.active) announce(keyboard, "active", "activeChanged");
    if (now.visible != before.visible) announce(keyboard, "visible", "visibleChanged");
    if (now.available != before.available) announce(keyboard, "available", "availableChanged");
    if (now.client_supports_text_input != before.client_supports_text_input) {
        announce(keyboard, "activeClientSupportsTextInput", "activeClientSupportsTextInputChanged");
    }
}

#else

struct kwin_virtual_keyboard_dbus *kwin_virtual_keyboard_dbus_create(void *sd_bus_handle,
        const struct kwin_virtual_keyboard_callbacks *callbacks) {
    (void)sd_bus_handle; (void)callbacks;
    return NULL;
}
void kwin_virtual_keyboard_dbus_destroy(struct kwin_virtual_keyboard_dbus *keyboard) { (void)keyboard; }
void kwin_virtual_keyboard_dbus_changed(struct kwin_virtual_keyboard_dbus *keyboard) { (void)keyboard; }

#endif
