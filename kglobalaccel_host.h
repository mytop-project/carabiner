#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wayland-server-core.h>

struct caller_identity;

// Serves org.kde.kglobalaccel on the session bus from inside the compositor
// (audit item G2, D-Bus half). KDE applications and the shell register
// global shortcuts over this interface; the compositor sees every key, so a
// registered key is matched here and announced to its component as a D-Bus
// signal instead of being delivered to a window.
//
// Limits, stated plainly: key chords of more than one key are not matched, and
// any process on the user's session bus can register. Keys the person set are
// kept between sessions when a store path is given (tracker #1040, item 04). The bus cannot tell clients apart; confining a plugin's bus access
// is the job of the D-Bus filter that does not exist yet.

#define KGLOBALACCEL_MOD_SHIFT 1u
#define KGLOBALACCEL_MOD_CTRL 2u
#define KGLOBALACCEL_MOD_ALT 4u
#define KGLOBALACCEL_MOD_LOGO 8u

// Qt's modifier bits in a combined key code.
#define KGLOBALACCEL_QT_SHIFT 0x02000000
#define KGLOBALACCEL_QT_CTRL 0x04000000
#define KGLOBALACCEL_QT_ALT 0x08000000
#define KGLOBALACCEL_QT_META 0x10000000

// Calls that need the compositor's say-so (tracker issue 1004, step 2).
enum kglobalaccel_guarded {
    KGLOBALACCEL_GUARD_BLOCK,   // blockGlobalShortcuts(true): every hotkey off, the lock key included
    KGLOBALACCEL_GUARD_FOREIGN, // setForeignShortcut / setForeignShortcutKeys: changing another program's shortcut
};

enum kglobalaccel_access { KGLOBALACCEL_ALLOW, KGLOBALACCEL_DENY, KGLOBALACCEL_ASK };

typedef void (*kglobalaccel_answer_fn)(void *pending, bool allowed);

struct kglobalaccel_host_callbacks {
    void *data;
    // True while shortcuts must not fire, for example under a session lock.
    bool (*locked)(void *data);
    // Decides a guarded call. Optional: without it every caller may, as on KDE. Switching shortcuts back on is never
    // guarded. ALLOW and DENY take effect at once and `answer` must not be called. ASK keeps the bus call open: the
    // compositor calls `answer(pending, allowed)` exactly once, during this call or later, and never after
    // kglobalaccel_host_destroy. `detail` is plain words about the call (which shortcut), or "".
    enum kglobalaccel_access (*access)(void *data, const struct caller_identity *caller,
        enum kglobalaccel_guarded what, const char *detail, kglobalaccel_answer_fn answer, void *pending);
    // Where keys, defaults and names are kept between sessions (tracker #1040, item 04). Optional; the string must
    // outlive the host. Loaded at creation, written whenever they change.
    const char *store_path;
};

struct kglobalaccel_host;

// Qt key code for an X keysym, without modifier bits; 0 when unsupported.
int kglobalaccel_qt_key_from_keysym(uint32_t keysym);
// Qt combined key (key plus modifier bits) for a keysym and a KGLOBALACCEL_MOD_* mask.
int kglobalaccel_qt_combined(uint32_t keysym, uint32_t modifiers);

// Connects to the user bus and claims the name. Returns NULL when there is no
// bus, the name is taken, or the build has no libsystemd; the caller carries on
// without shortcuts.
struct kglobalaccel_host *kglobalaccel_host_create(struct wl_event_loop *loop,
    const struct kglobalaccel_host_callbacks *callbacks);
// The same on a bus the caller already holds (a direct peer connection in the
// tests). Does not request the well-known name.
struct kglobalaccel_host *kglobalaccel_host_create_on_bus(struct wl_event_loop *loop, void *sd_bus_handle,
    const struct kglobalaccel_host_callbacks *callbacks);
void kglobalaccel_host_destroy(struct kglobalaccel_host *host);

// When on, every key the host is asked about is logged with its Qt code and
// the outcome. Keys typed are recorded, so this is only for diagnosis.
void kglobalaccel_host_set_trace(struct kglobalaccel_host *host, bool trace);

// True when at least one action holds a key, so the caller can skip key work.
bool kglobalaccel_host_active(const struct kglobalaccel_host *host);

// A pointer button, a scroll, or a key the compositor kept for itself: a modifier held now is no longer
// pressed alone (kglobalacceld's pointerPressed and axisTriggered), so releasing it fires nothing.
void kglobalaccel_host_cancel_modifier_only(struct kglobalaccel_host *host);
// True when a registered action's key is exactly these modifiers pressed alone (KGLOBALACCEL_MOD_* mask),
// for example plasmashell's "Activate Application Launcher" on Meta.
bool kglobalaccel_host_holds_modifier_only(const struct kglobalaccel_host *host, uint32_t modifier);

typedef void (*kglobalaccel_internal_fn)(void *data);

// An action the compositor answers itself, as KWin owns components such as "KDE Keyboard Layout Switcher":
// listed to System Settings like any other and rebindable there, but a press runs `fn` instead of a signal.
// `default_keys` are Qt combined keys (KGLOBALACCEL_QT_* bits plus a Qt key); they become the keys unless
// the action already has some or another action holds them. False when the host is full or absent.
bool kglobalaccel_host_add_internal(struct kglobalaccel_host *host, const char *component_unique,
    const char *component_friendly, const char *action_unique, const char *action_friendly,
    const int *default_keys, size_t default_count, kglobalaccel_internal_fn fn, void *data);

// A keyboard went away (or the seat changed): every held shortcut key is released, and the components hear
// globalShortcutReleased, so nothing stays pressed forever.
void kglobalaccel_host_release_all(struct kglobalaccel_host *host, uint32_t time_msec);

// Call after the compositor's own accelerators declined the key. Returns true
// when the key belongs to a registered shortcut and must not reach any client.
bool kglobalaccel_host_key(struct kglobalaccel_host *host, uint32_t time_msec, uint32_t keycode,
    uint32_t keysym, uint32_t modifiers, bool pressed);
