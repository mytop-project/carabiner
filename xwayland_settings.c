#include "xwayland_settings.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <linux/input-event-codes.h>
#include <xkbcommon/xkbcommon.h>

#include "kconfig_file.h"

// text-input-unstable-v3 values (content_hint and content_purpose enums).
#define TEXT_INPUT_HINT_HIDDEN_TEXT 0x40
#define TEXT_INPUT_HINT_SENSITIVE_DATA 0x80
#define TEXT_INPUT_PURPOSE_PASSWORD 8
#define TEXT_INPUT_PURPOSE_PIN 9

static bool parse_bool(const char *value, bool fallback) {
    if (!strcasecmp(value, "true") || !strcmp(value, "1") || !strcasecmp(value, "yes") || !strcasecmp(value, "on")) {
        return true;
    }
    if (!strcasecmp(value, "false") || !strcmp(value, "0") || !strcasecmp(value, "no") || !strcasecmp(value, "off")) {
        return false;
    }
    return fallback;
}

void xwayland_settings_from_kwinrc(const char *kwinrc_text, struct xwayland_settings *out) {
    out->eavesdrops = XWAYLAND_EAVESDROPS_COMBINATIONS;
    out->eavesdrops_mouse = false;
    if (!kwinrc_text) return;
    char value[64];
    if (kconfig_text_value(kwinrc_text, "Xwayland", "XwaylandEavesdrops", value, sizeof(value))) {
        static const char *const names[] = {"None", "Modifiers", "Combinations", "All"};
        for (int i = 0; i < 4; i++) {
            char number[2] = {(char)('0' + i), '\0'};
            if (!strcasecmp(value, names[i]) || !strcmp(value, number)) {
                out->eavesdrops = (enum xwayland_eavesdrops)i;
                break;
            }
        }
    }
    if (kconfig_text_value(kwinrc_text, "Xwayland", "XwaylandEavesdropsMouse", value, sizeof(value))) {
        out->eavesdrops_mouse = parse_bool(value, false);
    }
}

bool xwayland_settings_keysym_is_character(uint32_t keysym) {
    const uint32_t code_point = xkb_keysym_to_utf32(keysym);
    return code_point >= 0x20 && code_point != 0x7f && !(code_point >= 0x80 && code_point < 0xa0);
}

bool xwayland_settings_keysym_is_excluded(uint32_t keysym) {
    // Multi_key, Kanji ... Hangul_Special (XKB_KEY_Multi_key 0xff20 to 0xff3f covers Codeinput, the candidate
    // keys, the Japanese and Korean keys), Mode_switch, and the dead keys (0xfe50 to 0xfe9f).
    if (keysym >= XKB_KEY_Multi_key && keysym <= 0xff3f) return true;
    if (keysym == XKB_KEY_Mode_switch) return true;
    if (keysym >= XKB_KEY_dead_grave && keysym <= 0xfe9f) return true;
    return false;
}

static bool special_key(uint32_t keysym) {
    if (keysym == XKB_KEY_NoSymbol) return false;
    return !xwayland_settings_keysym_is_character(keysym) && !xwayland_settings_keysym_is_excluded(keysym);
}

bool xwayland_settings_key_shared(const struct xwayland_settings *settings, uint32_t keysym, bool control, bool alt,
        bool meta) {
    switch (settings->eavesdrops) {
    case XWAYLAND_EAVESDROPS_NONE:
        return false;
    case XWAYLAND_EAVESDROPS_MODIFIERS:
        return special_key(keysym);
    case XWAYLAND_EAVESDROPS_COMBINATIONS:
        return control || alt || meta || special_key(keysym);
    case XWAYLAND_EAVESDROPS_ALL:
        return true;
    }
    return false;
}

bool xwayland_settings_button_shared(const struct xwayland_settings *settings, uint32_t button) {
    if (settings->eavesdrops == XWAYLAND_EAVESDROPS_NONE || !settings->eavesdrops_mouse) return false;
    return button != BTN_LEFT && button != BTN_RIGHT && button != BTN_MIDDLE;
}

bool xwayland_settings_field_is_secret(uint32_t content_hint, uint32_t content_purpose) {
    return content_purpose == TEXT_INPUT_PURPOSE_PASSWORD || content_purpose == TEXT_INPUT_PURPOSE_PIN
        || (content_hint & (TEXT_INPUT_HINT_HIDDEN_TEXT | TEXT_INPUT_HINT_SENSITIVE_DATA));
}
