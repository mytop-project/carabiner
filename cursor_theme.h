#pragma once

#include <stdbool.h>
#include <stddef.h>

// The pointer theme and size, chosen and changed the way KWin 6.8 does it (tracker #1017, piece K, K24).
//
// KWin (src/cursor.cpp, Cursor::loadThemeSettings, loadThemeFromKConfig, slotKGlobalSettingsNotifyChange):
// - At start, XCURSOR_THEME and XCURSOR_SIZE are used when both are set; otherwise kcminputrc [Mouse]
//   cursorTheme (default "default") and cursorSize (default 24).
// - The Cursors settings page (plasma-workspace kcms/cursortheme, CursorThemeConfig::save) writes kcminputrc and
//   sends org.kde.KGlobalSettings.notifyChange(5 = CursorChanged, 0) on /KGlobalSettings; KWin then rereads
//   kcminputrc [Mouse] and switches the theme in the running session. plasma-apply-cursortheme does the same.
//
// This file is the part without wlroots: the choice and its checks. cursor_theme_runtime.c applies it.

#define CURSOR_THEME_DEFAULT_NAME "default"
#define CURSOR_THEME_DEFAULT_SIZE 24
#define CURSOR_THEME_MIN_SIZE 8
#define CURSOR_THEME_MAX_SIZE 256
// org.kde.KGlobalSettings.notifyChange's type for a cursor change (KGlobalSettings::CursorChanged).
#define CURSOR_THEME_NOTIFY_TYPE 5

struct cursor_theme_choice {
    char name[128];
    int size;
};

// True for a theme name that is a plain directory name under an icon directory: not empty, no '/', not "." or
// "..", printable ASCII without spaces at either end. Anything else falls back to the default, so a config file
// can never point the cursor loader outside the icon directories.
bool cursor_theme_name_valid(const char *name);

// kcminputrc [Mouse] cursorTheme and cursorSize from the file's text (NULL counts as empty), with KWin's
// defaults for a missing, invalid or out-of-range value.
void cursor_theme_from_kcminputrc(const char *kcminputrc_text, struct cursor_theme_choice *out);

// The choice at start: the environment when both values are set and valid, else kcminputrc.
void cursor_theme_initial(const char *env_theme, const char *env_size, const char *kcminputrc_text,
    struct cursor_theme_choice *out);

bool cursor_theme_choice_equal(const struct cursor_theme_choice *a, const struct cursor_theme_choice *b);
