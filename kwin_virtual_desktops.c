#include "kwin_virtual_desktops.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(MYTOP_HAVE_LOGIND)

#include <systemd/sd-bus.h>
#include <wlr/util/log.h>

#define VD_PATH "/VirtualDesktopManager"
#define VD_INTERFACE "org.kde.KWin.VirtualDesktopManager"

struct kwin_virtual_desktops {
    struct virtual_desktops *desktops;
    struct kwin_virtual_desktops_host host;
    struct virtual_desktops_listener listener;
    sd_bus *bus;
    sd_bus_slot *object_slot, *reload_slot;
    bool (*write_allowed)(void *data, void *message);
    void *allowed_data;
    // What was last announced, so a change is announced once (KWin's m_lastDesktopId).
    char announced_current[VIRTUAL_DESKTOP_ID_SIZE];
    unsigned announced_rows;
};

static bool allowed(struct kwin_virtual_desktops *object, sd_bus_message *m, sd_bus_error *error, const char *what) {
    if (object->write_allowed && object->write_allowed(object->allowed_data, m)) return true;
    wlr_log(WLR_INFO, "Virtual desktops: %s refused for %s", what, sd_bus_message_get_sender(m) ? sd_bus_message_get_sender(m) : "an unknown sender");
    sd_bus_error_set(error, SD_BUS_ERROR_ACCESS_DENIED, "Only Lavender Settings may change virtual desktops");
    return false;
}

static int get_count(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    struct kwin_virtual_desktops *object = userdata;
    return sd_bus_message_append(reply, "u", virtual_desktops_count(object->desktops));
}

static int get_rows(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    struct kwin_virtual_desktops *object = userdata;
    return sd_bus_message_append(reply, "u", virtual_desktops_rows(object->desktops));
}

static int get_current(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    struct kwin_virtual_desktops *object = userdata;
    const char *id = virtual_desktops_id(object->desktops, virtual_desktops_current(object->desktops));
    return sd_bus_message_append(reply, "s", id ? id : "");
}

static int get_wrapping(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    struct kwin_virtual_desktops *object = userdata;
    return sd_bus_message_append(reply, "b", (int)virtual_desktops_wrapping(object->desktops));
}

static int append_desktop(sd_bus_message *m, struct virtual_desktops *desktops, unsigned position) {
    return sd_bus_message_append(m, "(uss)", position, virtual_desktops_id(desktops, position),
        virtual_desktops_name(desktops, position));
}

static int get_desktops(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    struct kwin_virtual_desktops *object = userdata;
    int r = sd_bus_message_open_container(reply, 'a', "(uss)");
    for (unsigned i = 0; r >= 0 && i < virtual_desktops_count(object->desktops); i++) {
        r = append_desktop(reply, object->desktops, i);
    }
    return r < 0 ? r : sd_bus_message_close_container(reply);
}

// KWin's setCurrent(id): an unknown id or the current one does nothing.
static int set_current(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *value, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property;
    struct kwin_virtual_desktops *object = userdata;
    const char *id = NULL;
    int r = sd_bus_message_read(value, "s", &id);
    if (r < 0) return r;
    if (!allowed(object, value, error, "switching desktops")) return -EACCES;
    const int position = virtual_desktops_find(object->desktops, id);
    if (position >= 0 && (unsigned)position != virtual_desktops_current(object->desktops) && object->host.activate) {
        object->host.activate(object->host.data, (unsigned)position);
    }
    return 0;
}

static int set_rows(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *value, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property;
    struct kwin_virtual_desktops *object = userdata;
    uint32_t rows = 0;
    int r = sd_bus_message_read(value, "u", &rows);
    if (r < 0) return r;
    if (!allowed(object, value, error, "changing rows")) return -EACCES;
    virtual_desktops_set_rows(object->desktops, rows);
    return 0;
}

static int set_wrapping(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *value, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property;
    struct kwin_virtual_desktops *object = userdata;
    int wraps = 0;
    int r = sd_bus_message_read(value, "b", &wraps);
    if (r < 0) return r;
    if (!allowed(object, value, error, "changing desktop wrapping")) return -EACCES;
    virtual_desktops_set_wrapping(object->desktops, wraps != 0);
    return 0;
}

static int method_create(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_virtual_desktops *object = userdata;
    uint32_t position = 0;
    const char *name = NULL;
    int r = sd_bus_message_read(m, "us", &position, &name);
    if (r < 0) return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "Expected a position and a name");
    if (!allowed(object, m, error, "adding a desktop")) return -EACCES;
    // KWin answers nothing either way; at the maximum the request does nothing.
    virtual_desktops_insert(object->desktops, position, name);
    return sd_bus_reply_method_return(m, "");
}

