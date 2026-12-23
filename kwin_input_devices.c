#include "kwin_input_devices.h"

#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wlr/util/log.h>

#include "kconfig_file.h"

#ifdef MYTOP_HAVE_LOGIND
#include <systemd/sd-bus.h>
#include "caller_identity.h"
#endif

#ifdef MYTOP_HAVE_LIBINPUT
#include <libinput.h>
#include <linux/input-event-codes.h>
#include <wlr/backend/libinput.h>
#include <wlr/types/wlr_input_device.h>
#endif

#define MANAGER_PATH "/org/kde/KWin/InputDevice"
#define MANAGER_INTERFACE "org.kde.KWin.InputDeviceManager"
#define DEVICE_INTERFACE "org.kde.KWin.InputDevice"

// The kcminputrc keys and value formats of KWin's device.cpp (s_configData, Device::writeEntry).
// 'b' bool, 'a' pointer speed stored as "%.3f", 'd' other real, 'u' unsigned.
static const struct {
    const char *name;
    char type;
    size_t offset;
} keys[KID_KEY_COUNT] = {
    [KID_ENABLED] = {"Enabled", 'b', offsetof(struct kid_settings, enabled)},
    [KID_DISABLE_ON_EXTERNAL_MOUSE] = {"DisableEventsOnExternalMouse", 'b',
        offsetof(struct kid_settings, disable_on_external_mouse)},
    [KID_LEFT_HANDED] = {"LeftHanded", 'b', offsetof(struct kid_settings, left_handed)},
    [KID_DISABLE_WHILE_TYPING] = {"DisableWhileTyping", 'b', offsetof(struct kid_settings, disable_while_typing)},
    [KID_POINTER_ACCELERATION] = {"PointerAcceleration", 'a', offsetof(struct kid_settings, pointer_acceleration)},
    [KID_POINTER_ACCELERATION_PROFILE] = {"PointerAccelerationProfile", 'u', offsetof(struct kid_settings, accel_profile)},
    [KID_TAP_TO_CLICK] = {"TapToClick", 'b', offsetof(struct kid_settings, tap_to_click)},
    [KID_TAP_AND_DRAG] = {"TapAndDrag", 'b', offsetof(struct kid_settings, tap_and_drag)},
    [KID_TAP_DRAG_LOCK] = {"TapDragLock", 'b', offsetof(struct kid_settings, tap_drag_lock)},
    [KID_MIDDLE_EMULATION] = {"MiddleButtonEmulation", 'b', offsetof(struct kid_settings, middle_emulation)},
    [KID_LMR_TAP_BUTTON_MAP] = {"LmrTapButtonMap", 'b', offsetof(struct kid_settings, lmr_tap_button_map)},
    [KID_NATURAL_SCROLL] = {"NaturalScroll", 'b', offsetof(struct kid_settings, natural_scroll)},
    [KID_SCROLL_METHOD] = {"ScrollMethod", 'u', offsetof(struct kid_settings, scroll_method)},
    [KID_SCROLL_BUTTON] = {"ScrollButton", 'u', offsetof(struct kid_settings, scroll_button)},
    [KID_SCROLL_BUTTON_LOCK] = {"ScrollButtonLock", 'b', offsetof(struct kid_settings, scroll_button_lock)},
    [KID_CLICK_METHOD] = {"ClickMethod", 'u', offsetof(struct kid_settings, click_method)},
    [KID_SCROLL_FACTOR] = {"ScrollFactor", 'd', offsetof(struct kid_settings, scroll_factor)},
};

#define FIELD(settings, type, key) ((type *)((const char *)(settings) + keys[key].offset))

struct device {
    struct kwin_input_devices *owner;
    void *handle;
    struct kid_device_info info;
    struct kid_backend backend;
    struct kid_settings defaults, current;
    char group[400]; // "Libinput][<vendor>][<product>][<name>", empty when the name can't be a group name
    char path[128];
#ifdef MYTOP_HAVE_LOGIND
    sd_bus_slot *slot;
#endif
};

struct kwin_input_devices {
    struct kwin_input_devices_callbacks callbacks;
    struct input_config legacy;
    char kcminputrc[PATH_MAX];
    struct device **devices;
    size_t count;
#ifdef MYTOP_HAVE_LOGIND
    sd_bus *bus;
    sd_bus_slot *manager_slot, *notify_slot;
#endif
};

static bool is_pointer_class(const struct device *device) {
    return device->info.pointer;
}

// --- kcminputrc ---------------------------------------------------------------------------------------------------

static char *read_text(const char *path) {
    if (!path || !*path) return NULL;
    FILE *file = fopen(path, "r");
    if (!file) return NULL;
    char *text = NULL;
    size_t used = 0, size = 0;
    char chunk[4096];
    size_t got;
    while ((got = fread(chunk, 1, sizeof(chunk), file)) > 0) {
        if (used + got + 1 > 256 * 1024) {
            wlr_log(WLR_ERROR, "%s is larger than 256 KiB; input settings in it are ignored", path);
            free(text);
            fclose(file);
            return NULL;
        }
        if (used + got + 1 > size) {
            size = (used + got + 1) * 2;
            char *grown = realloc(text, size);
            if (!grown) {
                free(text);
                fclose(file);
                return NULL;
            }
            text = grown;
        }
        memcpy(text + used, chunk, got);
        used += got;
    }
    fclose(file);
    if (text) text[used] = '\0';
    return text;
}

static bool parse_bool(const char *value, bool *out) {
    if (!strcmp(value, "true") || !strcmp(value, "1") || !strcmp(value, "on") || !strcmp(value, "yes")) {
        *out = true;
    } else if (!strcmp(value, "false") || !strcmp(value, "0") || !strcmp(value, "off") || !strcmp(value, "no")) {
        *out = false;
    } else {
        return false;
    }
    return true;
}

static bool parse_double(const char *value, double *out) {
    char *end;
    const double parsed = strtod(value, &end);
    if (end == value || *end || !isfinite(parsed)) return false;
    *out = parsed;
    return true;
}

static bool parse_uint(const char *value, uint32_t *out) {
    char *end;
    const unsigned long parsed = strtoul(value, &end, 10);
    if (end == value || *end || value[0] == '-' || parsed > UINT32_MAX) return false;
    *out = (uint32_t)parsed;
    return true;
}

