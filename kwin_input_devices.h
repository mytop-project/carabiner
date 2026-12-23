#pragma once

// KWin's input device objects on the session bus, so the stock Mouse and Touchpad settings pages work in Lavender
// (tracker #1017, item K3; design in the piece B comment there). Same names, types and storage as KWin 6.8:
//
//   /org/kde/KWin/InputDevice            org.kde.KWin.InputDeviceManager
//       devicesSysNames (as), ListPointers(), ListKeyboards(), ListTouch() -> as,
//       deviceAdded(s), deviceRemoved(s)
//   /org/kde/KWin/InputDevice/<sysName>  org.kde.KWin.InputDevice
//       the properties of KWin's src/backends/libinput/device.h that the Mouse and Touchpad pages read and write
//
// Settings live where KWin keeps them: kcminputrc, [Libinput][<vendor>][<product>][<name>], with
// [Libinput][Defaults][Touchpad|Pointer|Keyboard] replacing the libinput defaults. The old Mytop file
// (~/.config/mytop/input, input_config.h) is read as a layer between the defaults and kcminputrc and never written.
//
// Reading is open, as in KDE. Changing a property is display-control class: only a caller the `authorized`
// callback accepts (the Settings program the compositor started, session unlocked) may do it; everyone else gets
// org.freedesktop.DBus.Error.AccessDenied. Touchscreen and tablet settings are not changed here (tracker #1018).

#include <stdbool.h>
#include <stdint.h>

#include "input_config.h"

struct wlr_input_device;

// libinput's own enum values, the numbers KWin stores in kcminputrc.
enum {
    KID_ACCEL_PROFILE_NONE = 0, KID_ACCEL_PROFILE_FLAT = 1, KID_ACCEL_PROFILE_ADAPTIVE = 2,
    KID_SCROLL_NO_SCROLL = 0, KID_SCROLL_2FG = 1, KID_SCROLL_EDGE = 2, KID_SCROLL_ON_BUTTON_DOWN = 4,
    KID_CLICK_NONE = 0, KID_CLICK_BUTTON_AREAS = 1, KID_CLICK_CLICKFINGER = 2,
};

// One value per kcminputrc key KWin writes for pointers (device.cpp s_configData).
enum kid_key {
    KID_ENABLED, KID_DISABLE_ON_EXTERNAL_MOUSE, KID_LEFT_HANDED, KID_DISABLE_WHILE_TYPING, KID_POINTER_ACCELERATION,
    KID_POINTER_ACCELERATION_PROFILE, KID_TAP_TO_CLICK, KID_TAP_AND_DRAG, KID_TAP_DRAG_LOCK, KID_MIDDLE_EMULATION,
    KID_LMR_TAP_BUTTON_MAP, KID_NATURAL_SCROLL, KID_SCROLL_METHOD, KID_SCROLL_BUTTON, KID_SCROLL_BUTTON_LOCK,
    KID_CLICK_METHOD, KID_SCROLL_FACTOR, KID_KEY_COUNT,
};

struct kid_settings {
    bool enabled, disable_on_external_mouse, left_handed, disable_while_typing, tap_to_click, tap_and_drag,
        tap_drag_lock, middle_emulation, lmr_tap_button_map, natural_scroll, scroll_button_lock;
    double pointer_acceleration, scroll_factor;
    uint32_t accel_profile, scroll_method, scroll_button, click_method;
};

// What a device is and can do, and libinput's defaults for it, as KWin's Device constructor reads them.
struct kid_device_info {
    char sys_name[64], name[256], output_name[64];
    uint32_t vendor, product;
    bool keyboard, alphanumeric_keyboard, pointer, touchpad, touch, tablet_tool, tablet_pad, gesture, switch_device,
        lid_switch, tablet_mode_switch, is_virtual;
    int32_t supported_buttons; // Qt::MouseButtons bits
    int32_t tap_finger_count;
    bool supports_disable_events, supports_disable_on_external_mouse, supports_disable_while_typing,
        supports_pointer_acceleration, supports_left_handed, supports_middle_emulation, supports_natural_scroll;
    uint32_t accel_profiles, scroll_methods, click_methods; // bitmasks of the values above
    struct kid_settings defaults; // libinput's; KWin's own defaults are put on top when the device is added
};

// How a setting reaches the device. Returns true when the device accepted it.
struct kid_backend {
    bool (*apply)(void *handle, enum kid_key key, const struct kid_settings *settings);
};

struct kwin_input_devices_callbacks {
    void *data;
    // May the process with this pid change input settings? Required for any change.
    bool (*authorized)(void *data, int pid);
};

struct kwin_input_devices;

// `legacy` is the old Mytop file, already loaded; it is copied. `kcminputrc` is the file's full path, or NULL for
// $XDG_CONFIG_HOME/kcminputrc.
struct kwin_input_devices *kwin_input_devices_create(const struct kwin_input_devices_callbacks *callbacks,
    const struct input_config *legacy, const char *kcminputrc);
void kwin_input_devices_destroy(struct kwin_input_devices *devices);

// Adds a device: loads its settings, applies them through `backend`, and publishes it when a bus is attached.
// `handle` identifies it for remove and scroll_factor. False when the device is skipped (no usable sysName).
bool kwin_input_devices_add(struct kwin_input_devices *devices, void *handle, const struct kid_device_info *info,
    const struct kid_backend *backend);
void kwin_input_devices_remove(struct kwin_input_devices *devices, void *handle);
// A wlroots input device: fills the info from libinput and applies through libinput. Does nothing for devices that
// libinput doesn't drive, or without libinput.
void kwin_input_devices_add_wlr(struct kwin_input_devices *devices, struct wlr_input_device *handle);

// The device's scroll factor, 1.0 for unknown devices. KWin multiplies axis events by it.
double kwin_input_devices_scroll_factor(const struct kwin_input_devices *devices, const void *handle);
// KWin's Toggle Touchpad: every touchpad that can be switched off flips together, and the choice is saved.
void kwin_input_devices_toggle_touchpads(struct kwin_input_devices *devices);
// Re-reads kcminputrc and applies it to every pointer, as KWin does on KGlobalSettings.notifyChange(3, 0).
void kwin_input_devices_reload(struct kwin_input_devices *devices);
// The current settings of a device, NULL when unknown. For tests and logs.
const struct kid_settings *kwin_input_devices_settings(const struct kwin_input_devices *devices, const void *handle);

// Publishes the objects on an sd_bus (sd_bus *) the caller owns and dispatches, or withdraws them (NULL). The KWin
// facade calls this with its bus; withdraw before the bus closes.
void kwin_input_devices_attach_bus(struct kwin_input_devices *devices, void *sd_bus_handle);
