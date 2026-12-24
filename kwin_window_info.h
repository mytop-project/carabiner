// org.kde.KWin.getWindowInfo and queryWindowInfo on /KWin (tracker #1017, piece E, item K10): what KDE's Window
// Rules page asks for to fill a rule from a window ("Detect Window Properties", "Configure Special Window
// Settings…"). KWin v6.8.4 dbusinterface.cpp: DBusInterface::getWindowInfo, queryWindowInfo, clientToVariantMap.
//
// Both answers name another program's window, so only a sender the compositor allows gets them (main.c allows the
// settings program it started, as for display changes), and queryWindowInfo's window is always the one the person
// clicks. The methods are a second vtable on the facade's /KWin object, so kwin_facade.c needs no change.
#ifndef MYTOP_KWIN_WINDOW_INFO_H
#define MYTOP_KWIN_WINDOW_INFO_H

#include <stdbool.h>

struct kwin_window_info_data {
    char uuid[40];             // "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}"
    char resource_class[256];  // app id
    char resource_name[256];   // app id, for a Wayland window
    char desktop_file[256];
    char caption[512];
    int type;                  // KWin's WindowType: 0 normal, 5 dialog
    int x, y, width, height;
    bool minimized, fullscreen, keep_above, keep_below, no_border;
    bool skip_taskbar, skip_pager, skip_switcher, maximize_horizontal, maximize_vertical;
    bool has_transient_parent;
    int pid;
    // Window::desktopIds(): the ids of the desktops it is on; none when it is on every desktop.
    char desktops[25][40];
    int desktop_count;
};

struct kwin_window_info_callbacks {
    void *data;
    // Whether this bus message's sender may learn about windows (an sd_bus_message *).
    bool (*sender_allowed)(void *data, void *message);
    // getWindowInfo: the window with this id; false when there is none.
    bool (*lookup)(void *data, const char *uuid, struct kwin_window_info_data *out);
    // queryWindowInfo: let the person pick a window. True when picking started; the answer comes through
    // kwin_window_info_pick_finished. False refuses at once.
    bool (*start_pick)(void *data);
};

struct kwin_window_info;

// `sd_bus_handle` is the facade's sd_bus *. The callbacks are copied.
struct kwin_window_info *kwin_window_info_create(void *sd_bus_handle, const struct kwin_window_info_callbacks *callbacks);
void kwin_window_info_destroy(struct kwin_window_info *info);

// The person picked `window`, or cancelled (NULL). Answers every queryWindowInfo waiting; a cancel is
// org.kde.KWin.Error.UserCancel, as in KWin.
void kwin_window_info_pick_finished(struct kwin_window_info *info, const struct kwin_window_info_data *window);
bool kwin_window_info_picking(const struct kwin_window_info *info);

#endif
