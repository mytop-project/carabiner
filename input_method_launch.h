#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

// Choosing and restarting the on-screen keyboard (tracker #1018, section 3.4).
// KWin starts whatever kwinrc [Wayland] InputMethod names. Lavender starts it
// only from a desktop file installed by the system, because the keyboard can
// type into every window and any user process can write kwinrc. Pure logic:
// the compositor does the spawning.

#define INPUT_METHOD_MAX_ARGS 8

struct input_method_command {
    char program[512];
    char storage[1024];
    char *argv[INPUT_METHOD_MAX_ARGS + 1];   // argv[0] is program, NULL-terminated
};

// Checks `desktop_path` (the kwinrc value) and fills `out`.
// The file must resolve inside "<dir>/applications/" for a `data_dirs` entry
// (colon-separated) under `system_prefix`, be owned by `owner` and not writable by group
// or others, and say X-KDE-Wayland-VirtualKeyboard=true. Its Exec line is split
// on spaces; quotes, backslashes, '$' and '`' are refused, field codes (%u...)
// dropped. A bare program name is looked up in `bin_dirs` (colon-separated);
// the program must be under `system_prefix`, owned by `owner`, executable and not
// writable by group or others. On failure `why` says what was wrong.
// `system_prefix` is "/usr/" in the compositor (a test passes its own tree).
bool input_method_choose(const char *desktop_path, const char *data_dirs, const char *bin_dirs,
    const char *system_prefix, uid_t owner, struct input_method_command *out, char *why, size_t why_size);

// KWin restarts a crashed keyboard while it has crashed fewer than five times
// with less than 20 seconds between crashes, then leaves it stopped.
struct input_method_restarts {
    int crashes;
    uint64_t last_crash_ms;
};
bool input_method_restart_after_crash(struct input_method_restarts *restarts, uint64_t now_ms);

// text-input-v3 content types for input-method v1, whose purpose values are
// numbered differently from PIN on (hint bits are the same). A PIN goes over
// as a password.
uint32_t input_method_v1_purpose(uint32_t text_input_v3_purpose);
// A field whose text the keyboard must not read back: password or PIN, or
// marked hidden or sensitive (text-input-v3 values).
bool input_method_sensitive_field(uint32_t text_input_v3_hint, uint32_t text_input_v3_purpose);