// Reads every key KWin stores from one group into `settings`; missing or malformed keys leave it as it was.
static void read_group(const char *text, const char *group, struct kid_settings *settings) {
    if (!text || !group[0]) return;
    for (int key = 0; key < KID_KEY_COUNT; key++) {
        char value[64];
        if (!kconfig_text_value(text, group, keys[key].name, value, sizeof(value))) continue;
        bool ok;
        switch (keys[key].type) {
        case 'b':
            ok = parse_bool(value, FIELD(settings, bool, key));
            break;
        case 'a':
        case 'd':
            ok = parse_double(value, FIELD(settings, double, key));
            break;
        default:
            ok = parse_uint(value, FIELD(settings, uint32_t, key));
            break;
        }
        if (!ok) wlr_log(WLR_ERROR, "kcminputrc [%s] %s=%s is not a valid value", group, keys[key].name, value);
    }
}

static void format_value(const struct kid_settings *settings, enum kid_key key, char *out, size_t size) {
    switch (keys[key].type) {
    case 'b':
        snprintf(out, size, "%s", *FIELD(settings, const bool, key) ? "true" : "false");
        break;
    case 'a':
        snprintf(out, size, "%.3f", *FIELD(settings, const double, key));
        break;
    case 'd':
        snprintf(out, size, "%.17g", *FIELD(settings, const double, key));
        break;
    default:
        snprintf(out, size, "%u", *FIELD(settings, const uint32_t, key));
        break;
    }
}

static void save_value(const struct device *device, enum kid_key key) {
    if (!device->group[0] || !device->owner->kcminputrc[0]) return;
    char value[64];
    format_value(&device->current, key, value, sizeof(value));
    if (!kconfig_file_set_value(device->owner->kcminputrc, device->group, keys[key].name, value)) {
        wlr_log(WLR_ERROR, "Could not save %s for %s in %s", keys[key].name, device->info.name,
            device->owner->kcminputrc);
    }
}

// --- applying a setting, as KWin's Device setters do ------------------------------------------------------------

static bool key_supported(const struct device *device, enum kid_key key, const struct kid_settings *want) {
    const struct kid_device_info *info = &device->info;
    switch (key) {
    case KID_ENABLED: return info->supports_disable_events;
    case KID_DISABLE_ON_EXTERNAL_MOUSE: return info->supports_disable_on_external_mouse;
    case KID_LEFT_HANDED: return info->supports_left_handed;
    case KID_DISABLE_WHILE_TYPING: return info->supports_disable_while_typing;
    case KID_POINTER_ACCELERATION: return info->supports_pointer_acceleration;
    case KID_POINTER_ACCELERATION_PROFILE: return want->accel_profile && (info->accel_profiles & want->accel_profile);
    case KID_TAP_TO_CLICK:
    case KID_TAP_AND_DRAG:
    case KID_TAP_DRAG_LOCK: return info->tap_finger_count > 0;
    case KID_MIDDLE_EMULATION: return info->supports_middle_emulation;
    case KID_LMR_TAP_BUTTON_MAP: return info->tap_finger_count > 1;
    case KID_NATURAL_SCROLL: return info->supports_natural_scroll;
    case KID_SCROLL_METHOD:
        return info->scroll_methods
            && (want->scroll_method == KID_SCROLL_NO_SCROLL || (info->scroll_methods & want->scroll_method));
    case KID_SCROLL_BUTTON:
    case KID_SCROLL_BUTTON_LOCK: return info->scroll_methods & KID_SCROLL_ON_BUTTON_DOWN;
    case KID_CLICK_METHOD: return want->click_method && (info->click_methods & want->click_method);
    case KID_SCROLL_FACTOR: return want->scroll_factor > 0 && want->scroll_factor <= 100;
    case KID_KEY_COUNT: break;
    }
    return false;
}

static bool same_value(const struct kid_settings *a, const struct kid_settings *b, enum kid_key key) {
    switch (keys[key].type) {
    case 'b': return *FIELD(a, const bool, key) == *FIELD(b, const bool, key);
    case 'a':
    case 'd': return *FIELD(a, const double, key) == *FIELD(b, const double, key);
    default: return *FIELD(a, const uint32_t, key) == *FIELD(b, const uint32_t, key);
    }
}

// Sets one value: checks the device supports it, hands it to the device, and on success keeps it and, when it
// changed and `save` is set, writes kcminputrc. Returns true when the device took it.
static bool device_set(struct device *device, enum kid_key key, const struct kid_settings *want, bool save) {
    if (!is_pointer_class(device) || !key_supported(device, key, want)) return false;
    struct kid_settings next = device->current;
    switch (keys[key].type) {
    case 'b': *FIELD(&next, bool, key) = *FIELD(want, const bool, key); break;
    case 'a':
    case 'd': *FIELD(&next, double, key) = *FIELD(want, const double, key); break;
    default: *FIELD(&next, uint32_t, key) = *FIELD(want, const uint32_t, key); break;
    }
    if (key == KID_POINTER_ACCELERATION) {
        next.pointer_acceleration = fmin(1.0, fmax(-1.0, next.pointer_acceleration));
    }
    // KWin: turning "off with an external mouse" on or off while the device is disabled only records it.
    const bool record_only = key == KID_DISABLE_ON_EXTERNAL_MOUSE && !device->current.enabled;
    if (key != KID_SCROLL_FACTOR && !record_only
            && !(device->backend.apply && device->backend.apply(device->handle, key, &next))) {
        return false;
    }
    const bool changed = !same_value(&device->current, &next, key);
    device->current = next;
    if (changed && save) save_value(device, key);
    return true;
}

static void set_from(struct device *device, const struct kid_settings *want, bool save) {
    for (int key = 0; key < KID_KEY_COUNT; key++) {
        device_set(device, (enum kid_key)key, want, save);
    }
}

static void legacy_layer(const struct input_class_settings *legacy, struct kid_settings *s) {
    // The old file's tap-on is also its built-in default, and KWin's; only an explicit "off" says something.
    if (legacy->tap == INPUT_OFF) s->tap_to_click = false;
    if (legacy->natural_scroll != INPUT_UNSET) s->natural_scroll = legacy->natural_scroll == INPUT_ON;
    if (legacy->disable_while_typing != INPUT_UNSET) s->disable_while_typing = legacy->disable_while_typing == INPUT_ON;
    if (legacy->left_handed != INPUT_UNSET) s->left_handed = legacy->left_handed == INPUT_ON;
    if (legacy->middle_emulation != INPUT_UNSET) s->middle_emulation = legacy->middle_emulation == INPUT_ON;
    if (legacy->disable_with_mouse != INPUT_UNSET) s->disable_on_external_mouse = legacy->disable_with_mouse == INPUT_ON;
    if (legacy->has_accel) s->pointer_acceleration = legacy->accel;
    if (legacy->accel_profile == INPUT_ACCEL_FLAT) s->accel_profile = KID_ACCEL_PROFILE_FLAT;
    if (legacy->accel_profile == INPUT_ACCEL_ADAPTIVE) s->accel_profile = KID_ACCEL_PROFILE_ADAPTIVE;
    switch (legacy->scroll_method) {
    case INPUT_SCROLL_NONE: s->scroll_method = KID_SCROLL_NO_SCROLL; break;
    case INPUT_SCROLL_TWO_FINGER: s->scroll_method = KID_SCROLL_2FG; break;
    case INPUT_SCROLL_EDGE: s->scroll_method = KID_SCROLL_EDGE; break;
    case INPUT_SCROLL_BUTTON: s->scroll_method = KID_SCROLL_ON_BUTTON_DOWN; break;
    case INPUT_SCROLL_UNSET: break;
    }
    if (legacy->click_method == INPUT_CLICK_AREAS) s->click_method = KID_CLICK_BUTTON_AREAS;
    if (legacy->click_method == INPUT_CLICK_FINGERS) s->click_method = KID_CLICK_CLICKFINGER;
}

