#include "kwin_compositor_dbus.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

const char *kwin_compositor_type_for_renderer(const char *renderer) {
    if (renderer && strcmp(renderer, "pixman") == 0) return "qpainter";
    return "gles";
}

#if defined(MYTOP_HAVE_LOGIND)

#include <errno.h>
#include <systemd/sd-bus.h>

#define COMPOSITOR_PATH "/Compositor"
#define COMPOSITOR_INTERFACE "org.kde.kwin.Compositing"

struct kwin_compositor_dbus {
    sd_bus *bus;
    sd_bus_slot *slot;
    const char *type;
    bool egl;
};

static int property_bool(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)userdata; (void)error;
    // active, compositingPossible, platformRequiresCompositing: true. openGLIsBroken: false.
    const int value = strcmp(property, "openGLIsBroken") != 0;
    return sd_bus_message_append(reply, "b", value);
}

static int property_reason(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)userdata; (void)error;
    return sd_bus_message_append(reply, "s", "");
}

static int property_type(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    const struct kwin_compositor_dbus *compositor = userdata;
    return sd_bus_message_append(reply, "s", compositor->type);
}

static int property_interfaces(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    const struct kwin_compositor_dbus *compositor = userdata;
    if (compositor->egl) return sd_bus_message_append(reply, "as", 1, "egl");
    return sd_bus_message_append(reply, "as", 0);
}

static int method_reinitialize(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    // KWin restarts its compositing here. The Wayland compositor has nothing to restart.
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static const sd_bus_vtable compositor_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("active", "b", property_bool, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("compositingPossible", "b", property_bool, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("compositingNotPossibleReason", "s", property_reason, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("openGLIsBroken", "b", property_bool, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("compositingType", "s", property_type, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("supportedOpenGLPlatformInterfaces", "as", property_interfaces, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("platformRequiresCompositing", "b", property_bool, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_SIGNAL("compositingToggled", "b", 0),
    SD_BUS_METHOD("reinitialize", "", "", method_reinitialize, 0),
    SD_BUS_VTABLE_END,
};

struct kwin_compositor_dbus *kwin_compositor_dbus_create(void *sd_bus_handle, const char *renderer) {
    if (!sd_bus_handle) return NULL;
    struct kwin_compositor_dbus *compositor = calloc(1, sizeof(*compositor));
    if (!compositor) return NULL;
    compositor->bus = sd_bus_ref(sd_bus_handle);
    compositor->type = kwin_compositor_type_for_renderer(renderer);
    compositor->egl = strcmp(compositor->type, "gles") == 0 && !(renderer && strcmp(renderer, "vulkan") == 0);
    if (sd_bus_add_object_vtable(compositor->bus, &compositor->slot, COMPOSITOR_PATH, COMPOSITOR_INTERFACE,
            compositor_vtable, compositor) < 0) {
        kwin_compositor_dbus_destroy(compositor);
        return NULL;
    }
    return compositor;
}

void kwin_compositor_dbus_destroy(struct kwin_compositor_dbus *compositor) {
    if (!compositor) return;
    sd_bus_slot_unref(compositor->slot);
    sd_bus_unref(compositor->bus);
    free(compositor);
}

#else // !MYTOP_HAVE_LOGIND

struct kwin_compositor_dbus *kwin_compositor_dbus_create(void *sd_bus_handle, const char *renderer) {
    (void)sd_bus_handle;
    (void)renderer;
    return NULL;
}

void kwin_compositor_dbus_destroy(struct kwin_compositor_dbus *compositor) {
    (void)compositor;
}

#endif
