// realpath() is an XSI interface; glibc hides it under _POSIX_C_SOURCE alone.
#define _DEFAULT_SOURCE

#include "input_method_launch.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "kconfig_file.h"

static void say(char *why, size_t size, const char *text) {
    if (why && size) snprintf(why, size, "%s", text);
}

static bool trusted_file(const char *path, uid_t owner, bool executable) {
    struct stat info;
    if (stat(path, &info) != 0 || !S_ISREG(info.st_mode)) return false;
    if (info.st_uid != owner || (info.st_mode & (S_IWGRP | S_IWOTH))) return false;
    return !executable || (info.st_mode & S_IXUSR);
}

static bool under_prefix(const char *path, const char *prefix) {
    return strncmp(path, prefix, strlen(prefix)) == 0 && !strstr(path, "/../") && !strstr(path, "/./");
}

// Whether resolved `path` is "<entry>/applications/<file>" for an entry of `dirs`.
static bool in_applications(const char *path, const char *dirs, const char *prefix) {
    const char *entry = dirs;
    while (entry && *entry) {
        const char *end = strchr(entry, ':');
        const size_t length = end ? (size_t)(end - entry) : strlen(entry);
        char dir[PATH_MAX];
        if (length > 0 && length < sizeof(dir)) {
            memcpy(dir, entry, length);
            dir[length] = '\0';
            while (strlen(dir) > 1 && dir[strlen(dir) - 1] == '/') dir[strlen(dir) - 1] = '\0';
            char resolved_dir[PATH_MAX];
            if (under_prefix(dir, prefix) && realpath(dir, resolved_dir) && under_prefix(resolved_dir, prefix)) {
                char prefix[PATH_MAX + 16];
                snprintf(prefix, sizeof(prefix), "%s/applications/", resolved_dir);
                const size_t prefix_length = strlen(prefix);
                if (strncmp(path, prefix, prefix_length) == 0 && !strchr(path + prefix_length, '/')) {
                    return true;
                }
            }
        }
        entry = end ? end + 1 : NULL;
    }
    return false;
}

static bool find_program(const char *name, const char *bin_dirs, const char *prefix, uid_t owner, char *out,
        size_t size) {
    if (name[0] == '/') {
        char resolved[PATH_MAX];
        if (!realpath(name, resolved) || !under_prefix(resolved, prefix) || !trusted_file(resolved, owner, true)) return false;
        return (size_t)snprintf(out, size, "%s", resolved) < size;
    }
    if (strchr(name, '/')) return false;
    const char *entry = bin_dirs;
    while (entry && *entry) {
        const char *end = strchr(entry, ':');
        const size_t length = end ? (size_t)(end - entry) : strlen(entry);
        char candidate[PATH_MAX], resolved[PATH_MAX];
        if (length > 0 && length + strlen(name) + 2 < sizeof(candidate)) {
            snprintf(candidate, sizeof(candidate), "%.*s/%s", (int)length, entry, name);
            if (realpath(candidate, resolved) && under_prefix(resolved, prefix) && trusted_file(resolved, owner, true)) {
                return (size_t)snprintf(out, size, "%s", resolved) < size;
            }
        }
        entry = end ? end + 1 : NULL;
    }
    return false;
}