// Connection::applyDeviceConfig and Device::loadConfiguration: KWin's defaults, then
// [Libinput][Defaults][<class>], then (Lavender only) the old Mytop file, then the device's own group.
static void load_device(struct kwin_input_devices *devices, struct device *device, const char *text) {
    struct kid_settings defaults = device->info.defaults;
    defaults.tap_to_click = true; // KWin's m_tapToClickEnabledByDefault
    defaults.tap_and_drag = true; // KWin's m_tapAndDragEnabledByDefault
    defaults.scroll_factor = 1.0;
    const char *class_group = device->info.alphanumeric_keyboard ? "Libinput][Defaults][Keyboard"
        : device->info.touchpad ? "Libinput][Defaults][Touchpad"
        : device->info.pointer ? "Libinput][Defaults][Pointer" : "";
    read_group(text, class_group, &defaults);
    device->defaults = defaults;

    struct kid_settings want = defaults;
    if (device->info.pointer) {
        legacy_layer(device->info.touchpad ? &devices->legacy.touchpad : &devices->legacy.pointer, &want);
    }
    read_group(text, device->group, &want);
    set_from(device, &want, false);
}

// --- the device list ----------------------------------------------------------------------------------------------

static struct device *find_device(const struct kwin_input_devices *devices, const void *handle) {
    for (size_t i = 0; i < devices->count; i++) {
        if (devices->devices[i]->handle == handle) return devices->devices[i];
    }
    return NULL;
}

static bool valid_sys_name(const char *name) {
    if (!*name) return false;
    for (const char *c = name; *c; c++) {
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_')) {
            return false;
        }
    }
    return true;
}

#ifdef MYTOP_HAVE_LOGIND
static void publish(struct kwin_input_devices *devices, struct device *device, bool announce);
static void withdraw(struct kwin_input_devices *devices, struct device *device, bool announce);
#endif

struct kwin_input_devices *kwin_input_devices_create(const struct kwin_input_devices_callbacks *callbacks,
        const struct input_config *legacy, const char *kcminputrc) {
    struct kwin_input_devices *devices = calloc(1, sizeof(*devices));
    if (!devices) return NULL;
    if (callbacks) devices->callbacks = *callbacks;
    if (legacy) {
        devices->legacy = *legacy;
    } else {
        input_config_defaults(&devices->legacy);
    }
    if (kcminputrc) {
        snprintf(devices->kcminputrc, sizeof(devices->kcminputrc), "%s", kcminputrc);
    } else if (!kconfig_config_path("kcminputrc", devices->kcminputrc, sizeof(devices->kcminputrc))) {
        devices->kcminputrc[0] = '\0';
    }
    return devices;
}

void kwin_input_devices_destroy(struct kwin_input_devices *devices) {
    if (!devices) return;
    kwin_input_devices_attach_bus(devices, NULL);
    for (size_t i = 0; i < devices->count; i++) free(devices->devices[i]);
    free(devices->devices);
    free(devices);
}

bool kwin_input_devices_add(struct kwin_input_devices *devices, void *handle, const struct kid_device_info *info,
        const struct kid_backend *backend) {
    if (!devices || !info || find_device(devices, handle)) return false;
    if (!valid_sys_name(info->sys_name)) {
        wlr_log(WLR_INFO, "Input device %s has no usable system name; it is not listed for settings", info->name);
        return false;
    }
    for (size_t i = 0; i < devices->count; i++) {
        if (!strcmp(devices->devices[i]->info.sys_name, info->sys_name)) return false;
    }
    struct device **grown = realloc(devices->devices, (devices->count + 1) * sizeof(*grown));
    if (!grown) return false;
    devices->devices = grown;
    struct device *device = calloc(1, sizeof(*device));
    if (!device) return false;
    device->owner = devices;
    device->handle = handle;
    device->info = *info;
    device->info.sys_name[sizeof(device->info.sys_name) - 1] = '\0';
    device->info.name[sizeof(device->info.name) - 1] = '\0';
    device->info.output_name[sizeof(device->info.output_name) - 1] = '\0';
    if (backend) device->backend = *backend;
    device->current = device->info.defaults;
    snprintf(device->path, sizeof(device->path), MANAGER_PATH "/%s", device->info.sys_name);
    // KConfig can't hold these characters in a group name; such a device keeps its settings for this session only.
    if (!strpbrk(device->info.name, "[]\n\r")) {
        snprintf(device->group, sizeof(device->group), "Libinput][%u][%u][%s", device->info.vendor,
            device->info.product, device->info.name);
    } else {
        wlr_log(WLR_INFO, "Input device name \"%s\" can't be a kcminputrc group; its settings are not saved",
            device->info.name);
    }
    devices->devices[devices->count++] = device;
    char *text = read_text(devices->kcminputrc);
    load_device(devices, device, text);
    free(text);
#ifdef MYTOP_HAVE_LOGIND
    publish(devices, device, true);
#endif
    return true;
}

void kwin_input_devices_remove(struct kwin_input_devices *devices, void *handle) {
    if (!devices) return;
    for (size_t i = 0; i < devices->count; i++) {
        struct device *device = devices->devices[i];
        if (device->handle != handle) continue;
#ifdef MYTOP_HAVE_LOGIND
        withdraw(devices, device, true);
#endif
        memmove(&devices->devices[i], &devices->devices[i + 1], (devices->count - i - 1) * sizeof(*devices->devices));
        devices->count--;
        free(device);
        return;
    }
}

double kwin_input_devices_scroll_factor(const struct kwin_input_devices *devices, const void *handle) {
    const struct device *device = devices ? find_device(devices, handle) : NULL;
    return device ? device->current.scroll_factor : 1.0;
}

