#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

#include "keyboard_layouts.h"

// org.kde.keyboard on the session bus, as KWin serves it (kwin
// src/keyboard_layout.cpp, KeyboardLayoutDBusInterface), for Plasma's keyboard
// layout widget and System Settings (tracker #1017, piece A, item K2):
//
//   /Layouts  org.kde.keyboard  switchToNextLayout(), switchToPreviousLayout(),
//             setLayout(u) -> b, getLayout() -> u,
//             getLayoutsList() -> a(sss) (short name, display name, long name),
//             signals layoutChanged(u), layoutListChanged()
//
// A switch the person made also asks the shell for its on-screen notice
// (org.kde.osdService.kbdLayoutChanged), as KeyboardLayout::notifyLayoutChange.
//
// The same connection watches System Settings' saves: KConfig announces a
// written file as org.kde.kconfig.notify ConfigChanged on "/<file>", which is
// what KWin's KConfigWatcher listens to. Watched: kxkbrc, kcminputrc, kaccessrc.
//
// Only layout names and the layout index are exposed; any session-bus peer may
// switch the layout, as on KDE. When another process owns the name (stock
// Plasma's KWin on the same bus), the object stays unnamed and the watch still works.

struct kde_keyboard_dbus_callbacks {
    void *data;
    // A watched settings file was written: "kxkbrc", "kcminputrc" or "kaccessrc".
    void (*config_changed)(void *data, const char *file);
};

struct kde_keyboard_dbus;

// Connects to the user bus and requests org.kde.keyboard. NULL without a bus or libsystemd.
struct kde_keyboard_dbus *kde_keyboard_dbus_create(struct wl_event_loop *loop, struct keyboard_layouts *layouts,
    const struct kde_keyboard_dbus_callbacks *callbacks);
// The same on a bus the caller holds (a peer connection in the tests); requests no name.
struct kde_keyboard_dbus *kde_keyboard_dbus_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
    struct keyboard_layouts *layouts, const struct kde_keyboard_dbus_callbacks *callbacks);
void kde_keyboard_dbus_destroy(struct kde_keyboard_dbus *dbus);

// Call from keyboard_layouts' layout_changed event: emits layoutChanged and,
// when `announce`, asks the shell to show the layout's name.
void kde_keyboard_dbus_layout_changed(struct kde_keyboard_dbus *dbus, uint32_t index, bool announce);
// Call after a reload that reported KEYBOARD_RELOAD_LIST.
void kde_keyboard_dbus_layout_list_changed(struct kde_keyboard_dbus *dbus);