static int method_set_name(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_virtual_desktops *object = userdata;
    const char *id = NULL, *name = NULL;
    int r = sd_bus_message_read(m, "ss", &id, &name);
    if (r < 0) return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "Expected an id and a name");
    if (!allowed(object, m, error, "renaming a desktop")) return -EACCES;
    const int position = virtual_desktops_find(object->desktops, id);
    if (position >= 0) virtual_desktops_rename(object->desktops, (unsigned)position, name);
    return sd_bus_reply_method_return(m, "");
}

static int method_remove(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    struct kwin_virtual_desktops *object = userdata;
    const char *id = NULL;
    int r = sd_bus_message_read(m, "s", &id);
    if (r < 0) return sd_bus_error_set(error, SD_BUS_ERROR_INVALID_ARGS, "Expected an id");
    if (!allowed(object, m, error, "removing a desktop")) return -EACCES;
    const int position = virtual_desktops_find(object->desktops, id);
    if (position >= 0) virtual_desktops_remove(object->desktops, (unsigned)position);
    return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable vd_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("count", "u", get_count, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_WRITABLE_PROPERTY("current", "s", get_current, set_current, 0,
        SD_BUS_VTABLE_UNPRIVILEGED | SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_WRITABLE_PROPERTY("rows", "u", get_rows, set_rows, 0,
        SD_BUS_VTABLE_UNPRIVILEGED | SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_WRITABLE_PROPERTY("navigationWrappingAround", "b", get_wrapping, set_wrapping, 0,
        SD_BUS_VTABLE_UNPRIVILEGED | SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("desktops", "a(uss)", get_desktops, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_SIGNAL("countChanged", "u", 0),
    SD_BUS_SIGNAL("rowsChanged", "u", 0),
    SD_BUS_SIGNAL("currentChanged", "s", 0),
    SD_BUS_SIGNAL("navigationWrappingAroundChanged", "b", 0),
    SD_BUS_SIGNAL("desktopDataChanged", "s(uss)", 0),
    SD_BUS_SIGNAL("desktopCreated", "s(uss)", 0),
    SD_BUS_SIGNAL("desktopRemoved", "s", 0),
    SD_BUS_METHOD("createDesktop", "us", "", method_create, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("setDesktopName", "ss", "", method_set_name, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("removeDesktop", "s", "", method_remove, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END,
};

static void emit_data(struct kwin_virtual_desktops *object, const char *member, unsigned position) {
    const char *id = virtual_desktops_id(object->desktops, position);
    sd_bus_emit_signal(object->bus, VD_PATH, VD_INTERFACE, member, "s(uss)", id, position, id,
        virtual_desktops_name(object->desktops, position));
}

static void emit_count(struct kwin_virtual_desktops *object) {
    sd_bus_emit_signal(object->bus, VD_PATH, VD_INTERFACE, "countChanged", "u", virtual_desktops_count(object->desktops));
    sd_bus_emit_properties_changed(object->bus, VD_PATH, VD_INTERFACE, "count", "desktops", NULL);
}

static void on_created(void *data, unsigned position) {
    struct kwin_virtual_desktops *object = data;
    if (!object->bus) return;
    emit_data(object, "desktopCreated", position);
    // The desktops after it have a new position (KWin's x11DesktopNumberChanged).
    for (unsigned i = position + 1; i < virtual_desktops_count(object->desktops); i++) {
        emit_data(object, "desktopDataChanged", i);
    }
    emit_count(object);
}

static void on_removed(void *data, unsigned position, const char *id) {
    struct kwin_virtual_desktops *object = data;
    if (!object->bus) return;
    for (unsigned i = position; i < virtual_desktops_count(object->desktops); i++) {
        emit_data(object, "desktopDataChanged", i);
    }
    sd_bus_emit_signal(object->bus, VD_PATH, VD_INTERFACE, "desktopRemoved", "s", id);
    emit_count(object);
}

static void on_renamed(void *data, unsigned position) {
    struct kwin_virtual_desktops *object = data;
    if (!object->bus) return;
    emit_data(object, "desktopDataChanged", position);
    sd_bus_emit_properties_changed(object->bus, VD_PATH, VD_INTERFACE, "desktops", NULL);
}

static void on_rows(void *data) {
    struct kwin_virtual_desktops *object = data;
    const unsigned rows = virtual_desktops_rows(object->desktops);
    if (!object->bus || rows == object->announced_rows) return;
    object->announced_rows = rows;
    sd_bus_emit_signal(object->bus, VD_PATH, VD_INTERFACE, "rowsChanged", "u", rows);
    sd_bus_emit_properties_changed(object->bus, VD_PATH, VD_INTERFACE, "rows", NULL);
}

static void on_current(void *data) {
    struct kwin_virtual_desktops *object = data;
    const char *id = virtual_desktops_id(object->desktops, virtual_desktops_current(object->desktops));
    if (!object->bus || !id || !strcmp(id, object->announced_current)) return;
    snprintf(object->announced_current, sizeof(object->announced_current), "%s", id);
    sd_bus_emit_signal(object->bus, VD_PATH, VD_INTERFACE, "currentChanged", "s", id);
    sd_bus_emit_properties_changed(object->bus, VD_PATH, VD_INTERFACE, "current", NULL);
}

static void on_wrapping(void *data) {
    struct kwin_virtual_desktops *object = data;
    if (!object->bus) return;
    sd_bus_emit_signal(object->bus, VD_PATH, VD_INTERFACE, "navigationWrappingAroundChanged", "b",
        (int)virtual_desktops_wrapping(object->desktops));
    sd_bus_emit_properties_changed(object->bus, VD_PATH, VD_INTERFACE, "navigationWrappingAround", NULL);
}

static int reload_config(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)m;
    (void)error;
    struct kwin_virtual_desktops *object = userdata;
    virtual_desktops_reload_settings(object->desktops);
    return 0;
}

struct kwin_virtual_desktops *kwin_virtual_desktops_create(struct virtual_desktops *desktops,
        const struct kwin_virtual_desktops_host *host) {
    if (!desktops) return NULL;
    struct kwin_virtual_desktops *object = calloc(1, sizeof(*object));
    if (!object) return NULL;
    object->desktops = desktops;
    if (host) object->host = *host;
    object->listener = (struct virtual_desktops_listener){
        .data = object,
        .created = on_created,
        .removed = on_removed,
        .renamed = on_renamed,
        .rows_changed = on_rows,
        .current_changed = on_current,
        .wrapping_changed = on_wrapping,
    };
    if (!virtual_desktops_add_listener(desktops, &object->listener)) {
        free(object);
        return NULL;
    }
    return object;
}

void kwin_virtual_desktops_detach(struct kwin_virtual_desktops *object) {
    if (!object || !object->bus) return;
    object->object_slot = sd_bus_slot_unref(object->object_slot);
    object->reload_slot = sd_bus_slot_unref(object->reload_slot);
    object->bus = sd_bus_unref(object->bus);
}

void kwin_virtual_desktops_destroy(struct kwin_virtual_desktops *object) {
    if (!object) return;
    kwin_virtual_desktops_detach(object);
    virtual_desktops_remove_listener(object->desktops, &object->listener);
    free(object);
}

int kwin_virtual_desktops_attach(struct kwin_virtual_desktops *object, void *sd_bus_handle,
        bool (*write_allowed)(void *data, void *message), void *allowed_data) {
    if (!object) return 0;  // no desktops in this session: nothing to serve
    if (!sd_bus_handle) return -EINVAL;
    kwin_virtual_desktops_detach(object);
    object->bus = sd_bus_ref(sd_bus_handle);
    object->write_allowed = write_allowed;
    object->allowed_data = allowed_data;
    const char *id = virtual_desktops_id(object->desktops, virtual_desktops_current(object->desktops));
    snprintf(object->announced_current, sizeof(object->announced_current), "%s", id ? id : "");
    object->announced_rows = virtual_desktops_rows(object->desktops);
    int r = sd_bus_add_object_vtable(object->bus, &object->object_slot, VD_PATH, VD_INTERFACE, vd_vtable, object);
    if (r >= 0) {
        r = sd_bus_match_signal(object->bus, &object->reload_slot, NULL, "/KWin", "org.kde.KWin", "reloadConfig",
            reload_config, object);
    }
    if (r < 0) kwin_virtual_desktops_detach(object);
    return r;
}

#else // !MYTOP_HAVE_LOGIND

struct kwin_virtual_desktops {
    int unused;
};

struct kwin_virtual_desktops *kwin_virtual_desktops_create(struct virtual_desktops *desktops,
        const struct kwin_virtual_desktops_host *host) {
    (void)desktops;
    (void)host;
    return NULL;
}

void kwin_virtual_desktops_destroy(struct kwin_virtual_desktops *object) {
    (void)object;
}

int kwin_virtual_desktops_attach(struct kwin_virtual_desktops *object, void *sd_bus_handle,
        bool (*write_allowed)(void *data, void *message), void *allowed_data) {
    (void)object;
    (void)sd_bus_handle;
    (void)write_allowed;
    (void)allowed_data;
    return 0;
}

void kwin_virtual_desktops_detach(struct kwin_virtual_desktops *object) {
    (void)object;
}

#endif