const struct kid_settings *kwin_input_devices_settings(const struct kwin_input_devices *devices, const void *handle) {
    const struct device *device = devices ? find_device(devices, handle) : NULL;
    return device ? &device->current : NULL;
}

void kwin_input_devices_toggle_touchpads(struct kwin_input_devices *devices) {
    if (!devices) return;
    // KWin flips them together: if any touchpad is on, all go off; otherwise all come on.
    bool any_on = false;
    for (size_t i = 0; i < devices->count; i++) {
        const struct device *device = devices->devices[i];
        if (device->info.touchpad && device->info.supports_disable_events && device->current.enabled) any_on = true;
    }
    for (size_t i = 0; i < devices->count; i++) {
        struct device *device = devices->devices[i];
        if (!device->info.touchpad) continue;
        struct kid_settings want = device->current;
        want.enabled = !any_on;
        device_set(device, KID_ENABLED, &want, true);
    }
}

void kwin_input_devices_reload(struct kwin_input_devices *devices) {
    if (!devices) return;
    char *text = read_text(devices->kcminputrc);
    for (size_t i = 0; i < devices->count; i++) {
        if (devices->devices[i]->info.pointer) load_device(devices, devices->devices[i], text);
    }
    free(text);
}

// --- libinput -----------------------------------------------------------------------------------------------------

#ifdef MYTOP_HAVE_LIBINPUT
static bool libinput_apply(void *handle, enum kid_key key, const struct kid_settings *s) {
    struct libinput_device *dev = wlr_libinput_get_device_handle(handle);
    if (!dev) return false;
    enum libinput_config_status status = LIBINPUT_CONFIG_STATUS_UNSUPPORTED;
    switch (key) {
    case KID_ENABLED:
    case KID_DISABLE_ON_EXTERNAL_MOUSE: {
        const uint32_t on = s->disable_on_external_mouse ? LIBINPUT_CONFIG_SEND_EVENTS_DISABLED_ON_EXTERNAL_MOUSE
                                                         : LIBINPUT_CONFIG_SEND_EVENTS_ENABLED;
        status = libinput_device_config_send_events_set_mode(dev, s->enabled ? on : LIBINPUT_CONFIG_SEND_EVENTS_DISABLED);
        break;
    }
    case KID_LEFT_HANDED:
        status = libinput_device_config_left_handed_set(dev, s->left_handed);
        break;
    case KID_DISABLE_WHILE_TYPING:
        status = libinput_device_config_dwt_set_enabled(dev,
            s->disable_while_typing ? LIBINPUT_CONFIG_DWT_ENABLED : LIBINPUT_CONFIG_DWT_DISABLED);
        break;
    case KID_POINTER_ACCELERATION:
        status = libinput_device_config_accel_set_speed(dev, s->pointer_acceleration);
        break;
    case KID_POINTER_ACCELERATION_PROFILE:
        status = libinput_device_config_accel_set_profile(dev, (enum libinput_config_accel_profile)s->accel_profile);
        break;
    case KID_TAP_TO_CLICK:
        status = libinput_device_config_tap_set_enabled(dev,
            s->tap_to_click ? LIBINPUT_CONFIG_TAP_ENABLED : LIBINPUT_CONFIG_TAP_DISABLED);
        break;
    case KID_TAP_AND_DRAG:
        status = libinput_device_config_tap_set_drag_enabled(dev,
            s->tap_and_drag ? LIBINPUT_CONFIG_DRAG_ENABLED : LIBINPUT_CONFIG_DRAG_DISABLED);
        break;
    case KID_TAP_DRAG_LOCK:
        status = libinput_device_config_tap_set_drag_lock_enabled(dev,
            s->tap_drag_lock ? LIBINPUT_CONFIG_DRAG_LOCK_ENABLED : LIBINPUT_CONFIG_DRAG_LOCK_DISABLED);
        break;
    case KID_MIDDLE_EMULATION:
        status = libinput_device_config_middle_emulation_set_enabled(dev, s->middle_emulation
            ? LIBINPUT_CONFIG_MIDDLE_EMULATION_ENABLED : LIBINPUT_CONFIG_MIDDLE_EMULATION_DISABLED);
        break;
    case KID_LMR_TAP_BUTTON_MAP:
        status = libinput_device_config_tap_set_button_map(dev,
            s->lmr_tap_button_map ? LIBINPUT_CONFIG_TAP_MAP_LMR : LIBINPUT_CONFIG_TAP_MAP_LRM);
        break;
    case KID_NATURAL_SCROLL:
        status = libinput_device_config_scroll_set_natural_scroll_enabled(dev, s->natural_scroll);
        break;
    case KID_SCROLL_METHOD:
        status = libinput_device_config_scroll_set_method(dev, (enum libinput_config_scroll_method)s->scroll_method);
        break;
    case KID_SCROLL_BUTTON:
        status = libinput_device_config_scroll_set_button(dev, s->scroll_button);
        break;
    case KID_SCROLL_BUTTON_LOCK:
        status = libinput_device_config_scroll_set_button_lock(dev, s->scroll_button_lock
            ? LIBINPUT_CONFIG_SCROLL_BUTTON_LOCK_ENABLED : LIBINPUT_CONFIG_SCROLL_BUTTON_LOCK_DISABLED);
        break;
    case KID_CLICK_METHOD:
        status = libinput_device_config_click_set_method(dev, (enum libinput_config_click_method)s->click_method);
        break;
    case KID_SCROLL_FACTOR:
        return true;
    case KID_KEY_COUNT:
        break;
    }
    if (status != LIBINPUT_CONFIG_STATUS_SUCCESS) {
        wlr_log(WLR_DEBUG, "libinput refused %s on %s: %s", keys[key].name, libinput_device_get_name(dev),
            libinput_config_status_to_str(status));
    }
    return status == LIBINPUT_CONFIG_STATUS_SUCCESS;
}

// KWin's mousebuttons.cpp buttonToQtMouseButton, as Qt::MouseButtons bits.
static int32_t qt_button(int button) {
    switch (button) {
    case BTN_LEFT: return 0x1;
    case BTN_RIGHT: return 0x2;
    case BTN_MIDDLE: return 0x4;
    default:
        if (button >= BTN_SIDE && button <= 0x11f) return 0x8 << (button - BTN_SIDE); // ExtraButton1 to 13
        return 0x4000000; // ExtraButton24
    }
}

static bool alphanumeric(struct libinput_device *dev) {
    // KWin's checkAlphaNumericKeyboard: the number row and the three letter rows.
    static const int ranges[][2] = {{KEY_1, KEY_0}, {KEY_Q, KEY_P}, {KEY_A, KEY_L}, {KEY_Z, KEY_M}};
    for (size_t r = 0; r < sizeof(ranges) / sizeof(ranges[0]); r++) {
        for (int key = ranges[r][0]; key <= ranges[r][1]; key++) {
            if (libinput_device_keyboard_has_key(dev, (uint32_t)key) <= 0) return false;
        }
    }
    return true;
}