// Splits an Exec value into arguments as the Desktop Entry spec says: arguments separated by spaces or tabs, a
// whole argument may be in double quotes, and inside quotes a backslash escapes ", `, $ or \ (ibus's Exec line
// quotes one argument). No shell is involved; outside quotes the characters the spec reserves are refused, and
// unquoted field codes (%u ...) are dropped.
static bool split_exec(const char *raw, struct input_method_command *out, size_t *argc_out, char *why,
        size_t why_size) {
    // The general string escapes of a desktop file value come first (\s \n \t \r \\); others stay for the
    // quoting rules below.
    char exec[sizeof(out->storage)];
    size_t length = 0;
    for (const char *r = raw; *r && length + 1 < sizeof(exec); r++) {
        if (*r == '\\' && r[1]) {
            const char next = r[1];
            const char decoded = next == 's' ? ' ' : next == 'n' ? '\n' : next == 't' ? '\t' : next == 'r' ? '\r'
                : next == '\\' ? '\\' : 0;
            if (decoded) {
                exec[length++] = decoded;
                r++;
                continue;
            }
        }
        exec[length++] = *r;
    }
    exec[length] = '\0';
    size_t argc = 0, used = 0;
    const char *p = exec;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *argument = out->storage + used;
        bool field_code = false;
        if (*p == '"') {
            p++;
            for (;;) {
                if (!*p) {
                    say(why, why_size, "the configured keyboard's Exec line has an unclosed quote");
                    return false;
                }
                if (*p == '"') {
                    p++;
                    break;
                }
                char c = *p++;
                if (c == '\\') {
                    if (*p != '"' && *p != '`' && *p != '$' && *p != '\\') {
                        say(why, why_size, "the configured keyboard's Exec line has a bad escape in quotes");
                        return false;
                    }
                    c = *p++;
                }
                if (used + 1 >= sizeof(out->storage)) {
                    say(why, why_size, "the configured keyboard's Exec line is too long");
                    return false;
                }
                out->storage[used++] = c;
            }
            if (*p && *p != ' ' && *p != '\t') {
                say(why, why_size, "the configured keyboard's Exec line quotes only part of an argument");
                return false;
            }
        } else {
            field_code = *p == '%';
            while (*p && *p != ' ' && *p != '\t') {
                if (strchr("\"'\\$`;|&<>*?#()~\n\r", *p)) {
                    say(why, why_size, "the configured keyboard's Exec line uses shell syntax outside quotes");
                    return false;
                }
                if (used + 1 >= sizeof(out->storage)) {
                    say(why, why_size, "the configured keyboard's Exec line is too long");
                    return false;
                }
                out->storage[used++] = *p++;
            }
        }
        if (used >= sizeof(out->storage)) {
            say(why, why_size, "the configured keyboard's Exec line is too long");
            return false;
        }
        out->storage[used++] = '\0';
        if (field_code) continue;   // nothing to fill in here
        if (argc == INPUT_METHOD_MAX_ARGS) {
            say(why, why_size, "the configured keyboard's Exec line has too many arguments");
            return false;
        }
        out->argv[argc++] = argument;
    }
    *argc_out = argc;
    return true;
}

bool input_method_choose(const char *desktop_path, const char *data_dirs, const char *bin_dirs,
        const char *system_prefix, uid_t owner, struct input_method_command *out, char *why, size_t why_size) {
    memset(out, 0, sizeof(*out));
    if (!desktop_path || desktop_path[0] != '/') {
        say(why, why_size, "the configured keyboard is not an absolute path");
        return false;
    }
    char resolved[PATH_MAX];
    if (!realpath(desktop_path, resolved)) {
        say(why, why_size, "the configured keyboard's desktop file does not exist");
        return false;
    }
    if (!under_prefix(resolved, system_prefix) || !in_applications(resolved, data_dirs, system_prefix)) {
        say(why, why_size, "the configured keyboard's desktop file is not installed by the system");
        return false;
    }
    if (!trusted_file(resolved, owner, false)) {
        say(why, why_size, "the configured keyboard's desktop file has the wrong owner or can be changed by others");
        return false;
    }
    char flag[16];
    if (!kconfig_file_value(resolved, "Desktop Entry", "X-KDE-Wayland-VirtualKeyboard", flag, sizeof(flag))
            || strcmp(flag, "true") != 0) {
        say(why, why_size, "the configured desktop file is not an on-screen keyboard");
        return false;
    }
    char exec[sizeof(out->storage)];
    if (!kconfig_file_value(resolved, "Desktop Entry", "Exec", exec, sizeof(exec)) || !exec[0]) {
        say(why, why_size, "the configured keyboard has no Exec line");
        return false;
    }
    size_t argc = 0;
    if (!split_exec(exec, out, &argc, why, why_size)) {
        return false;
    }
    if (argc == 0 || !find_program(out->argv[0], bin_dirs, system_prefix, owner, out->program, sizeof(out->program))) {
        say(why, why_size, "the configured keyboard's program is not an installed system program");
        return false;
    }
    out->argv[0] = out->program;
    out->argv[argc] = NULL;
    return true;
}

bool input_method_restart_after_crash(struct input_method_restarts *restarts, uint64_t now_ms) {
    if (restarts->crashes > 0 && now_ms - restarts->last_crash_ms >= 20000) {
        restarts->crashes = 0;
    }
    restarts->crashes++;
    restarts->last_crash_ms = now_ms;
    return restarts->crashes < 5;
}

uint32_t input_method_v1_purpose(uint32_t purpose) {
    // text-input-v3: normal 0 ... password 8, pin 9, date 10, time 11, datetime 12, terminal 13.
    // input-method v1 (text-input-v1 numbering): ... password 8, date 9, time 10, datetime 11, terminal 12.
    if (purpose <= 8) return purpose;
    if (purpose == 9) return 8;
    if (purpose <= 13) return purpose - 1;
    return 0;
}

bool input_method_sensitive_field(uint32_t hint, uint32_t purpose) {
    const uint32_t hidden_text = 0x40, sensitive_data = 0x80;
    return purpose == 8 || purpose == 9 || (hint & (hidden_text | sensitive_data)) != 0;
}

