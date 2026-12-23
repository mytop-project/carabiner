#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

#include "kwin_virtual_desktops.h"
#include "nightlight.h"
#include "output_management.h"

// The few org.kde.KWin objects the Plasma shell queries at startup (audit
// section 2 and item G3), answered by the compositor from state it really
// has. Everything else KWin offers on this name is deliberately absent:
//
//   /KWin  org.kde.KWin  activeOutputName(), supportInformation(),
//                  showingDesktop, showDesktop(), showingDesktopChanged
//   /org/kde/KWin  org.kde.KWin.TabletModeManager  tabletModeAvailable,
//                  tabletMode and their change signals
//
// Owning the name makes the compositor look like KWin to programs that only
// test for the name. Those programs may then call interfaces that are not
// here (window effects, ScreenShot2, input devices) and get an error reply
// instead of finding no service. The README lists what is missing.

// What org.kde.KWin.NightLight reports.
struct kwin_facade_nightlight {
    bool available, enabled, running, inhibited, daylight;
    uint32_t current_k, target_k, mode;
};

struct kwin_facade_callbacks {
    void *data;
    // Name of the output with the pointer, or NULL when there is none. The
    // string must stay valid until the callback returns.
    const char *(*active_output_name)(void *data);
    bool (*tablet_mode_available)(void *data);
    bool (*tablet_mode)(void *data);
    // Show desktop: minimize every window on the workspace, or bring them back.
    bool (*showing_desktop)(void *data);
    void (*set_showing_desktop)(void *data, bool showing);
    // org.kde.KWin.NightLight. Inhibitions are counted here and dropped when their client leaves the bus.
    void (*nightlight_status)(void *data, struct kwin_facade_nightlight *status);
    void (*nightlight_inhibit_changed)(void *data, bool inhibited);
    void (*nightlight_preview)(void *data, uint32_t kelvin);   // 0 stops the preview
    // Sunrise and sunset from the Night Time service (org.kde.NightTime); called on every refresh.
    void (*nightlight_schedule)(void *data, const struct nightlight_schedule *schedule);
    // org.mytop.Carabiner.OpenSettings(page): open Lavender Settings with display control. The
    // page has already been checked to be a short module name.
    void (*open_settings)(void *data, const char *page);
    // org.mytop.Carabiner.Displays. `authorized` says whether the D-Bus peer process may change
    // displays: it must be the settings program the compositor started, with the session unlocked.
    bool (*displays_authorized)(void *data, int pid);
    void (*displays_foreach)(void *data, output_management_info_fn fn, void *fn_data);
    bool (*displays_apply)(void *data, const struct output_management_request *requests, size_t count,
        char *reason, size_t reason_size);
    size_t (*displays_capture)(void *data, struct output_management_request *requests, size_t max);
    // True while the closed lid keeps this built-in panel switched off. Optional.
    bool (*display_lid_disabled)(void *data, const char *name);
    // org.kde.KWin.reconfigure(): settings files changed.
    void (*reconfigure)(void *data);
    // org.mytop.Carabiner.CallerRules: the "Allow always" answers the person gave in the trusted prompt, for the
    // Settings page that lists and revokes them. Only a sender displays_authorized accepts may call it. `call` is a
    // stable name ("block-shortcuts", "shortcut-foreign", ...). Optional.
    void (*caller_rules_foreach)(void *data, void (*fn)(void *fn_data, const char *exe, const char *call),
        void *fn_data);
    bool (*caller_rules_revoke)(void *data, const char *exe, const char *call);
    // /VirtualDesktopManager (kwin_virtual_desktops.h), put on this bus; changes are allowed to the same
    // sender as displays_authorized. Optional.
    struct kwin_virtual_desktops *virtual_desktops;
    // The facade's sd_bus (sd_bus *) when it is ready, so other KWin objects can be published on it
    // (kwin_input_devices.h), and NULL just before it closes. Optional.
    void (*bus_attached)(void *data, void *sd_bus_handle);
};

struct kwin_facade;

// Connects to the user bus and claims org.kde.KWin. Returns NULL when there is
// no bus, the name is taken (a stock KDE session), or libsystemd is missing.
struct kwin_facade *kwin_facade_create(struct wl_event_loop *loop, const struct kwin_facade_callbacks *callbacks);
// The same on a bus the caller holds; does not request the name.
struct kwin_facade *kwin_facade_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
    const struct kwin_facade_callbacks *callbacks);
void kwin_facade_destroy(struct kwin_facade *facade);

// Call when the tablet-mode answers may have changed; announces only real changes.
void kwin_facade_tablet_mode_changed(struct kwin_facade *facade);
// Call when show-desktop may have changed; announces only real changes.
void kwin_facade_showing_desktop_changed(struct kwin_facade *facade);
// True when some process currently owns the given well-known name on the session bus.
bool kwin_facade_name_has_owner(struct kwin_facade *facade, const char *name);
// Call when the Night Light status may have changed; announces only real changes.
void kwin_facade_nightlight_changed(struct kwin_facade *facade);
// Call when any display changed, so org.mytop.Carabiner.Displays announces it.
void kwin_facade_displays_changed(struct kwin_facade *facade);
