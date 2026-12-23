#pragma once

#include <stdbool.h>
#include <stddef.h>

// Lavender's virtual desktops, kept the way KWin 6.8 keeps them (kwin src/virtualdesktops.cpp,
// VirtualDesktopManager): an ordered list of desktops, each with a stable id and a name, the
// current one, the number of rows they are laid out in, and whether switching past the last
// desktop wraps to the first. The list is saved where KWin saves it, kwinrc [Desktops]
// (Number, Id_N, Name_N, Rows), so KDE and Lavender share one set of desktops on one install.
//
// This file holds only the state and its rules. Windows, the panel's workspace interface and
// the org.kde.KWin.VirtualDesktopManager D-Bus object listen for changes (tracker #1017, K7).

#define VIRTUAL_DESKTOPS_MAX 25          // VirtualDesktopManager::maximum()
#define VIRTUAL_DESKTOP_ID_SIZE 40       // a UUID without braces, as QUuid::WithoutBraces writes it
#define VIRTUAL_DESKTOP_NAME_SIZE 256

struct virtual_desktops;

struct virtual_desktops_listener {
    void *data;
    // A desktop was inserted at `position`; desktops after it moved up by one.
    void (*created)(void *data, unsigned position);
    // The desktop that was at `position` (with this id) is gone; desktops after it moved down by
    // one. Its windows belong on virtual_desktops_fallback(position) (KWin's Workspace moves them
    // to the desktop that took its place, or the last one).
    void (*removed)(void *data, unsigned position, const char *id);
    // The desktop at `position` has a new name.
    void (*renamed)(void *data, unsigned position);
    // The rows changed (also after a create or remove, as KWin's updateLayout() announces).
    void (*rows_changed)(void *data);
    // The current desktop changed: switched to, or its index moved by a create or remove.
    void (*current_changed)(void *data);
    void (*wrapping_changed)(void *data);
};

// `config_path` is the kwinrc to read and save; NULL keeps everything in memory (tests). The
// desktops are loaded at once.
struct virtual_desktops *virtual_desktops_create(const char *config_path);
void virtual_desktops_destroy(struct virtual_desktops *desktops);

// Up to four listeners; false when full. Remove a listener before its data goes away.
bool virtual_desktops_add_listener(struct virtual_desktops *desktops, const struct virtual_desktops_listener *listener);
void virtual_desktops_remove_listener(struct virtual_desktops *desktops, const struct virtual_desktops_listener *listener);

unsigned virtual_desktops_count(const struct virtual_desktops *desktops);
unsigned virtual_desktops_current(const struct virtual_desktops *desktops);
unsigned virtual_desktops_rows(const struct virtual_desktops *desktops);
// Columns of the grid: ceil(count / rows).
unsigned virtual_desktops_columns(const struct virtual_desktops *desktops);
bool virtual_desktops_wrapping(const struct virtual_desktops *desktops);
// NULL past the end.
const char *virtual_desktops_id(const struct virtual_desktops *desktops, unsigned position);
const char *virtual_desktops_name(const struct virtual_desktops *desktops, unsigned position);
// The position of the desktop with this id, or -1.
int virtual_desktops_find(const struct virtual_desktops *desktops, const char *id);
// Where windows of the desktop removed at `position` go now: min(position, count - 1).
unsigned virtual_desktops_fallback(const struct virtual_desktops *desktops, unsigned position);
// The desktop after or before the current one, wrapping when wrapping is on (KWin's next()/previous()).
unsigned virtual_desktops_next(const struct virtual_desktops *desktops);
unsigned virtual_desktops_previous(const struct virtual_desktops *desktops);

// KWin's createVirtualDesktop(): `position` is clamped to the end; an empty or NULL name becomes
// "Desktop N". Returns the new position, or -1 at the maximum. Saved at once.
int virtual_desktops_insert(struct virtual_desktops *desktops, unsigned position, const char *name);
// KWin's removeVirtualDesktop(): the last desktop is never removed. False when nothing changed.
bool virtual_desktops_remove(struct virtual_desktops *desktops, unsigned position);
// VirtualDesktop::setName(). False when nothing changed.
bool virtual_desktops_rename(struct virtual_desktops *desktops, unsigned position, const char *name);
// KWin's setRows(): ignored when 0, more than the count, or unchanged.
bool virtual_desktops_set_rows(struct virtual_desktops *desktops, unsigned rows);
// Records the desktop the compositor now shows. Only the compositor calls this, after it really
// switched; requests to switch go through the compositor, which may refuse (a locked screen).
void virtual_desktops_set_current(struct virtual_desktops *desktops, unsigned position);
// navigationWrappingAround; KWin keeps it in kwinrc [Windows] RollOverDesktops.
void virtual_desktops_set_wrapping(struct virtual_desktops *desktops, bool wrapping);
// Rereads the settings KDE's desktop settings page writes to kwinrc and then announces with
// reloadConfig: RollOverDesktops. The desktop list itself changes only through requests.
void virtual_desktops_reload_settings(struct virtual_desktops *desktops);
