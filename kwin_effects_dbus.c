#include "kwin_effects_dbus.h"

#include <stdlib.h>
#include <string.h>

static struct kwin_effects_provider current_provider;
static bool have_provider;

void kwin_effects_dbus_set_provider(const struct kwin_effects_provider *provider) {
    if (provider) {
        current_provider = *provider;
        have_provider = true;
    } else {
        memset(&current_provider, 0, sizeof(current_provider));
        have_provider = false;
    }
    kwin_effects_dbus_changed();
}

#if defined(MYTOP_HAVE_LOGIND)

#include <errno.h>
#include <systemd/sd-bus.h>

#define EFFECTS_PATH "/Effects"
#define EFFECTS_INTERFACE "org.kde.kwin.Effects"
#define MAX_EFFECTS 256
#define MAX_NAME 128

struct kwin_effects_dbus {
    sd_bus *bus;
    sd_bus_slot *slot;
};

// The one instance, so the provider can announce changes without holding it.
static struct kwin_effects_dbus *instance;

static size_t list_effects(const char **names, size_t max) {
    if (!have_provider || !current_provider.list) return 0;
    const size_t total = current_provider.list(current_provider.data, names, max);
    return total < max ? total : max;
}

static bool effect_known(const char *name) {
    const char *names[MAX_EFFECTS];
    const size_t count = list_effects(names, MAX_EFFECTS);
    for (size_t i = 0; i < count; i++) {
        if (names[i] && strcmp(names[i], name) == 0) return true;
    }
    return false;
}

static bool effect_loaded(const char *name) {
    return have_provider && current_provider.is_loaded && effect_known(name)
        && current_provider.is_loaded(current_provider.data, name);
}

static bool effect_active(const char *name) {
    if (!effect_loaded(name)) return false;
    return !current_provider.is_active || current_provider.is_active(current_provider.data, name);
}

// Effect names are short, printable and have no path separators; anything else is refused before the provider.
static bool plausible_name(const char *name) {
    if (!name || !*name || strlen(name) >= MAX_NAME) return false;
    for (const char *p = name; *p; p++) {
        const unsigned char c = (unsigned char)*p;
        if (c <= ' ' || c == '/' || c == 0x7f) return false;
    }
    return true;
}

enum which { ALL, LOADED, ACTIVE };

static int append_names(sd_bus_message *reply, enum which which) {
    const char *names[MAX_EFFECTS];
    const size_t count = list_effects(names, MAX_EFFECTS);
    int r = sd_bus_message_open_container(reply, 'a', "s");
    for (size_t i = 0; r >= 0 && i < count; i++) {
        if (!names[i] || !plausible_name(names[i])) continue;
        const bool include = which == ALL || (which == LOADED ? effect_loaded(names[i]) : effect_active(names[i]));
        if (include) r = sd_bus_message_append(reply, "s", names[i]);
    }
    return r < 0 ? r : sd_bus_message_close_container(reply);
}

static int property_list(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)userdata; (void)error;
    if (strcmp(property, "activeEffects") == 0) return append_names(reply, ACTIVE);
    if (strcmp(property, "loadedEffects") == 0) return append_names(reply, LOADED);
    return append_names(reply, ALL);
}

// False when the error reply has been sent.
static bool read_name(sd_bus_message *m, const char **name) {
    if (sd_bus_message_read(m, "s", name) < 0) {
        sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected an effect name");
        return false;
    }
    return true;
}

static int method_load(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    const char *name = NULL;
    if (!read_name(m, &name)) return 1;
    bool loaded = false;
    if (plausible_name(name) && effect_known(name)) {
        loaded = effect_loaded(name) || (current_provider.load && current_provider.load(current_provider.data, name));
    }
    return sd_bus_reply_method_return(m, "b", (int)loaded) < 0 ? -EIO : 1;
}