void kwin_input_devices_add_wlr(struct kwin_input_devices *devices, struct wlr_input_device *handle) {
    if (!devices || !handle || !wlr_input_device_is_libinput(handle)) return;
    struct libinput_device *dev = wlr_libinput_get_device_handle(handle);
    if (!dev) return;
    struct kid_device_info info;
    memset(&info, 0, sizeof(info));
    snprintf(info.sys_name, sizeof(info.sys_name), "%s", libinput_device_get_sysname(dev));
    snprintf(info.name, sizeof(info.name), "%s", libinput_device_get_name(dev));
    const char *output = libinput_device_get_output_name(dev);
    snprintf(info.output_name, sizeof(info.output_name), "%s", output ? output : "");
    info.vendor = libinput_device_get_id_vendor(dev);
    info.product = libinput_device_get_id_product(dev);
    info.keyboard = libinput_device_has_capability(dev, LIBINPUT_DEVICE_CAP_KEYBOARD);
    info.alphanumeric_keyboard = info.keyboard && alphanumeric(dev);
    info.pointer = libinput_device_has_capability(dev, LIBINPUT_DEVICE_CAP_POINTER);
    info.touch = libinput_device_has_capability(dev, LIBINPUT_DEVICE_CAP_TOUCH);
    info.tablet_tool = libinput_device_has_capability(dev, LIBINPUT_DEVICE_CAP_TABLET_TOOL);
    info.tablet_pad = libinput_device_has_capability(dev, LIBINPUT_DEVICE_CAP_TABLET_PAD);
    info.gesture = libinput_device_has_capability(dev, LIBINPUT_DEVICE_CAP_GESTURE);
    info.switch_device = libinput_device_has_capability(dev, LIBINPUT_DEVICE_CAP_SWITCH);
    info.lid_switch = info.switch_device && libinput_device_switch_has_switch(dev, LIBINPUT_SWITCH_LID) > 0;
    info.tablet_mode_switch = info.switch_device && libinput_device_switch_has_switch(dev, LIBINPUT_SWITCH_TABLET_MODE) > 0;
    info.tap_finger_count = libinput_device_config_tap_get_finger_count(dev);
    // KWin reads udev's ID_INPUT_TOUCHPAD; libinput offers tapping on exactly the touchpads it drives.
    info.touchpad = info.pointer && info.tap_finger_count > 0;
    if (info.pointer) {
        for (int button = BTN_LEFT; button < 0x120; button++) {
            if (libinput_device_pointer_has_button(dev, (uint32_t)button) > 0) info.supported_buttons |= qt_button(button);
        }
    }
    const uint32_t send_modes = libinput_device_config_send_events_get_modes(dev);
    info.supports_disable_events = send_modes & LIBINPUT_CONFIG_SEND_EVENTS_DISABLED;
    info.supports_disable_on_external_mouse = send_modes & LIBINPUT_CONFIG_SEND_EVENTS_DISABLED_ON_EXTERNAL_MOUSE;
    info.supports_disable_while_typing = libinput_device_config_dwt_is_available(dev);
    info.supports_pointer_acceleration = libinput_device_config_accel_is_available(dev);
    info.supports_left_handed = libinput_device_config_left_handed_is_available(dev);
    info.supports_middle_emulation = libinput_device_config_middle_emulation_is_available(dev);
    info.supports_natural_scroll = libinput_device_config_scroll_has_natural_scroll(dev);
    info.accel_profiles = libinput_device_config_accel_get_profiles(dev)
        & (LIBINPUT_CONFIG_ACCEL_PROFILE_FLAT | LIBINPUT_CONFIG_ACCEL_PROFILE_ADAPTIVE);
    info.scroll_methods = libinput_device_config_scroll_get_methods(dev);
    info.click_methods = libinput_device_config_click_get_methods(dev);

    struct kid_settings *d = &info.defaults;
    d->enabled = true;
    d->disable_on_external_mouse = info.supports_disable_on_external_mouse
        && (libinput_device_config_send_events_get_default_mode(dev) & LIBINPUT_CONFIG_SEND_EVENTS_DISABLED_ON_EXTERNAL_MOUSE);
    d->left_handed = libinput_device_config_left_handed_get_default(dev);
    d->disable_while_typing = libinput_device_config_dwt_get_default_enabled(dev) == LIBINPUT_CONFIG_DWT_ENABLED;
    d->pointer_acceleration = libinput_device_config_accel_get_default_speed(dev);
    d->accel_profile = libinput_device_config_accel_get_default_profile(dev);
    d->tap_to_click = libinput_device_config_tap_get_default_enabled(dev) == LIBINPUT_CONFIG_TAP_ENABLED;
    d->tap_and_drag = libinput_device_config_tap_get_default_drag_enabled(dev) == LIBINPUT_CONFIG_DRAG_ENABLED;
    d->tap_drag_lock = libinput_device_config_tap_get_default_drag_lock_enabled(dev) == LIBINPUT_CONFIG_DRAG_LOCK_ENABLED;
    d->middle_emulation = libinput_device_config_middle_emulation_get_default_enabled(dev)
        == LIBINPUT_CONFIG_MIDDLE_EMULATION_ENABLED;
    d->lmr_tap_button_map = libinput_device_config_tap_get_default_button_map(dev) == LIBINPUT_CONFIG_TAP_MAP_LMR;
    d->natural_scroll = libinput_device_config_scroll_get_default_natural_scroll_enabled(dev);
    d->scroll_method = libinput_device_config_scroll_get_default_method(dev);
    d->scroll_button = libinput_device_config_scroll_get_default_button(dev);
    d->scroll_button_lock = libinput_device_config_scroll_get_default_button_lock(dev)
        == LIBINPUT_CONFIG_SCROLL_BUTTON_LOCK_ENABLED;
    d->click_method = libinput_device_config_click_get_default_method(dev);
    d->scroll_factor = 1.0;

    static const struct kid_backend backend = {.apply = libinput_apply};
    kwin_input_devices_add(devices, handle, &info, &backend);
}
#else
void kwin_input_devices_add_wlr(struct kwin_input_devices *devices, struct wlr_input_device *handle) {
    (void)devices;
    (void)handle;
}
#endif

// --- the session bus ----------------------------------------------------------------------------------------------

#ifdef MYTOP_HAVE_LOGIND

