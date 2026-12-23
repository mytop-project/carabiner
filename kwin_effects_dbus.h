// KWin's /Effects object (org.kde.kwin.Effects) on org.kde.KWin, as KWin 6.8 has it (src/org.kde.kwin.Effects.xml):
// properties activeEffects, loadedEffects, listOfEffects; loadEffect, unloadEffect, toggleEffect, reconfigureEffect,
// isEffectLoaded, isEffectSupported, areEffectsSupported, supportInformation, debug. Tracker issue 1017, item K18.
//
// The answers come from the compositor's effects module (piece F) through a provider. With no provider every list is
// empty and every effect is unsupported, which is the truth until effects exist: the task manager and Settings then
// leave out what would not work instead of calling into errors. Effects are names KWin uses ("blur", "zoom",
// "windowview", ...), so stock tools that check for an effect by name find Lavender's.
#ifndef MYTOP_KWIN_EFFECTS_DBUS_H
#define MYTOP_KWIN_EFFECTS_DBUS_H

#include <stdbool.h>
#include <stddef.h>

struct kwin_effects_provider {
    void *data;
    // Every effect the compositor has, by KWin's name. Writes at most `max` names (pointers that must stay valid
    // until the next call into the provider) and returns how many there are in all.
    size_t (*list)(void *data, const char **names, size_t max);
    bool (*is_loaded)(void *data, const char *name);
    // Optional: whether a loaded effect is doing something right now. Without it, loaded counts as active.
    bool (*is_active)(void *data, const char *name);
    // loadEffect(): true when the effect is loaded afterwards. The provider decides what callers may do (none of
    // these calls can reach the lock screen, which is not drawn through effects).
    bool (*load)(void *data, const char *name);
    void (*unload)(void *data, const char *name);
    // reconfigureEffect(): the effect's settings in kwinrc changed.
    void (*reconfigure)(void *data, const char *name);
    // Optional text for supportInformation(name) and debug(name, parameter); NULL or missing means empty.
    const char *(*support_information)(void *data, const char *name);
};

struct kwin_effects_dbus;

// Registers /Effects on the bus the facade holds (an sd_bus *). The provider is read at each call, so it can be set
// before or after this.
struct kwin_effects_dbus *kwin_effects_dbus_create(void *sd_bus_handle);
void kwin_effects_dbus_destroy(struct kwin_effects_dbus *effects);

// Sets, replaces or (with NULL) removes the provider. The struct is copied.
void kwin_effects_dbus_set_provider(const struct kwin_effects_provider *provider);
// Call when the set of loaded or active effects changed; announces loadedEffects and activeEffects.
void kwin_effects_dbus_changed(void);

#endif
