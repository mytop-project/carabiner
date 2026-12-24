// KWin's /VirtualKeyboard object (org.kde.kwin.VirtualKeyboard) on org.kde.KWin, as KWin 6.8.4 has it
// (src/virtualkeyboard_dbus.h), so the stock tray Virtual Keyboard button, the KDE portal and the Virtual
// Keyboard settings page work in Lavender (tracker #1018, section 3.4).
//
//   properties  available (b), mode (i, read/write), active (b, read/write), visible (b),
//               activeClientSupportsTextInput (b)
//   methods     willShowOnActive() -> b, forceActivate()
//   signals     modeChanged, activeChanged, visibleChanged, availableChanged, activeClientSupportsTextInputChanged
//
// Showing, hiding and the show mode are open to the user's programs, as on KDE: none of them lets a program type
// or read text. Which program is the keyboard is never set here (kwinrc and input_method_launch.c decide that).
#ifndef MYTOP_KWIN_VIRTUAL_KEYBOARD_DBUS_H
#define MYTOP_KWIN_VIRTUAL_KEYBOARD_DBUS_H

#include <stdbool.h>

struct kwin_virtual_keyboard_state {
    bool available, active, visible, client_supports_text_input, will_show_on_active;
    int mode;   // kwinrc [Wayland] VirtualKeyboardMode: 0 never, 1 after touch or pen, 2 always
};

struct kwin_virtual_keyboard_callbacks {
    void *data;
    void (*state)(void *data, struct kwin_virtual_keyboard_state *state);
    void (*set_mode)(void *data, int mode);          // already checked to be 0 to 2
    void (*set_active)(void *data, bool active);
    void (*force_activate)(void *data);
};

struct kwin_virtual_keyboard_dbus;

struct kwin_virtual_keyboard_dbus *kwin_virtual_keyboard_dbus_create(void *sd_bus_handle,
    const struct kwin_virtual_keyboard_callbacks *callbacks);
void kwin_virtual_keyboard_dbus_destroy(struct kwin_virtual_keyboard_dbus *keyboard);
// Call when any of the state may have changed; signals only what really changed.
void kwin_virtual_keyboard_dbus_changed(struct kwin_virtual_keyboard_dbus *keyboard);

#endif