// The properties, with KWin's names and D-Bus types (device.h). `i` is the device info, `c` the current
// settings, `f` the defaults. W* entries are writable.
#define KID_PROPERTIES(B, S, I, U, D, WB, WU, WD) \
    S("name", i->name) \
    S("sysName", i->sys_name) \
    S("outputName", i->output_name) \
    B("keyboard", i->keyboard) \
    B("alphaNumericKeyboard", i->alphanumeric_keyboard) \
    B("pointer", i->pointer) \
    B("touchpad", i->touchpad) \
    B("touch", i->touch) \
    B("tabletTool", i->tablet_tool) \
    B("tabletPad", i->tablet_pad) \
    B("gestureSupport", i->gesture) \
    B("switchDevice", i->switch_device) \
    B("lidSwitch", i->lid_switch) \
    B("tabletModeSwitch", i->tablet_mode_switch) \
    B("isVirtual", i->is_virtual) \
    U("product", i->product) \
    U("vendor", i->vendor) \
    I("supportedButtons", i->supported_buttons) \
    B("supportsDisableEvents", i->supports_disable_events) \
    WB("enabled", c->enabled) \
    B("enabledByDefault", f->enabled) \
    B("supportsLeftHanded", i->supports_left_handed) \
    B("leftHandedEnabledByDefault", f->left_handed) \
    WB("leftHanded", c->left_handed) \
    B("supportsDisableEventsOnExternalMouse", i->supports_disable_on_external_mouse) \
    B("disableEventsOnExternalMouseEnabledByDefault", f->disable_on_external_mouse) \
    WB("disableEventsOnExternalMouse", c->disable_on_external_mouse) \
    B("supportsDisableWhileTyping", i->supports_disable_while_typing) \
    B("disableWhileTypingEnabledByDefault", f->disable_while_typing) \
    WB("disableWhileTyping", c->disable_while_typing) \
    B("supportsPointerAcceleration", i->supports_pointer_acceleration) \
    D("defaultPointerAcceleration", f->pointer_acceleration) \
    WD("pointerAcceleration", c->pointer_acceleration) \
    B("supportsPointerAccelerationProfileFlat", i->accel_profiles & KID_ACCEL_PROFILE_FLAT) \
    B("defaultPointerAccelerationProfileFlat", f->accel_profile == KID_ACCEL_PROFILE_FLAT) \
    WB("pointerAccelerationProfileFlat", c->accel_profile == KID_ACCEL_PROFILE_FLAT) \
    B("supportsPointerAccelerationProfileAdaptive", i->accel_profiles & KID_ACCEL_PROFILE_ADAPTIVE) \
    B("defaultPointerAccelerationProfileAdaptive", f->accel_profile == KID_ACCEL_PROFILE_ADAPTIVE) \
    WB("pointerAccelerationProfileAdaptive", c->accel_profile == KID_ACCEL_PROFILE_ADAPTIVE) \
    I("tapFingerCount", i->tap_finger_count) \
    B("tapToClickEnabledByDefault", f->tap_to_click) \
    WB("tapToClick", c->tap_to_click) \
    B("supportsLmrTapButtonMap", i->tap_finger_count > 1) \
    B("lmrTapButtonMapEnabledByDefault", f->lmr_tap_button_map) \
    WB("lmrTapButtonMap", c->lmr_tap_button_map) \
    B("tapAndDragEnabledByDefault", f->tap_and_drag) \
    WB("tapAndDrag", c->tap_and_drag) \
    B("tapDragLockEnabledByDefault", f->tap_drag_lock) \
    WB("tapDragLock", c->tap_drag_lock) \
    B("supportsMiddleEmulation", i->supports_middle_emulation) \
    B("middleEmulationEnabledByDefault", f->middle_emulation) \
    WB("middleEmulation", c->middle_emulation) \
    B("supportsNaturalScroll", i->supports_natural_scroll) \
    B("naturalScrollEnabledByDefault", f->natural_scroll) \
    WB("naturalScroll", c->natural_scroll) \
    B("supportsScrollTwoFinger", i->scroll_methods & KID_SCROLL_2FG) \
    B("scrollTwoFingerEnabledByDefault", f->scroll_method == KID_SCROLL_2FG) \
    WB("scrollTwoFinger", c->scroll_method == KID_SCROLL_2FG) \
    B("supportsScrollEdge", i->scroll_methods & KID_SCROLL_EDGE) \
    B("scrollEdgeEnabledByDefault", f->scroll_method == KID_SCROLL_EDGE) \
    WB("scrollEdge", c->scroll_method == KID_SCROLL_EDGE) \
    B("supportsScrollOnButtonDown", i->scroll_methods & KID_SCROLL_ON_BUTTON_DOWN) \
    B("scrollOnButtonDownEnabledByDefault", f->scroll_method == KID_SCROLL_ON_BUTTON_DOWN) \
    WB("scrollOnButtonDown", c->scroll_method == KID_SCROLL_ON_BUTTON_DOWN) \
    U("defaultScrollButton", f->scroll_button) \
    WU("scrollButton", c->scroll_button) \
    B("scrollButtonLockEnabledByDefault", f->scroll_button_lock) \
    U("defaultScrollButtonLock", (uint32_t)f->scroll_button_lock) \
    WB("scrollButtonLock", c->scroll_button_lock) \
    WD("scrollFactor", c->scroll_factor) \
    B("supportsClickMethodAreas", i->click_methods & KID_CLICK_BUTTON_AREAS) \
    B("defaultClickMethodAreas", f->click_method == KID_CLICK_BUTTON_AREAS) \
    WB("clickMethodAreas", c->click_method == KID_CLICK_BUTTON_AREAS) \
    B("supportsClickMethodClickfinger", i->click_methods & KID_CLICK_CLICKFINGER) \
    B("defaultClickMethodClickfinger", f->click_method == KID_CLICK_CLICKFINGER) \
    WB("clickMethodClickfinger", c->click_method == KID_CLICK_CLICKFINGER)

static int property_get(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface;
    const struct device *device = userdata;
    const struct kid_device_info *i = &device->info;
    const struct kid_settings *c = &device->current, *f = &device->defaults;
#define GET_B(n, e) if (!strcmp(property, n)) return sd_bus_message_append(reply, "b", (int)!!(e));
#define GET_S(n, e) if (!strcmp(property, n)) return sd_bus_message_append(reply, "s", (e));
#define GET_I(n, e) if (!strcmp(property, n)) return sd_bus_message_append(reply, "i", (int32_t)(e));
#define GET_U(n, e) if (!strcmp(property, n)) return sd_bus_message_append(reply, "u", (uint32_t)(e));
#define GET_D(n, e) if (!strcmp(property, n)) return sd_bus_message_append(reply, "d", (double)(e));
    KID_PROPERTIES(GET_B, GET_S, GET_I, GET_U, GET_D, GET_B, GET_U, GET_D)
#undef GET_B
#undef GET_S
#undef GET_I
#undef GET_U
#undef GET_D
    return sd_bus_error_setf(error, SD_BUS_ERROR_UNKNOWN_PROPERTY, "No property %s", property);
}

