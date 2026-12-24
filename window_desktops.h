#pragma once

// The virtual desktops a window is on, kept the way KWin 6.8 keeps them (kwin src/window.cpp,
// Window::desktops(), and src/workspace.cpp): a set of desktops, where an empty set means the window
// is on every desktop (Window::isOnAllDesktops). Tracker #1017, piece E, part E7.
//
// A set is one word with a bit per desktop position (virtual_desktops.h allows at most 25). This
// file holds only the rules; main.c keeps one set per window and asks these functions.

#include <stdbool.h>
#include <stdint.h>

typedef uint32_t window_desktop_set;

#define WINDOW_DESKTOPS_ALL ((window_desktop_set)0) // on every desktop
#define WINDOW_DESKTOPS_MAX 32

// Whether the window is on the desktop at `position` (Window::isOnDesktop).
bool window_desktops_contains(window_desktop_set set, unsigned position);
// Whether the set names this desktop itself, not through "all" (Window::desktops().contains()).
bool window_desktops_lists(window_desktop_set set, unsigned position);
bool window_desktops_on_all(window_desktop_set set);
// Only the desktop at `position` (sendWindowToDesktops({desktop})).
window_desktop_set window_desktops_only(unsigned position);
// Workspace::addWindowToDesktop: the desktop joins the list. An all-desktops window's list is empty,
// so it ends up on that one desktop only, as in KWin.
window_desktop_set window_desktops_add(window_desktop_set set, unsigned position);
// Workspace::removeWindowFromDesktop: only a listed desktop is taken out; an empty list means all
// desktops again.
window_desktop_set window_desktops_remove(window_desktop_set set, unsigned position);
// The window menu's desktop entry (desktopPopupAboutToShow): remove when listed, add otherwise.
window_desktop_set window_desktops_toggle(window_desktop_set set, unsigned position);
// Window::setOnAllDesktops: on, the list empties; off, the window stays on the current desktop only.
window_desktop_set window_desktops_set_on_all(window_desktop_set set, bool on_all, unsigned current);
// The desktop KWin switches to when a window on other desktops is activated
// (desktops().constLast(); here the highest listed position). `current` for an all-desktops window.
unsigned window_desktops_last(window_desktop_set set, unsigned current);
// A desktop was inserted at `position`: listed positions from there move up by one.
window_desktop_set window_desktops_inserted(window_desktop_set set, unsigned position);
// The desktop at `position` was removed and `fallback` (in the new numbering) took over its windows
// (Workspace::slotDesktopRemoved): a window listed on several desktops leaves it, a window listed
// only there goes to `fallback`; positions after it move down by one.
window_desktop_set window_desktops_removed(window_desktop_set set, unsigned position, unsigned fallback);
// Drops positions at or past `count`; a set left empty becomes `fallback` only, so a window never
// moves to every desktop because its desktops went away.
window_desktop_set window_desktops_clamp(window_desktop_set set, unsigned count, unsigned fallback);
