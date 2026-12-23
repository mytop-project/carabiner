#pragma once

#include <stdbool.h>
#include <stddef.h>

// Reading and changing one value in a KDE config file (kwinrc and the like),
// the plain KConfig text format: "[Group]" lines, then "Key=Value" lines.
// Shared by the compositor's KDE-compatible settings so each one doesn't carry
// its own parser. Locale and flag suffixes ("Key[$e]=") match their plain key;
// nested groups are written as KConfig writes them ("[A][B]").

// The value of `key` in `group` in `text`, trimmed, copied into `out`.
// False when the group or key is missing, or the value doesn't fit.
bool kconfig_text_value(const char *text, const char *group, const char *key, char *out, size_t size);

// `text` with `key` in `group` set to `value`, newly allocated (free it).
// Keeps every other line as it was; adds the key at the end of the group, or
// the group at the end of the text. NULL `text` counts as empty.
char *kconfig_text_with_value(const char *text, const char *group, const char *key, const char *value);

// `text` with every line of `key` in `group` taken out (locale and flag
// variants too), newly allocated (free it). NULL `text` counts as empty.
char *kconfig_text_without_value(const char *text, const char *group, const char *key);

// `$XDG_CONFIG_HOME/<name>`, or `$HOME/.config/<name>`.
bool kconfig_config_path(const char *name, char *out, size_t size);

// Whole-file helpers on top of the above (files up to 256 KiB).
bool kconfig_file_value(const char *path, const char *group, const char *key, char *out, size_t size);
// Rewrites the file through a temporary file and rename, mode 0600 for a new file.
bool kconfig_file_set_value(const char *path, const char *group, const char *key, const char *value);
// The whole file, newly allocated (free it); NULL when it is missing, unreadable or too big.
char *kconfig_file_read(const char *path);
// Replaces the whole file with `text` the same way kconfig_file_set_value writes, for callers that change
// several keys at once and should write the file once.
bool kconfig_file_write(const char *path, const char *text);