// Only the caller the compositor trusts with display control may change input settings.
static bool sender_allowed(struct kwin_input_devices *devices, sd_bus *bus, const char *what) {
    sd_bus_message *m = sd_bus_get_current_message(bus);
    struct caller_identity caller;
    if (!m || !caller_identity_from_message(m, &caller)) {
        wlr_log(WLR_ERROR, "Changing %s was refused: the bus could not say who asked", what);
        return false;
    }
    char who[320];
    caller_identity_describe(&caller, who, sizeof(who));
    if (!caller_identity_is_trustworthy(&caller, (uint32_t)geteuid()) || !devices->callbacks.authorized
            || !devices->callbacks.authorized(devices->callbacks.data, (int)caller.pid)) {
        wlr_log(WLR_ERROR, "Changing %s was refused for %s", what, who);
        return false;
    }
    return true;
}

static int property_set(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *value, void *userdata, sd_bus_error *error) {
    (void)path; (void)interface;
    struct device *device = userdata;
    const char signature = !strcmp(property, "pointerAcceleration") || !strcmp(property, "scrollFactor") ? 'd'
        : !strcmp(property, "scrollButton") ? 'u' : 'b';
    int flag = 0;
    double real = 0;
    uint32_t number = 0;
    const int r = signature == 'd' ? sd_bus_message_read(value, "d", &real)
        : signature == 'u' ? sd_bus_message_read(value, "u", &number) : sd_bus_message_read(value, "b", &flag);
    if (r < 0) return sd_bus_error_setf(error, SD_BUS_ERROR_INVALID_ARGS, "Wrong type for %s", property);
    char what[320];
    snprintf(what, sizeof(what), "%s on input device %s", property, device->info.sys_name);
    if (!sender_allowed(device->owner, bus, what)) {
        return sd_bus_error_set(error, SD_BUS_ERROR_ACCESS_DENIED,
            "Only Lavender Settings, opened by the compositor, may change input devices");
    }
    if (!is_pointer_class(device)) {
        return sd_bus_error_setf(error, SD_BUS_ERROR_NOT_SUPPORTED,
            "Settings for %s are not handled through this object yet", device->info.sys_name);
    }
    const bool set = flag;
    struct kid_settings want = device->current;
    enum kid_key key = KID_KEY_COUNT;
#define BOOL_KEY(n, k, field) else if (!strcmp(property, n)) { key = k; want.field = set; }
    if (!strcmp(property, "pointerAcceleration")) {
        key = KID_POINTER_ACCELERATION;
        want.pointer_acceleration = real;
    } else if (!strcmp(property, "scrollFactor")) {
        key = KID_SCROLL_FACTOR;
        want.scroll_factor = real;
    } else if (!strcmp(property, "scrollButton")) {
        key = KID_SCROLL_BUTTON;
        want.scroll_button = number;
    }
    BOOL_KEY("enabled", KID_ENABLED, enabled)
    BOOL_KEY("leftHanded", KID_LEFT_HANDED, left_handed)
    BOOL_KEY("disableEventsOnExternalMouse", KID_DISABLE_ON_EXTERNAL_MOUSE, disable_on_external_mouse)
    BOOL_KEY("disableWhileTyping", KID_DISABLE_WHILE_TYPING, disable_while_typing)
    BOOL_KEY("tapToClick", KID_TAP_TO_CLICK, tap_to_click)
    BOOL_KEY("lmrTapButtonMap", KID_LMR_TAP_BUTTON_MAP, lmr_tap_button_map)
    BOOL_KEY("tapAndDrag", KID_TAP_AND_DRAG, tap_and_drag)
    BOOL_KEY("tapDragLock", KID_TAP_DRAG_LOCK, tap_drag_lock)
    BOOL_KEY("middleEmulation", KID_MIDDLE_EMULATION, middle_emulation)
    BOOL_KEY("naturalScroll", KID_NATURAL_SCROLL, natural_scroll)
    BOOL_KEY("scrollButtonLock", KID_SCROLL_BUTTON_LOCK, scroll_button_lock)
    // Paired choices as KWin's setPointerAccelerationProfile / setClickMethod: false picks the other one.
    else if (!strcmp(property, "pointerAccelerationProfileFlat") || !strcmp(property, "pointerAccelerationProfileAdaptive")) {
        const bool named_flat = !strcmp(property, "pointerAccelerationProfileFlat");
        const bool flat = named_flat == set;
        key = KID_POINTER_ACCELERATION_PROFILE;
        want.accel_profile = flat ? KID_ACCEL_PROFILE_FLAT : KID_ACCEL_PROFILE_ADAPTIVE;
    } else if (!strcmp(property, "clickMethodAreas") || !strcmp(property, "clickMethodClickfinger")) {
        const bool named_areas = !strcmp(property, "clickMethodAreas");
        const bool areas = named_areas == set;
        key = KID_CLICK_METHOD;
        want.click_method = areas ? KID_CLICK_BUTTON_AREAS : KID_CLICK_CLICKFINGER;
    } else if (!strcmp(property, "scrollTwoFinger") || !strcmp(property, "scrollEdge")
            || !strcmp(property, "scrollOnButtonDown")) {
        // KWin's setScrollMethod: true picks it; false turns scrolling off only if it was the current method.
        const uint32_t method = !strcmp(property, "scrollTwoFinger") ? KID_SCROLL_2FG
            : !strcmp(property, "scrollEdge") ? KID_SCROLL_EDGE : KID_SCROLL_ON_BUTTON_DOWN;
        if (!(device->info.scroll_methods & method) || (!set && device->current.scroll_method != method)) return 1;
        key = KID_SCROLL_METHOD;
        want.scroll_method = set ? method : KID_SCROLL_NO_SCROLL;
    }
#undef BOOL_KEY
    if (key == KID_KEY_COUNT) {
        return sd_bus_error_setf(error, SD_BUS_ERROR_PROPERTY_READ_ONLY, "%s is read-only", property);
    }
    // As in KWin, a value the device can't take is dropped without an error.
    device_set(device, key, &want, true);
    return 1;
}

