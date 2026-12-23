// KWin's /Session object (org.kde.KWin.Session) on org.kde.KWin, as KWin 6.8 has it (src/org.kde.KWin.Session.xml).
// Tracker issue 1017, item K18. ksmserver drives it around a logout: setState, loadSession, aboutToSaveSession and
// finishSaveSession are accepted, and the last state and session name are kept for session restore (piece J).
// quit() ends the compositor and closeWaylandWindows() closes every window, so on the shared login bus (tracker
// issue 1004) they are refused for every caller: Lavender's own logout does not use them, and ksmserver is not part
// of a Lavender login (issue 1013). Session restore can open them to its session program later, with a caller check.
#ifndef MYTOP_KWIN_SESSION_DBUS_H
#define MYTOP_KWIN_SESSION_DBUS_H

#include <stdint.h>

struct kwin_session_dbus;

// KWin's SessionState values for setState().
enum kwin_session_state { KWIN_SESSION_NORMAL = 0, KWIN_SESSION_SAVING = 1, KWIN_SESSION_QUITTING = 2 };

struct kwin_session_dbus *kwin_session_dbus_create(void *sd_bus_handle);
void kwin_session_dbus_destroy(struct kwin_session_dbus *session);

// What ksmserver last told the compositor; NORMAL and NULL before anything was said.
uint32_t kwin_session_dbus_state(const struct kwin_session_dbus *session);
const char *kwin_session_dbus_name(const struct kwin_session_dbus *session);

#endif
