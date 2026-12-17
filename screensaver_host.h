#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>

// org.freedesktop.ScreenSaver and org.kde.screensaver on the session bus
// (audit item G5). Browsers and media players call Inhibit while a video plays
// so the screen neither dims nor locks; `loginctl lock-session` style tools call
// Lock. In stock Plasma kscreenlocker owns these names inside KWin, so Carabiner
// answers them here: Inhibit holds the compositor's idle state and is forwarded
// to Power Devil's policy agent (so it does not dim or suspend either), and
// Lock starts the session locker.
//
// An inhibition ends when its client calls UnInhibit or leaves the bus.
// Any process on the user's bus may call these, as with kscreenlocker.

struct screensaver_host_callbacks {
    void *data;
    // At least one client holds an inhibition (or none does any more).
    void (*inhibit_changed)(void *data, bool inhibited);
    // Lock(), SetActive(true).
    void (*lock)(void *data);
    // SimulateUserActivity().
    void (*activity)(void *data);
    // Milliseconds since the last user input.
    uint64_t (*idle_ms)(void *data);
};

struct screensaver_host;

// Claims org.freedesktop.ScreenSaver (and org.kde.screensaver when free).
// Returns NULL without a bus, with the main name taken, or without libsystemd.
struct screensaver_host *screensaver_host_create(struct wl_event_loop *loop,
    const struct screensaver_host_callbacks *callbacks);
// The same on a bus the caller holds; does not request names.
struct screensaver_host *screensaver_host_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
    const struct screensaver_host_callbacks *callbacks);
void screensaver_host_destroy(struct screensaver_host *host);

// The session lock changed. Emits ActiveChanged and answers GetActive.
void screensaver_host_set_active(struct screensaver_host *host, bool active);
bool screensaver_host_inhibited(const struct screensaver_host *host);