static int method_unload(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    const char *name = NULL;
    if (!read_name(m, &name)) return 1;
    if (plausible_name(name) && effect_loaded(name) && current_provider.unload) {
        current_provider.unload(current_provider.data, name);
    }
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static int method_toggle(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    const char *name = NULL;
    if (!read_name(m, &name)) return 1;
    if (plausible_name(name) && effect_known(name)) {
        if (effect_loaded(name)) {
            if (current_provider.unload) current_provider.unload(current_provider.data, name);
        } else if (current_provider.load) {
            current_provider.load(current_provider.data, name);
        }
    }
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static int method_reconfigure(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    const char *name = NULL;
    if (!read_name(m, &name)) return 1;
    if (plausible_name(name) && effect_loaded(name) && current_provider.reconfigure) {
        current_provider.reconfigure(current_provider.data, name);
    }
    return sd_bus_reply_method_return(m, NULL) < 0 ? -EIO : 1;
}

static int method_is_loaded(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    const char *name = NULL;
    if (!read_name(m, &name)) return 1;
    return sd_bus_reply_method_return(m, "b", (int)(plausible_name(name) && effect_loaded(name))) < 0 ? -EIO : 1;
}

static int method_is_supported(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    const char *name = NULL;
    if (!read_name(m, &name)) return 1;
    return sd_bus_reply_method_return(m, "b", (int)(plausible_name(name) && effect_known(name))) < 0 ? -EIO : 1;
}

static int method_are_supported(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    char **names = NULL;
    if (sd_bus_message_read_strv(m, &names) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected a list of effect names");
    }
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0) r = sd_bus_message_open_container(reply, 'a', "b");
    for (size_t i = 0; r >= 0 && names && names[i]; i++) {
        r = sd_bus_message_append(reply, "b", (int)(plausible_name(names[i]) && effect_known(names[i])));
    }
    if (r >= 0) r = sd_bus_message_close_container(reply);
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    for (size_t i = 0; names && names[i]; i++) free(names[i]);
    free(names);
    return r < 0 ? r : 1;
}

static const char *support_text(const char *name) {
    if (!plausible_name(name) || !effect_known(name) || !current_provider.support_information) return "";
    const char *text = current_provider.support_information(current_provider.data, name);
    return text ? text : "";
}

static int method_support_information(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    const char *name = NULL;
    if (!read_name(m, &name)) return 1;
    return sd_bus_reply_method_return(m, "s", support_text(name)) < 0 ? -EIO : 1;
}

static int method_debug(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)userdata; (void)error;
    const char *name = NULL, *parameter = NULL;
    if (sd_bus_message_read(m, "ss", &name, &parameter) < 0) {
        return sd_bus_reply_method_errorf(m, SD_BUS_ERROR_INVALID_ARGS, "Expected an effect name and a parameter");
    }
    // KWin answers debug() only for effects that implement it; Lavender's effects have no debug output yet.
    return sd_bus_reply_method_return(m, "s", "") < 0 ? -EIO : 1;
}

static const sd_bus_vtable effects_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("activeEffects", "as", property_list, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("loadedEffects", "as", property_list, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("listOfEffects", "as", property_list, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_METHOD("reconfigureEffect", "s", "", method_reconfigure, 0),
    SD_BUS_METHOD("loadEffect", "s", "b", method_load, 0),
    SD_BUS_METHOD("toggleEffect", "s", "", method_toggle, 0),
    SD_BUS_METHOD("unloadEffect", "s", "", method_unload, 0),
    SD_BUS_METHOD("isEffectLoaded", "s", "b", method_is_loaded, 0),
    SD_BUS_METHOD("isEffectSupported", "s", "b", method_is_supported, 0),
    SD_BUS_METHOD("areEffectsSupported", "as", "ab", method_are_supported, 0),
    SD_BUS_METHOD("supportInformation", "s", "s", method_support_information, 0),
    SD_BUS_METHOD("debug", "ss", "s", method_debug, 0),
    SD_BUS_VTABLE_END,
};

struct kwin_effects_dbus *kwin_effects_dbus_create(void *sd_bus_handle) {
    if (!sd_bus_handle) return NULL;
    struct kwin_effects_dbus *effects = calloc(1, sizeof(*effects));
    if (!effects) return NULL;
    effects->bus = sd_bus_ref(sd_bus_handle);
    if (sd_bus_add_object_vtable(effects->bus, &effects->slot, EFFECTS_PATH, EFFECTS_INTERFACE, effects_vtable,
            effects) < 0) {
        kwin_effects_dbus_destroy(effects);
        return NULL;
    }
    instance = effects;
    return effects;
}

void kwin_effects_dbus_destroy(struct kwin_effects_dbus *effects) {
    if (!effects) return;
    if (instance == effects) instance = NULL;
    sd_bus_slot_unref(effects->slot);
    sd_bus_unref(effects->bus);
    free(effects);
}

void kwin_effects_dbus_changed(void) {
    if (!instance) return;
    sd_bus_emit_properties_changed(instance->bus, EFFECTS_PATH, EFFECTS_INTERFACE, "activeEffects", "loadedEffects",
        "listOfEffects", NULL);
}

#else // !MYTOP_HAVE_LOGIND

struct kwin_effects_dbus *kwin_effects_dbus_create(void *sd_bus_handle) {
    (void)sd_bus_handle;
    return NULL;
}

void kwin_effects_dbus_destroy(struct kwin_effects_dbus *effects) {
    (void)effects;
}

void kwin_effects_dbus_changed(void) {
}

#endif