#define VT_B(n, e) SD_BUS_PROPERTY(n, "b", property_get, 0, 0),
#define VT_S(n, e) SD_BUS_PROPERTY(n, "s", property_get, 0, 0),
#define VT_I(n, e) SD_BUS_PROPERTY(n, "i", property_get, 0, 0),
#define VT_U(n, e) SD_BUS_PROPERTY(n, "u", property_get, 0, 0),
#define VT_D(n, e) SD_BUS_PROPERTY(n, "d", property_get, 0, 0),
#define VT_WB(n, e) SD_BUS_WRITABLE_PROPERTY(n, "b", property_get, property_set, 0, SD_BUS_VTABLE_UNPRIVILEGED),
#define VT_WU(n, e) SD_BUS_WRITABLE_PROPERTY(n, "u", property_get, property_set, 0, SD_BUS_VTABLE_UNPRIVILEGED),
#define VT_WD(n, e) SD_BUS_WRITABLE_PROPERTY(n, "d", property_get, property_set, 0, SD_BUS_VTABLE_UNPRIVILEGED),
static const sd_bus_vtable device_vtable[] = {
    SD_BUS_VTABLE_START(0),
    KID_PROPERTIES(VT_B, VT_S, VT_I, VT_U, VT_D, VT_WB, VT_WU, VT_WD)
    SD_BUS_VTABLE_END,
};
#undef VT_B
#undef VT_S
#undef VT_I
#undef VT_U
#undef VT_D
#undef VT_WB
#undef VT_WU
#undef VT_WD

enum list_kind { LIST_ALL, LIST_POINTERS, LIST_KEYBOARDS, LIST_TOUCH };

static int append_names(sd_bus_message *m, const struct kwin_input_devices *devices, enum list_kind kind) {
    int r = sd_bus_message_open_container(m, 'a', "s");
    for (size_t n = 0; r >= 0 && n < devices->count; n++) {
        const struct kid_device_info *info = &devices->devices[n]->info;
        const bool wanted = kind == LIST_ALL || (kind == LIST_POINTERS && info->pointer)
            || (kind == LIST_KEYBOARDS && info->keyboard) || (kind == LIST_TOUCH && info->touch);
        if (wanted) r = sd_bus_message_append(m, "s", info->sys_name);
    }
    return r < 0 ? r : sd_bus_message_close_container(m);
}

static int manager_names(sd_bus *bus, const char *path, const char *interface, const char *property,
        sd_bus_message *reply, void *userdata, sd_bus_error *error) {
    (void)bus; (void)path; (void)interface; (void)property; (void)error;
    return append_names(reply, userdata, LIST_ALL);
}

static int reply_list(sd_bus_message *m, const struct kwin_input_devices *devices, enum list_kind kind) {
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r >= 0) r = append_names(reply, devices, kind);
    if (r >= 0) r = sd_bus_send(NULL, reply, NULL);
    sd_bus_message_unref(reply);
    return r < 0 ? r : 1;
}

static int method_list_pointers(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return reply_list(m, userdata, LIST_POINTERS);
}

static int method_list_keyboards(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return reply_list(m, userdata, LIST_KEYBOARDS);
}

static int method_list_touch(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    return reply_list(m, userdata, LIST_TOUCH);
}

static const sd_bus_vtable manager_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("devicesSysNames", "as", manager_names, 0, 0),
    SD_BUS_METHOD("ListPointers", "", "as", method_list_pointers, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ListKeyboards", "", "as", method_list_keyboards, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ListTouch", "", "as", method_list_touch, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("deviceAdded", "s", 0),
    SD_BUS_SIGNAL("deviceRemoved", "s", 0),
    SD_BUS_VTABLE_END,
};

// KGlobalSettings::notifyChange(SettingsChanged = 3, SETTINGS_MOUSE = 0): the Mouse page's signal; KWin re-reads
// kcminputrc then (Connection::slotKGlobalSettingsNotifyChange).
static int notify_change(sd_bus_message *m, void *userdata, sd_bus_error *error) {
    (void)error;
    int32_t type = -1, arg = -1;
    if (sd_bus_message_read(m, "ii", &type, &arg) >= 0 && type == 3 && arg == 0) {
        kwin_input_devices_reload(userdata);
    }
    return 0;
}

static void publish(struct kwin_input_devices *devices, struct device *device, bool announce) {
    if (!devices->bus || device->slot) return;
    if (sd_bus_add_object_vtable(devices->bus, &device->slot, device->path, DEVICE_INTERFACE, device_vtable,
            device) < 0) {
        wlr_log(WLR_ERROR, "Could not publish input device %s on the session bus", device->info.sys_name);
        device->slot = NULL;
        return;
    }
    if (announce) {
        sd_bus_emit_signal(devices->bus, MANAGER_PATH, MANAGER_INTERFACE, "deviceAdded", "s", device->info.sys_name);
    }
}

static void withdraw(struct kwin_input_devices *devices, struct device *device, bool announce) {
    if (!device->slot) return;
    device->slot = sd_bus_slot_unref(device->slot);
    if (announce && devices->bus) {
        sd_bus_emit_signal(devices->bus, MANAGER_PATH, MANAGER_INTERFACE, "deviceRemoved", "s", device->info.sys_name);
    }
}

void kwin_input_devices_attach_bus(struct kwin_input_devices *devices, void *sd_bus_handle) {
    if (!devices || devices->bus == sd_bus_handle) return;
    if (devices->bus) {
        for (size_t i = 0; i < devices->count; i++) withdraw(devices, devices->devices[i], false);
        devices->manager_slot = sd_bus_slot_unref(devices->manager_slot);
        devices->notify_slot = sd_bus_slot_unref(devices->notify_slot);
        devices->bus = sd_bus_unref(devices->bus);
    }
    if (!sd_bus_handle) return;
    devices->bus = sd_bus_ref(sd_bus_handle);
    if (sd_bus_add_object_vtable(devices->bus, &devices->manager_slot, MANAGER_PATH, MANAGER_INTERFACE,
            manager_vtable, devices) < 0) {
        wlr_log(WLR_ERROR, "Could not publish " MANAGER_INTERFACE " on the session bus");
        devices->bus = sd_bus_unref(devices->bus);
        return;
    }
    if (sd_bus_match_signal(devices->bus, &devices->notify_slot, NULL, "/KGlobalSettings", "org.kde.KGlobalSettings",
            "notifyChange", notify_change, devices) < 0) {
        wlr_log(WLR_ERROR, "Input settings won't reload on KGlobalSettings.notifyChange");
    }
    for (size_t i = 0; i < devices->count; i++) publish(devices, devices->devices[i], false);
}

#else // !MYTOP_HAVE_LOGIND

void kwin_input_devices_attach_bus(struct kwin_input_devices *devices, void *sd_bus_handle) {
    (void)devices;
    (void)sd_bus_handle;
}

#endif
