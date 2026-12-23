// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// Session restore (tracker #1017, K22), the parts with no Wayland in them:
//  - the store behind xdg-session-management-v1: each app session's window places, kept in
//    $XDG_STATE_HOME/carabiner/session-restore.v1 (what KWin keeps in its "kwinsession" cache);
//  - the list of apps to start again at the next login, written in the format of KDE's
//    plasma-fallback-session-save ($XDG_STATE_HOME/plasmasessionrestorestaterc), which KDE's own
//    plasma-fallback-session-restore reads at login.
// session_management.c serves the protocol on top of the store.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define SESSION_ID_LENGTH 36           // a UUID in text form, without braces
#define SESSION_NAME_MAX 4096          // the protocol's limit for ids and toplevel names (a Wayland message)
#define SESSION_OWNER_MAX 80           // "host", or "compartment:" and a compartment id (64)
#define SESSION_STORE_MAX_WINDOWS 4096
#define SESSION_STORE_MAX_BYTES (1024 * 1024)

// What carabiner keeps of one window (KWin: XdgToplevelSessionData). The box is the floating box: the
// window's own place and size, also while it is maximized or fullscreen.
struct session_window_state {
    bool has_box;
    int x, y, width, height;
    uint32_t layout;  // session_layout_hash() of the displays when the box was taken
    bool maximized, fullscreen, minimized;
    unsigned workspace;
};

struct session_store;

struct session_store *session_store_create(void);
void session_store_destroy(struct session_store *store);

// Reads the store's text; lines that don't parse are skipped. Replaces what the store held.
void session_store_load_text(struct session_store *store, const char *text, size_t length);
// The store as text (free it). Drops the least recently used windows first while the text would be
// larger than SESSION_STORE_MAX_BYTES.
char *session_store_text(struct session_store *store, size_t *length);
// Whole file: missing or unreadable counts as empty. The save goes through a temporary file and rename,
// mode 0600, creating the directory (0700) if needed.
void session_store_load(struct session_store *store, const char *path);
bool session_store_save(struct session_store *store, const char *path);
// $XDG_STATE_HOME/carabiner/session-restore.v1, or $HOME/.local/state/...
bool session_store_path(char *out, size_t size);

// True when the session holds at least one window for this owner (only then is it "restored").
bool session_store_has_session(const struct session_store *store, const char *owner, const char *session);
bool session_store_lookup(const struct session_store *store, const char *owner, const char *session,
    const char *name, struct session_window_state *state);
bool session_store_contains(const struct session_store *store, const char *owner, const char *session,
    const char *name);
// Adds or replaces. `now` orders eviction. False only when out of memory or the strings are invalid.
bool session_store_put(struct session_store *store, const char *owner, const char *session, const char *name,
    const struct session_window_state *state, time_t now);
// Each returns whether anything changed.
bool session_store_remove_session(struct session_store *store, const char *owner, const char *session);
bool session_store_remove_window(struct session_store *store, const char *owner, const char *session,
    const char *name);
bool session_store_rename(struct session_store *store, const char *owner, const char *session,
    const char *old_name, const char *new_name);
size_t session_store_count(const struct session_store *store);

// Valid UTF-8, no NUL, at most `max` bytes. Ids, names and owners must pass this.
bool session_valid_utf8(const char *text, size_t max);
// A new random session id (version 4 UUID, lowercase). False if the system has no randomness to give.
bool session_new_id(char out[SESSION_ID_LENGTH + 1]);
// A UUID in the form session_new_id() makes.
bool session_valid_id(const char *text);

// One display, for the layout hash: a window's place is put back only when the displays are the same
// (KWin compares its outputLayoutId the same way).
struct session_output {
    const char *name;
    int x, y, width, height;
    int scale_milli;  // scale * 1000
};
uint32_t session_layout_hash(const struct session_output *outputs, size_t count);

// The apps to start at the next login: KDE's ksmserverrc [General] loginMode.
enum session_login_mode {
    SESSION_LOGIN_RESTORE_PREVIOUS,  // restorePreviousLogout, the default
    SESSION_LOGIN_RESTORE_SAVED,     // restoreSavedSession
    SESSION_LOGIN_EMPTY,             // emptySession
};
enum session_login_mode session_login_mode_from_text(const char *ksmserverrc_text);
// ksmserverrc [General] excludeApps, split on ',' or ':' (KDE's save.cpp), compared whole.
bool session_app_excluded(const char *exclude_apps, const char *storage_id);
// plasmasessionrestorestaterc as save.cpp writes it: one group per app, "[0]", "[1]", ..., each with
// "appId=<storage id>". Empty ids, duplicates and excluded ids are left out. Free the result.
char *session_app_list_text(const char *const *storage_ids, size_t count, const char *exclude_apps);
// $XDG_STATE_HOME/plasmasessionrestorestaterc, or $HOME/.local/state/...
bool session_app_list_path(char *out, size_t size);
// ksmserverrc in $XDG_CONFIG_HOME (Lavender's own), read for loginMode and excludeApps, then the list
// written when loginMode is restorePreviousLogout. Returns false only when writing failed; true and
// nothing written for the other modes (KDE writes only at logout in that mode, too).
bool session_save_app_list(const char *const *storage_ids, size_t count);
