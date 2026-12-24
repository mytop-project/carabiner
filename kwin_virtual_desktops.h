#pragma once

#include <stdbool.h>

#include "virtual_desktops.h"

// org.kde.KWin.VirtualDesktopManager at /VirtualDesktopManager on the org.kde.KWin name, as KWin
// 6.8 serves it (kwin src/dbusinterface.cpp, VirtualDesktopManagerDBusInterface, and
// src/org.kde.KWin.VirtualDesktopManager.xml): the properties count, current, rows,
// navigationWrappingAround and desktops a(uss); createDesktop, setDesktopName, removeDesktop;
// the signals countChanged, rowsChanged, currentChanged, navigationWrappingAroundChanged,
// desktopCreated, desktopRemoved and desktopDataChanged. Plasma's task manager reads
// navigationWrappingAround here, and KDE's Virtual Desktops settings page reads and changes the
// desktops here (tracker #1017, K7).
//
// Reading is open to every program on the session bus, as in KWin. Changing desktops, switching
// to one and changing rows or wrapping is a compositor decision: only a sender the facade's
// `write_allowed` accepts (the settings program the compositor started) may do it; anyone else
// gets org.freedesktop.DBus.Error.AccessDenied and the refusal is logged.
//
// The object also follows KDE's org.kde.KWin.reloadConfig signal (sent by KDE's settings pages
// after they write kwinrc) to reread RollOverDesktops.

struct kwin_virtual_desktops;

struct kwin_virtual_desktops_host {
    void *data;
    // A permitted sender set `current`: switch to this desktop. The compositor may refuse.
    void (*activate)(void *data, unsigned position);
};

struct kwin_virtual_desktops *kwin_virtual_desktops_create(struct virtual_desktops *desktops,
    const struct kwin_virtual_desktops_host *host);
// Detaches first if still attached.
void kwin_virtual_desktops_destroy(struct kwin_virtual_desktops *object);

// Called by the org.kde.KWin facade with its sd_bus. `write_allowed` gets the sd_bus_message of
// the request. Returns a negative errno when the object could not be added.
int kwin_virtual_desktops_attach(struct kwin_virtual_desktops *object, void *sd_bus_handle,
    bool (*write_allowed)(void *data, void *sd_bus_message), void *allowed_data);
void kwin_virtual_desktops_detach(struct kwin_virtual_desktops *object);
